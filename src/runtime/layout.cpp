#include "runtime/layout.h"

#include <algorithm>
#include <format>
#include <functional>
#include <numeric>

namespace kit {

OptStructLayout opt_struct_layout(const Module& m, const StructInfo& st) {
  std::vector<std::pair<uint32_t, uint32_t>> used;  // [begin, end) of each field
  used.reserve(st.fields.size());
  for (const StructField& f : st.fields) {
    const StructInfo* inner = f.type.is_struct() ? m.find_struct(f.type.struct_name()) : nullptr;
    uint32_t size = f.type.is_struct() ? (inner ? inner->size : 0) : storage_size(f.type);
    if (inner && f.type.is_opt_value()) size = opt_struct_layout(m, *inner).size;
    used.emplace_back(f.offset, f.offset + size);
  }
  std::sort(used.begin(), used.end());
  uint32_t free = 0;  // the first byte no field covers
  for (auto [begin, end] : used) {
    if (begin > free) break;
    free = std::max(free, end);
  }
  if (free < st.size) return {st.size, free};
  const uint32_t align = std::max<uint32_t>(st.align, 1);
  return {(st.size + 1 + align - 1) / align * align, st.size};
}

void add_ref_slot(std::vector<GcRun>& runs, uint32_t offset) {
  if (!runs.empty() && runs.back().offset + 8 * runs.back().count == offset) ++runs.back().count;
  else runs.push_back({offset, 1});
}

void add_struct_refs(const Module& m, const StructInfo& st, uint32_t base, std::vector<GcRun>& runs) {
  for (const StructField& f : st.fields) {
    if (f.type.is_ref()) {
      add_ref_slot(runs, base + f.offset);
    } else if (f.type.is_struct()) {
      if (const StructInfo* inner = m.find_struct(f.type.struct_name())) add_struct_refs(m, *inner, base + f.offset, runs);
    }
  }
}

ClassLayout compute_class_layout(std::span<const Type> field_types, const ClassLayout* parent_layout,
                                 const Module* module) {
  ClassLayout l;
  l.field_offsets.assign(field_types.size(), 0);
  if (parent_layout) l.ref_runs = parent_layout->ref_runs;

  // Own fields: refs first, then by decreasing size (= alignment for primitives);
  // stable sort keeps declaration order within each group.
  std::vector<std::size_t> order(field_types.size());
  std::iota(order.begin(), order.end(), 0);
  // Size and alignment of a field (a primitive's alignment is its size).
  auto size_align = [&](std::size_t i) -> std::pair<uint32_t, uint32_t> {
    Type t = field_types[i];
    if (t.is_struct()) {
      const StructInfo* st = module ? module->find_struct(t.struct_name()) : nullptr;
      if (!st) {
        if (l.error.empty()) l.error = std::format("struct '{}' has no known layout", t.struct_name());
        return {1, 1};
      }
      return {t.nullable ? opt_struct_layout(*module, *st).size : st->size, st->align};
    }
    const uint32_t size = std::max<uint32_t>(storage_size(t), 1);
    return {size, t.is_opt_value() ? size / 2 : size};
  };
  auto rank = [&](std::size_t i) { return field_types[i].is_ref() ? 0u : 16u - size_align(i).second; };
  std::ranges::stable_sort(order, {}, rank);

  uint32_t start = parent_layout ? parent_layout->instance_size : kObjectHeaderSize;
  uint32_t offset = start;
  uint32_t num_refs = 0;
  for (std::size_t i : order) {
    const auto [size, align] = size_align(i);
    offset = (offset + align - 1) / align * align;
    l.field_offsets[i] = offset;
    offset += size;
    if (field_types[i].is_ref()) ++num_refs;
  }
  l.instance_size = static_cast<uint32_t>(align8(offset));
  if (num_refs) {
    if (!l.ref_runs.empty() && l.ref_runs.back().offset + l.ref_runs.back().count * 8 == start) {
      l.ref_runs.back().count += num_refs;
    } else {
      l.ref_runs.push_back({start, num_refs});
    }
  }
  // References inside struct fields (an optional struct's too: null while it is absent).
  if (module) {
    for (std::size_t i = 0; i < field_types.size(); ++i) {
      if (!field_types[i].is_struct()) continue;
      if (const StructInfo* st = module->find_struct(field_types[i].struct_name()))
        add_struct_refs(*module, *st, l.field_offsets[i], l.ref_runs);
    }
  }
  return l;
}

ClassLayout compute_class_layout(const ClassInfo& cls, const ClassLayout* parent_layout) {
  std::vector<Type> types;
  for (const FieldInfo& f : cls.fields) types.push_back(f.type);
  return compute_class_layout(types, parent_layout);  // a struct field makes an error: no module to size it
}

MethodTable* TypeTable::make(std::string name) const {
  owned_.push_back(std::make_unique<MethodTable>());
  MethodTable* mt = owned_.back().get();
  mt->name = std::move(name);
  return mt;
}

TypeTable::TypeTable(const Module& m) : module_(m) {
  values_.resize(m.structs.size());
  for (std::size_t i = 0; i < m.structs.size(); ++i) values_by_name_.try_emplace(m.structs[i].name, &values_[i]);
  for (std::size_t i = 0; i < m.structs.size(); ++i) {
    const StructInfo& st = m.structs[i];
    ValueLayout& v = values_[i];
    v.info = &st;
    v.index = static_cast<uint32_t>(i);
    v.size = st.size;
    v.align = std::max<uint32_t>(st.align, 1);
    v.frame_slots = (st.size + 7) / 8;
    v.opt = opt_struct_layout(m, st);
    v.opt_frame_slots = (v.opt.size + 7) / 8;
    v.box_class = st.box_class;
    v.field_layouts.reserve(st.fields.size());
    for (const StructField& f : st.fields) {
      const ValueLayout* inner = nullptr;
      if (f.type.is_struct()) {
        auto it = values_by_name_.find(f.type.struct_name());
        if (it != values_by_name_.end()) inner = it->second;
      }
      v.field_layouts.push_back(inner);
    }
    add_struct_refs(m, st, 0, v.ref_runs);
  }
  // Zero validity follows nested (non-optional) structs, whose layouts are all known now.
  std::vector<uint8_t> state(values_.size(), 0);  // 0 = to do, 1 = in progress, 2 = done
  std::function<bool(std::size_t)> zero_valid = [&](std::size_t i) -> bool {
    ValueLayout& v = values_[i];
    if (state[i] != 0) return v.zero_valid;  // a cycle is rejected by the verifier
    state[i] = 1;
    bool ok = true;
    for (std::size_t k = 0; k < v.info->fields.size(); ++k) {
      const Type ft = v.info->fields[k].type;
      if (ft.is_ref() && !ft.nullable) ok = false;
      else if (ft.is_struct() && !ft.nullable && v.field_layouts[k] && !zero_valid(v.field_layouts[k]->index)) ok = false;
    }
    v.zero_valid = ok;
    state[i] = 2;
    return ok;
  };
  for (std::size_t i = 0; i < values_.size(); ++i) zero_valid(i);
  // Non-generic classes and interfaces up front (parents first, on demand).
  for (const ClassInfo& c : m.classes)
    if (!c.is_generic() && c.name != "String") mt_for(Type::ref_class(c.name));

  u8_array_mt_ = mt_for(Type::ref_array(Type::u8()));
  u8_immutable_array_mt_ = mt_for(Type::ref_array(Type::u8(), ArrayKind::Immutable));
  if (m.find_class("String")) {
    MethodTable* s = const_cast<MethodTable*>(mt_for(Type::ref_string()));
    s->element = u8_immutable_array_mt_;
    string_mt_ = s;
  } else {
    MethodTable* s = make("String");
    s->kind = ObjectKind::Class;
    s->base_size = sizeof(StringObject);
    s->ref_runs = {{kObjectHeaderSize, 1}};
    s->element = u8_immutable_array_mt_;
    s->field_offsets = {kObjectHeaderSize, kObjectHeaderSize + 8};
    string_mt_ = s;
    by_type_[RefType::string()] = s;
  }
  string_array_mt_ = mt_for(Type::ref_array(Type::ref_string()));

  // Closed array types mentioned anywhere.
  auto intern = [&](Type t) {
    if (!t.has_params()) mt_for(t);
  };
  for (const GlobalInfo& g : m.globals) intern(g.type);
  for (const ClassInfo& c : m.classes) {
    for (const FieldInfo& f : c.fields) intern(f.type);
    for (const VMethodInfo& vm : c.vtable) {
      intern(vm.ret);
      for (Type pt : vm.params) intern(pt);
    }
  }
  for (const Function& fn : m.functions) {
    intern(fn.ret);
    for (Type cap : fn.captures) intern(cap);
    for (const RegInfo& r : fn.regs) intern(r.type);
    for (Type to : fn.type_ops) intern(to);
  }
}

const MethodTable* TypeTable::mt_for(Type t) const {
  // Keyed by the exact referenced type. That excludes only the outer nullable
  // bit (`List<String>?` shares `List<String>`). Argument, element and
  // signature nullability stay in the key (`List<String?>` does not).
  if (!t.is_ref() || !t.ref_type || t.has_params()) return nullptr;
  if (auto it = by_type_.find(t.ref_type); it != by_type_.end()) return it->second;
  if (t.is_func()) {
    for (Type p : t.fn_params())
      if (p.is_ref() && !p.is_untyped_ref() && !mt_for(p)) return nullptr;
    Type r = t.fn_ret();
    if (r.is_ref() && !r.is_untyped_ref() && !mt_for(r)) return nullptr;
    MethodTable* mt = make(t.ref_type->name);
    mt->kind = ObjectKind::Closure;
    mt->base_size = kClosureDataOffset;
    by_type_[t.ref_type] = mt;
    adopt_any_vtable(mt);
    return mt;
  }
  if (!t.is_array()) return make_class(t);
  Type elem = t.element();
  MethodTable* mt = make(t.ref_type->name);
  mt->kind = ObjectKind::Array;
  mt->element_kind = elem.is_opt_value() ? TypeKind::Struct : elem.kind;  // an inline value
  mt->base_size = kArrayDataOffset;
  mt->component_size = elem.is_struct() ? struct_size(elem) : storage_size(elem);
  if (const ValueLayout* v = value_layout(elem)) mt->ref_runs = v->ref_runs;  // per element, at `component_size` stride
  by_type_[t.ref_type] = mt;
  adopt_any_vtable(mt);
  mt->element = mt_for(elem);  // after registering, so recursion terminates
  if (t.array_kind() == ArrayKind::ReadOnly) {
    mt->is_abstract = true;  // no object has this type
  } else {
    // The read-only view is the supertype of both: `is.type` follows `parent`.
    mt->parent = mt_for(Type::ref_array(elem, ArrayKind::ReadOnly));
    mt->fast.parent = mt->parent;
  }
  return mt;
}

const ValueLayout* TypeTable::value_layout(Type t) const {
  if (!t.is_struct()) return nullptr;
  auto it = values_by_name_.find(t.struct_name());
  return it == values_by_name_.end() ? nullptr : it->second;
}

uint32_t TypeTable::struct_size(Type t) const {
  if (t.is_opt_value() && !t.is_struct()) return storage_size(t);
  const ValueLayout* v = value_layout(t);
  return v ? v->size_of(t.nullable) : 0;
}

uint32_t TypeTable::flag_offset(Type t) const {
  const ValueLayout* v = value_layout(t);
  return v ? v->opt.flag : 0;
}

// Arrays and function values have no class, but are `Any`: calls of its
// virtual methods on them use its implementations.
void TypeTable::adopt_any_vtable(MethodTable* mt) const {
  if (module_.class_index("Any") == kUnresolved) return;
  const MethodTable* any = mt_for(Type::ref_class("Any"));
  if (!any) return;
  mt->num_vslots = any->num_vslots;
  mt->vtable = any->vtable;
  mt->vtable_bodies.assign(mt->vtable.size(), nullptr);
  mt->vtable_ids.assign(mt->vtable.size(), kNoBodyId);
  mt->fast.vtable_ids = mt->vtable_ids.data();
}

// A class (or String) type, closed. Parents and interfaces are created first
// (recursively), with the exact type arguments; field types only need their kinds.
const MethodTable* TypeTable::make_class(Type t) const {
  if (t.class_name() == "Any" && t.type_args().empty() && module_.class_index("Any") == kUnresolved) {
    MethodTable* any = make("Any");
    any->kind = ObjectKind::Class;
    any->is_abstract = true;
    any->is_any = true;
    by_type_[t.ref_type] = any;
    return any;
  }
  uint32_t idx = module_.class_index(t.class_name());
  if (idx == kUnresolved) return nullptr;  // unknown class (module not verified)
  const ClassInfo& c = module_.classes[idx];
  std::span<const Type> args = t.type_args();
  if (args.size() != c.type_params.size()) return nullptr;
  auto fail = [&](std::string msg) -> const MethodTable* {
    error_ = std::format("invalid instantiation {}: {}", t.ref_type->name, msg);
    return nullptr;
  };
  // Supertypes first; a cycle cannot reach back here in a verified module.
  const MethodTable* parent = nullptr;
  if (!c.is_interface && c.parent_index < module_.classes.size()) {
    auto pt = Type::ref_class(c.parent, c.parent_args).subst(args);
    if (!pt || !(parent = mt_for(*pt))) return fail(std::format("parent {} is invalid", c.parent));
  }
  std::vector<InterfaceEntry> itables;
  for (const IfaceImplInfo& ii : c.iface_impls) {
    auto it = Type::ref_class(ii.iface, ii.iface_args).subst(args);
    const MethodTable* imt = it ? mt_for(*it) : nullptr;
    if (!imt) return fail(std::format("interface {} is invalid", ii.iface));
    // The type arguments can make two entries the same interface (`class C<T> : I<T>, I<Int>` with T = Int): both
    // are fine while they dispatch alike, but a call could not tell which one is meant otherwise.
    for (const InterfaceEntry& other : itables)
      if (other.iface == imt && other.methods != ii.impl_indices)
        return fail(std::format("it implements {} twice, differently", imt->name));
    itables.push_back({imt, ii.impl_indices, std::vector<const void*>(ii.impl_indices.size(), nullptr),
                       std::vector<uint32_t>(ii.impl_indices.size(), kNoBodyId)});
  }
  std::vector<Type> field_types;
  for (const FieldInfo& f : c.fields) {
    auto ft = f.type.subst(args);
    if (!ft) return fail(std::format("field '{}' would have invalid type {}", f.name, to_string(f.type)));
    field_types.push_back(*ft);
  }
  if (auto it = by_type_.find(t.ref_type); it != by_type_.end()) return it->second;  // made while recursing
  ClassLayout parent_layout;
  if (parent) {
    parent_layout.instance_size = parent->base_size;
    parent_layout.ref_runs = parent->ref_runs;
  }
  ClassLayout l = compute_class_layout(field_types, parent ? &parent_layout : nullptr, &module_);
  if (!l.error.empty()) return fail(l.error);

  MethodTable* mt = make(t.ref_type->name);
  mt->kind = ObjectKind::Class;
  mt->is_interface = c.is_interface;
  mt->is_abstract = c.is_abstract;
  mt->is_any = c.name == "Any";
  mt->class_index = idx;
  mt->type_args.assign(args.begin(), args.end());
  mt->parent = parent;
  mt->fast.parent = parent;
  by_type_[t.ref_type] = mt;
  if (c.is_interface) return mt;
  mt->base_size = l.instance_size;
  mt->ref_runs = std::move(l.ref_runs);
  mt->field_offsets = std::move(l.field_offsets);
  mt->num_vslots = static_cast<uint32_t>(c.vtable.size());
  for (const VMethodInfo& vm : c.vtable) mt->vtable.push_back(vm.impl_index);
  mt->vtable_bodies.assign(c.vtable.size(), nullptr);
  mt->vtable_ids.assign(c.vtable.size(), kNoBodyId);
  mt->fast.vtable_ids = mt->vtable_ids.data();
  mt->itables = std::move(itables);
  mt->itables_fast.reserve(mt->itables.size());
  for (const InterfaceEntry& ie : mt->itables) mt->itables_fast.push_back({ie.iface, ie.body_ids.data()});
  mt->fast.itables_fast = mt->itables_fast.data();
  mt->fast.itables_count = static_cast<uint32_t>(mt->itables_fast.size());
  return mt;
}

const MethodTable* TypeTable::make_closure_mt(const MethodTable* fn_mt, std::span<const Type> cap_types,
                                              std::string name) const {
  MethodTable* mt = make(std::move(name));
  mt->kind = ObjectKind::Closure;
  mt->parent = fn_mt;
  mt->fast.parent = fn_mt;
  // One 8-byte slot per capture, several for a struct.
  uint32_t slots = 0;
  for (Type t : cap_types) {
    const uint32_t offset = kClosureDataOffset + 8 * slots;
    if (t.kind == TypeKind::Ref) add_ref_slot(mt->ref_runs, offset);
    else if (const ValueLayout* v = value_layout(t))
      for (const GcRun& run : v->ref_runs)
        for (uint32_t k = 0; k < run.count; ++k) add_ref_slot(mt->ref_runs, offset + run.offset + 8 * k);
    slots += t.is_wide() ? (struct_size(t) + 7) / 8 : 1;
  }
  mt->base_size = static_cast<uint32_t>(closure_size(slots));
  adopt_any_vtable(mt);
  return mt;
}

}  // namespace kit
