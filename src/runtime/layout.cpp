#include "runtime/layout.h"

#include <algorithm>
#include <numeric>

namespace kit {

ClassLayout compute_class_layout(const ClassInfo& cls, const ClassLayout* parent_layout) {
  ClassLayout l;
  l.field_offsets.assign(cls.fields.size(), 0);
  if (parent_layout) l.ref_runs = parent_layout->ref_runs;

  // Own fields: refs first, then by decreasing size (= alignment for primitives);
  // stable sort keeps declaration order within each group.
  std::vector<std::size_t> order(cls.fields.size());
  std::iota(order.begin(), order.end(), 0);
  auto rank = [&](std::size_t i) {
    Type t = cls.fields[i].type;
    return t.is_ref() ? 0u : 16u - storage_size(t);
  };
  std::ranges::stable_sort(order, {}, rank);

  uint32_t start = parent_layout ? parent_layout->instance_size : kObjectHeaderSize;
  uint32_t offset = start;
  uint32_t num_refs = 0;
  for (std::size_t i : order) {
    uint32_t size = storage_size(cls.fields[i].type);
    offset = (offset + size - 1) / size * size;  // align to own size
    l.field_offsets[i] = offset;
    offset += size;
    if (cls.fields[i].type.is_ref()) ++num_refs;
  }
  l.instance_size = static_cast<uint32_t>(align8(offset));
  if (num_refs) {
    if (!l.ref_runs.empty() && l.ref_runs.back().offset + l.ref_runs.back().count * 8 == start) {
      l.ref_runs.back().count += num_refs;
    } else {
      l.ref_runs.push_back({start, num_refs});
    }
  }
  return l;
}

MethodTable* TypeTable::make(std::string name) {
  owned_.push_back(std::make_unique<MethodTable>());
  MethodTable* mt = owned_.back().get();
  mt->name = std::move(name);
  return mt;
}

TypeTable::TypeTable(const Module& m) {
  // First pass: allocate a MethodTable for every class/interface so pointers are stable.
  classes_.reserve(m.classes.size());
  for (const ClassInfo& c : m.classes) {
    MethodTable* mt = make(c.name);
    mt->kind = ObjectKind::Class;
    mt->is_interface = c.is_interface;
    mt->is_abstract = c.is_abstract;
    by_type_[Type::ref_class(c.name).ref_type] = mt;
    classes_.push_back({{}, mt});
  }
  // Second pass: compute layouts parent-first, then populate vtables and itables.
  std::vector<uint8_t> state(m.classes.size(), 0);  // 0=unvisited, 1=in-progress, 2=done
  auto build_layout = [&](auto& self, uint32_t idx) -> const ClassLayout* {
    if (state[idx] == 2) return &classes_[idx].layout;
    if (state[idx] == 1) return nullptr;  // cycle (unverified module)
    state[idx] = 1;
    const ClassInfo& c = m.classes[idx];
    const ClassLayout* parent_layout = nullptr;
    if (!c.is_interface && c.parent_index < m.classes.size()) {
      parent_layout = self(self, c.parent_index);
      classes_[idx].mt->parent = classes_[c.parent_index].mt;
    }
    classes_[idx].layout = compute_class_layout(c, parent_layout);
    MethodTable* mt = classes_[idx].mt;
    mt->base_size = classes_[idx].layout.instance_size;
    mt->ref_runs = classes_[idx].layout.ref_runs;
    mt->num_vslots = static_cast<uint32_t>(c.vtable.size());
    mt->vtable.reserve(c.vtable.size());
    for (const VMethodInfo& vm : c.vtable) mt->vtable.push_back(vm.impl_index);
    mt->itables.reserve(c.iface_impls.size());
    for (const IfaceImplInfo& ii : c.iface_impls) {
      if (ii.iface_index < m.classes.size()) {
        mt->itables.push_back({classes_[ii.iface_index].mt, ii.impl_indices});
      }
    }
    state[idx] = 2;
    return &classes_[idx].layout;
  };
  for (uint32_t i = 0; i < m.classes.size(); ++i) build_layout(build_layout, i);

  u8_array_mt_ = intern(Type::ref_array(Type::u8()));
  if (auto it = by_type_.find(RefType::string()); it != by_type_.end()) {
    MethodTable* s = const_cast<MethodTable*>(it->second);
    s->element = u8_array_mt_;
    string_mt_ = s;
  } else {
    MethodTable* s = make("String");
    s->kind = ObjectKind::Class;
    s->base_size = sizeof(StringObject);
    s->ref_runs = {{kObjectHeaderSize, 1}};
    s->element = u8_array_mt_;
    string_mt_ = s;
    by_type_[RefType::string()] = s;
  }
  string_array_mt_ = intern(Type::ref_array(Type::ref_string()));

  // Array types mentioned anywhere.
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
    for (const RegInfo& r : fn.regs) intern(r.type);
    for (Type to : fn.type_ops) intern(to);
  }
}

const MethodTable* TypeTable::intern(Type t) {
  t = t.erased();  // nullability is static only: Node?[] and Node[] share one MethodTable
  if (!t.ref_type) return nullptr;
  if (auto it = by_type_.find(t.ref_type); it != by_type_.end()) return it->second;
  if (!t.is_array()) return nullptr;  // unknown class (module not verified)
  Type elem = t.element();
  MethodTable* mt = make(t.ref_type->name);
  mt->kind = ObjectKind::Array;
  mt->element_kind = elem.kind;
  mt->base_size = kArrayDataOffset;
  mt->component_size = storage_size(elem);
  by_type_[t.ref_type] = mt;
  mt->element = intern(elem);  // after registering, so recursion terminates
  return mt;
}

const MethodTable* TypeTable::mt_for(Type t) const {
  t = t.erased();
  if (!t.ref_type) return nullptr;
  auto it = by_type_.find(t.ref_type);
  return it == by_type_.end() ? nullptr : it->second;
}

}  // namespace kit
