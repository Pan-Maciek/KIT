#include "runtime/layout.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <functional>
#include <memory>
#include <numeric>
#include <unordered_set>

namespace kit {

namespace {

// Address space only: pages are committed as tables are made. Offsets into it fit a u32.
constexpr std::size_t kMetadataReservation = std::size_t{256} << 20;
static_assert(kMetadataReservation <= UINT32_MAX);

}  // namespace

OptStructLayout opt_struct_layout(const ValueLayout& v) {
  std::vector<std::pair<uint32_t, uint32_t>> used;  // [begin, end) of each field
  used.reserve(v.field_types.size());
  for (std::size_t i = 0; i < v.field_types.size(); ++i) {
    const Type ft = v.field_types[i];
    const ValueLayout* inner = v.field_layouts[i];
    const uint32_t size = inner ? inner->size_of(ft.nullable) : storage_size(ft);
    used.emplace_back(v.field_offsets[i], v.field_offsets[i] + size);
  }
  std::sort(used.begin(), used.end());
  uint32_t free = 0;  // the first byte no field covers
  for (auto [begin, end] : used) {
    if (begin > free) break;
    free = std::max(free, end);
  }
  if (free < v.size) return {v.size, free};
  return {(v.size + 1 + v.align - 1) / v.align * v.align, v.size};
}

void add_ref_slot(std::vector<GcRun>& runs, uint32_t offset) {
  if (!runs.empty() && runs.back().offset + 8 * runs.back().count == offset) ++runs.back().count;
  else runs.push_back({offset, 1});
}

void add_value_refs(const ValueLayout& v, uint32_t base, std::vector<GcRun>& runs) {
  for (const GcRun& run : v.ref_runs)
    for (uint32_t k = 0; k < run.count; ++k) add_ref_slot(runs, base + run.offset + 8 * k);
}

ClassLayout compute_class_layout(std::span<const Type> field_types, const TypeTable* types,
                                 std::span<const std::size_t> leading) {
  ClassLayout l;
  l.field_offsets.assign(field_types.size(), 0);

  // Refs first, then by decreasing size (= alignment for primitives);
  // stable sort keeps the order of `leading`, then declaration order, within each group.
  std::vector<std::size_t> order(leading.begin(), leading.end());
  std::vector<uint8_t> leads(field_types.size(), 0);
  for (std::size_t i : leading) leads[i] = 1;
  for (std::size_t i = 0; i < field_types.size(); ++i)
    if (!leads[i]) order.push_back(i);
  // Size and alignment of a field (a primitive's alignment is its size).
  auto size_align = [&](std::size_t i) -> std::pair<uint32_t, uint32_t> {
    Type t = field_types[i];
    if (t.is_struct()) {
      const ValueLayout* v = types ? types->value_layout(t) : nullptr;
      if (!v) {
        if (l.error.empty()) l.error = std::format("struct '{}' has no known layout", t.ref_type->name);
        return {1, 1};
      }
      return {v->size_of(t.nullable), v->align};
    }
    const uint32_t size = std::max<uint32_t>(storage_size(t), 1);
    return {size, t.is_opt_value() ? size / 2 : size};
  };
  auto rank = [&](std::size_t i) {
    const uint32_t group = leads[i] ? 0u : 32u;
    return group + (field_types[i].is_ref() ? 0u : 16u - size_align(i).second);
  };
  std::ranges::stable_sort(order, {}, rank);

  uint32_t offset = kObjectHeaderSize;
  for (std::size_t i : order) {
    const auto [size, align] = size_align(i);
    offset = (offset + align - 1) / align * align;
    l.field_offsets[i] = offset;
    offset += size;
    if (field_types[i].is_ref()) add_ref_slot(l.ref_runs, l.field_offsets[i]);  // extends a run that ends here
  }
  l.end = offset;
  l.instance_size = static_cast<uint32_t>(align8(offset));
  // References inside struct fields (an optional struct's too: null while it is absent).
  if (types) {
    for (std::size_t i = 0; i < field_types.size(); ++i)
      if (const ValueLayout* v = types->value_layout(field_types[i])) add_value_refs(*v, l.field_offsets[i], l.ref_runs);
  }
  return l;
}

ClassLayout compute_class_layout(const ClassInfo& cls) {
  std::vector<Type> types;
  for (const FieldInfo& f : cls.fields) types.push_back(f.type);
  return compute_class_layout(types);  // a struct field makes an error: no module to size it
}

std::byte* TypeTable::meta_alloc(std::size_t size) const {
  const std::size_t at = arena_used_;
  if (size > arena_.size() - at) {
    std::fprintf(stderr, "kit: out of type metadata space (%zu MB)\n", arena_.size() >> 20);
    std::abort();
  }
  arena_used_ = at + align8(size);
  return arena_.begin() + at;
}

template <typename T>
MetaSpan<T> TypeTable::meta_array(std::size_t n, const T& init) const {
  static_assert(std::is_trivially_destructible_v<T> && alignof(T) <= 8);
  if (n == 0) return {};
  std::byte* at = meta_alloc(n * sizeof(T));
  std::uninitialized_fill_n(reinterpret_cast<T*>(at), n, init);
  return {static_cast<uint32_t>(at - arena_.begin()), static_cast<uint32_t>(n)};
}

template <typename T>
MetaSpan<T> TypeTable::meta_copy(std::span<const T> from) const {
  static_assert(std::is_trivially_destructible_v<T> && alignof(T) <= 8);
  if (from.empty()) return {};
  std::byte* at = meta_alloc(from.size() * sizeof(T));
  std::uninitialized_copy_n(from.begin(), from.size(), reinterpret_cast<T*>(at));
  return {static_cast<uint32_t>(at - arena_.begin()), static_cast<uint32_t>(from.size())};
}

MethodTable* TypeTable::make(std::string_view name) const {
  std::byte* at = meta_alloc(sizeof(MethodTable));
  auto* mt = new (at) MethodTable();
  mt->mt_off = static_cast<uint32_t>(at - arena_.begin());
  assert(mt->mt_off >= kFirstMethodTableOff && (mt->mt_off & 7) == 0);
  const MetaSpan<char> chars = meta_copy<char>({name.data(), name.size()});
  mt->name = {chars.off, chars.count};
  owned_.push_back(mt);
  return mt;
}

void TypeTable::set_gvm(const MethodTable* mt, uint32_t id, uint32_t body_id) const {
  std::vector<uint32_t>& ids = gvm_ids_[mt];
  if (id >= ids.size()) ids.resize(id + 1, kNoBodyId);
  ids[id] = body_id;
  auto* table = const_cast<MethodTable*>(mt);
  table->gvm_ids = ids.data();
  table->gvm_count = static_cast<uint32_t>(ids.size());
}

TypeTable::TypeTable(const Module& m, const SavedTypes* saved) : module_(m), arena_(kMetadataReservation) {
  if (saved) {
    restore(*saved);
    return;
  }
  // Non-generic structs up front; instantiations of generic ones on first use.
  for (const StructInfo& st : m.structs)
    if (!st.is_generic() && !value_layout(Type::struct_(st.name)) && error_.empty())
      error_ = std::format("struct '{}' has no valid layout", st.name);
  // Non-generic classes and interfaces up front (interfaces first, on demand).
  for (const ClassInfo& c : m.classes)
    if (!c.is_generic() && c.name != "String") mt_for(Type::ref_class(c.name));

  u8_array_mt_ = mt_for(Type::ref_array(Type::u8()));
  u8_immutable_array_mt_ = mt_for(Type::ref_array(Type::u8(), ArrayKind::Immutable));
  if (m.find_class("String")) {
    string_mt_ = mt_for(Type::ref_string());
  } else {
    MethodTable* s = make("String");
    s->kind = ObjectKind::Class;
    s->base_size = kStringDataOffset;
    s->inline_len_off = kStringLengthOffset;
    s->component_size = 1;
    s->element_kind = TypeKind::U8;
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
  for (uint32_t i = 0; i < m.function_count(); ++i) {
    const Function& fn = m.function(i);
    intern(fn.ret);
    for (Type cap : fn.captures) intern(cap);
    for (const RegInfo& r : fn.regs) intern(r.type);
    for (Type to : fn.type_ops) intern(to);
  }
}

void TypeTable::restore(const SavedTypes& saved) {
  std::memcpy(arena_.begin() + kFirstMethodTableOff, saved.arena.data() + kFirstMethodTableOff,
              saved.arena.size() - kFirstMethodTableOff);
  arena_used_ = saved.arena.size();
  for (const auto& [offset, type] : saved.type_args)
    *reinterpret_cast<Type*>(arena_.begin() + offset) = saved.types[type];
  owned_.reserve(saved.tables.size());
  by_type_.reserve(saved.tables.size());
  for (const auto& [mt_off, type] : saved.tables) {
    owned_.push_back(reinterpret_cast<MethodTable*>(arena_.begin() + mt_off));
    if (type != kNoIndex) by_type_.emplace(saved.types[type].ref_type, owned_.back());
  }
  for (uint32_t type : saved.values) value_layout(saved.types[type]);
  for (const auto& [mt_off, method, body] : saved.gvm_bodies) set_gvm(meta_at<MethodTable>(mt_base(), mt_off), method, body);
  string_mt_ = mt_for(Type::ref_string());
  u8_array_mt_ = mt_for(Type::ref_array(Type::u8()));
  u8_immutable_array_mt_ = mt_for(Type::ref_array(Type::u8(), ArrayKind::Immutable));
  string_array_mt_ = mt_for(Type::ref_array(Type::ref_string()));
}

void TypeTable::save(SavedWriter& out, TypeWriter& types) const {
  std::vector<std::byte> arena(arena_.begin(), arena_.begin() + arena_used_);
  std::vector<SavedTable> tables;
  std::vector<SavedTypeArg> type_args;
  std::vector<SavedGvmBody> gvm_bodies;
  std::unordered_map<const MethodTable*, const RefType*> type_of;
  for (const auto& [type, mt] : by_type_) type_of.emplace(mt, type);
  for (const MethodTable* mt : owned_) {
    const auto it = type_of.find(mt);
    tables.push_back({mt->mt_off, it == type_of.end() ? kNoIndex : types.add(Type(it->second))});
    // What an address is part of is filled in again by restore().
    auto* copy = reinterpret_cast<MethodTable*>(arena.data() + mt->mt_off);
    copy->gvm_ids = nullptr;
    copy->gvm_count = 0;
    for (uint32_t id = 0; id < mt->gvm_count; ++id)
      if (mt->gvm_ids[id] != kNoBodyId) gvm_bodies.push_back({mt->mt_off, id, mt->gvm_ids[id]});
    for (std::size_t i = 0; i < mt->type_args.size(); ++i) {
      const auto offset = static_cast<uint32_t>(mt->type_args.off + i * sizeof(Type));
      type_args.push_back({offset, types.add(mt->type_args.span(mt_base())[i])});
      std::memset(arena.data() + offset, 0, sizeof(Type));
    }
  }
  std::vector<uint32_t> values;
  for (const auto& v : values_) values.push_back(types.add(v->type));
  out.put(SavedPart::Arena, arena);
  out.put(SavedPart::Tables, tables);
  out.put(SavedPart::TypeArgs, type_args);
  out.put(SavedPart::GvmBodies, gvm_bodies);
  out.put(SavedPart::Values, values);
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
    adopt_any(mt);
    return mt;
  }
  if (!t.is_array()) return make_class(t);
  Type elem = t.element();
  MethodTable* mt = make(t.ref_type->name);
  mt->kind = ObjectKind::Array;
  mt->element_kind = elem.is_opt_value() ? TypeKind::Struct : elem.kind;  // an inline value
  mt->base_size = kArrayDataOffset;
  mt->inline_len_off = kOffArrayLengthField;
  mt->component_size = elem.is_struct() ? struct_size(elem) : storage_size(elem);
  if (const ValueLayout* v = value_layout(elem))
    mt->ref_runs = meta_copy<GcRun>(v->ref_runs);  // per element, at `component_size` stride
  by_type_[t.ref_type] = mt;
  adopt_any(mt);
  const MethodTable* element = mt_for(elem);  // after registering, so recursion terminates
  mt->element_off = element ? element->mt_off : 0;
  if (t.array_kind() == ArrayKind::ReadOnly) {
    mt->has_no_instances = true;
  } else {
    // The read-only view is the supertype of both: `is.type` follows `supertype_off`.
    const MethodTable* view = mt_for(Type::ref_array(elem, ArrayKind::ReadOnly));
    mt->supertype_off = view ? view->mt_off : 0;
  }
  return mt;
}

const ValueLayout* TypeTable::value_layout(Type t) const {
  if (!t.is_struct() || t.has_params()) return nullptr;
  if (auto it = values_by_type_.find(t.ref_type); it != values_by_type_.end()) return it->second;
  return make_value(t.non_null());
}

// The layout of closed struct type `t`: the declared one for a non-generic struct, a sequential one (each field at
// the next multiple of its alignment) for an instantiation of a generic struct.
const ValueLayout* TypeTable::make_value(Type t) const {
  const uint32_t si = module_.struct_index(t.struct_name());
  if (si == kUnresolved) return nullptr;
  const StructInfo& st = module_.structs[si];
  std::span<const Type> args = t.type_args();
  auto fail = [&](std::string msg) -> const ValueLayout* {
    error_ = std::format("invalid struct {}: {}", to_string(t), msg);
    return nullptr;
  };
  if (args.size() != st.type_params.size()) return fail("wrong number of type arguments");
  if (!in_progress_.insert(t.ref_type).second) return fail("it contains itself");  // rejected by the verifier
  struct Done {
    std::unordered_set<const RefType*>& set;
    const RefType* rt;
    ~Done() { set.erase(rt); }
  } done{in_progress_, t.ref_type};

  auto v = std::make_unique<ValueLayout>();
  v->info = &st;
  v->index = si;
  v->type = t;
  v->box_class = st.box_class;
  uint32_t offset = 0, align = 1;
  for (const StructField& f : st.fields) {
    auto ft = f.type.subst(args);
    if (!ft || ft->is_byref() || ft->is_void()) return fail(std::format("field '{}' would have an invalid type", f.name));
    const ValueLayout* inner = nullptr;
    uint32_t size, falign;
    if (ft->is_struct()) {
      if (!(inner = value_layout(*ft))) return error_.empty() ? fail(std::format("field '{}' has no layout", f.name)) : nullptr;
      size = inner->size_of(ft->nullable);
      falign = inner->align;
    } else {
      size = std::max<uint32_t>(storage_size(*ft), 1);
      falign = ft->is_opt_value() ? size / 2 : size;
    }
    uint32_t at = f.offset;
    if (st.is_generic()) {
      at = (offset + falign - 1) / falign * falign;
      offset = at + size;
      align = std::max(align, falign);
    }
    v->field_types.push_back(*ft);
    v->field_offsets.push_back(at);
    v->field_layouts.push_back(inner);
    if (ft->is_ref()) add_ref_slot(v->ref_runs, at);
    else if (inner) add_value_refs(*inner, at, v->ref_runs);
    if (ft->is_ref() && !ft->nullable) v->zero_valid = false;
    if (inner && !ft->nullable && !inner->zero_valid) v->zero_valid = false;
  }
  if (st.is_generic()) {
    v->align = align;
    v->size = std::max<uint32_t>((offset + align - 1) / align * align, 1);
    if (v->size > kMaxStructSize) return fail(std::format("it would take {} bytes, more than {}", v->size, kMaxStructSize));
  } else {
    v->size = st.size;
    v->align = std::max<uint32_t>(st.align, 1);
  }
  v->frame_slots = (v->size + 7) / 8;
  v->opt = opt_struct_layout(*v);
  v->opt_frame_slots = (v->opt.size + 7) / 8;
  v->id = static_cast<uint32_t>(values_.size());
  values_.push_back(std::move(v));
  values_by_type_[t.ref_type] = values_.back().get();
  return values_.back().get();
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

// Arrays and function values have no class, but are `Any`: they implement it as any class does, with an interface
// entry whose methods are its default methods and the dispatch table of its colors (0..N-1, which no other interface
// of theirs takes). A module without a trait `Any` leaves them without.
void TypeTable::adopt_any(MethodTable* mt) const {
  const uint32_t any_index = module_.class_index("Any");
  if (any_index == kUnresolved) return;
  const ClassInfo& ac = module_.classes[any_index];
  if (!ac.is_interface) return;  // the verifier rejects an `Any` that is not a trait
  const MethodTable* any = mt_for(Type::ref_class("Any"));
  if (!any) return;
  mt->itables = meta_array<InterfaceEntry>(1, {});
  mt->itables_fast = meta_array<InterfaceDispatch>(1, {});
  InterfaceEntry& ie = mt->itables.span(mt_base())[0];
  ie.iface_off = any->mt_off;
  ie.methods = meta_array<uint32_t>(ac.vtable.size(), 0);
  for (std::size_t i = 0; i < ac.vtable.size(); ++i) ie.methods.span(mt_base())[i] = ac.vtable[i].impl_index;
  ie.body_ids = meta_array<uint32_t>(ac.vtable.size(), kNoBodyId);
  mt->itables_fast.span(mt_base())[0] = {any->mt_off, ie.body_ids.off};
  uint32_t colors = 0;
  bool colored = true;
  for (const VMethodInfo& vm : ac.vtable) {
    if (vm.color == kNoColor) colored = false;
    else colors = std::max(colors, vm.color + 1);
  }
  if (colored && colors != 0) {
    mt->dispatch_count = colors;
    mt->dispatch_ids_off = meta_array<uint32_t>(colors, kNoBodyId).off;
  }
}

// The fields of `c` that implement the properties of its trait, in the trait's slot order, so that every
// implementor which stores them all lays them out alike, however it declares them: the JIT then reads them at one
// offset (jit/share/lifecycle.cpp). This is for a class with one trait (and that trait's supertraits, and `Any`);
// unrelated traits would each want the front of the object. They are the fields the generated trait getters and setters
// (GeneratedKind::TraitGetter / TraitSetter) read and write; only the class's own count, as an accessor of another
// class's field reads it where that class has it.
std::vector<uint32_t> TypeTable::trait_fields(const ClassInfo& c, uint32_t class_index) const {
  // Whether the trait `sub` has `super` among its supertraits, direct or not.
  auto extends = [&](uint32_t sub, const std::string& super) {
    std::vector<uint32_t> traits{sub};
    for (std::size_t at = 0; at < traits.size() && traits[at] < module_.classes.size(); ++at)
      for (const std::string& name : module_.classes[traits[at]].super_interfaces) {
        if (name == super) return true;
        const uint32_t next = module_.class_index(name);
        if (std::ranges::find(traits, next) == traits.end()) traits.push_back(next);
      }
    return false;
  };
  const IfaceImplInfo* trait = nullptr;  // the one that extends every other
  for (const IfaceImplInfo& ii : c.iface_impls) {
    if (ii.iface == "Any") continue;
    if (!trait || extends(ii.iface_index, trait->iface)) trait = &ii;
  }
  std::vector<uint32_t> out;
  if (!trait) return out;
  for (const IfaceImplInfo& ii : c.iface_impls)
    if (&ii != trait && ii.iface != "Any" && !extends(trait->iface_index, ii.iface)) return out;
  for (uint32_t impl : trait->impl_indices) {
    if (impl >= module_.function_count()) continue;
    const Function& fn = module_.function(impl);
    if (fn.meta.generated != GeneratedKind::TraitGetter && fn.meta.generated != GeneratedKind::TraitSetter) continue;
    for (const Block& blk : fn.blocks)
      for (const Instr& in : blk.instrs) {
        const Shape shape = op_info(in).shape;
        if (shape != Shape::FieldLoad && shape != Shape::FieldStore) continue;
        const MemberRef& mr = fn.members[static_cast<std::size_t>(in.imm)];
        if (mr.class_index != class_index || mr.field_index >= c.fields.size() || c.fields[mr.field_index].inline_array)
          continue;
        if (std::ranges::find(out, mr.field_index) == out.end()) out.push_back(mr.field_index);
      }
  }
  return out;
}

// A class (or String) type, closed. Interfaces are created first
// (recursively), with the exact type arguments; field types only need their kinds.
const MethodTable* TypeTable::make_class(Type t) const {
  if (t.class_name() == "Any" && t.type_args().empty() && module_.class_index("Any") == kUnresolved) {
    MethodTable* any = make("Any");
    any->kind = ObjectKind::Class;
    any->has_no_instances = true;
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
  // Interfaces first; a cycle cannot reach back here in a verified module.
  std::vector<std::pair<const MethodTable*, const std::vector<uint32_t>*>> impls;  // interface, its methods
  for (const IfaceImplInfo& ii : c.iface_impls) {
    auto it = Type::ref_class(ii.iface, ii.iface_args).subst(args);
    const MethodTable* imt = it ? mt_for(*it) : nullptr;
    if (!imt) return fail(std::format("interface {} is invalid", ii.iface));
    // The type arguments can make two entries the same interface (`class C<T> : I<T>, I<Int>` with T = Int): both
    // are fine while they dispatch alike, but a call could not tell which one is meant otherwise.
    for (const auto& [other, methods] : impls)
      if (other == imt && *methods != ii.impl_indices)
        return fail(std::format("it implements {} twice, differently", imt->name_view(mt_base())));
    impls.emplace_back(imt, &ii.impl_indices);
  }
  // The fields that take a slot; the inline array (at most one) is a tail that follows them instead.
  std::vector<Type> field_types;
  std::vector<std::size_t> slot_fields;  // per entry of field_types: the ClassInfo::fields index
  std::size_t inline_field = c.fields.size();
  Type inline_elem;
  for (std::size_t i = 0; i < c.fields.size(); ++i) {
    const FieldInfo& f = c.fields[i];
    auto ft = f.type.subst(args);
    if (!ft) return fail(std::format("field '{}' would have invalid type {}", f.name, to_string(f.type)));
    if (f.inline_array) {
      if (inline_field != c.fields.size()) return fail("it has more than one inline array");
      if (!ft->is_array() || ft->array_kind() == ArrayKind::ReadOnly)
        return fail(std::format("inline field '{}' is not an Array or ImmutableArray", f.name));
      inline_elem = ft->element();
      if (inline_elem.is_ref() || inline_elem.is_struct() || inline_elem.is_opt_value() || storage_size(inline_elem) == 0)
        return fail(std::format("inline field '{}' has a non-primitive element type", f.name));
      inline_field = i;
      continue;
    }
    field_types.push_back(*ft);
    slot_fields.push_back(i);
  }
  if (auto it = by_type_.find(t.ref_type); it != by_type_.end()) return it->second;  // made while recursing
  // The fields that implement its trait's properties go first (docs/design/traits-and-composition.md §5A).
  std::vector<std::size_t> leading;
  if (!c.is_interface)
    for (uint32_t fi : trait_fields(c, idx))
      for (std::size_t k = 0; k < slot_fields.size(); ++k)
        if (slot_fields[k] == fi) leading.push_back(k);
  ClassLayout l = compute_class_layout(field_types, this, leading);
  if (!l.error.empty()) return fail(l.error);

  if (c.name == kNativePtrName && (!c.fields.empty() || c.is_interface ||
                                   c.type_params.size() != 1 || c.is_immortal()))
    return fail("invalid NativePtr layout");
  if (c.name == kNativeBufferName && (!c.fields.empty() || c.is_interface || c.is_generic() || c.is_immortal()))
    return fail("invalid NativeBuffer layout");
  MethodTable* mt = make(t.ref_type->name);
  mt->kind = ObjectKind::Class;
  mt->is_interface = c.is_interface;
  mt->is_any = c.name == "Any";
  mt->class_index = idx;
  mt->type_args = meta_copy<Type>(args);
  by_type_[t.ref_type] = mt;
  if (c.is_interface) return mt;
  mt->is_native_buffer = c.name == kNativeBufferName;
  mt->base_size = mt->is_native_buffer ? sizeof(NativeBufferObject) : l.instance_size;
  if (c.name == kNativePtrName) mt->base_size = sizeof(NativePtrObject);
  std::vector<uint32_t> field_offsets(c.fields.size(), 0);
  for (std::size_t i = 0; i < slot_fields.size(); ++i) field_offsets[slot_fields[i]] = l.field_offsets[i];
  if (inline_field != c.fields.size()) {
    // The count follows the fixed fields (not their padding to 8), the elements follow the count at their alignment.
    const uint32_t len_off = (l.end + 3) / 4 * 4;
    const uint32_t elem_size = storage_size(inline_elem);
    const uint32_t data_off = (len_off + 4 + elem_size - 1) / elem_size * elem_size;
    mt->base_size = data_off;
    mt->component_size = elem_size;
    mt->element_kind = inline_elem.kind;
    mt->inline_len_off = len_off;
    field_offsets[inline_field] = data_off;
  }
  mt->ref_runs = meta_copy<GcRun>(l.ref_runs);
  mt->field_offsets = meta_copy<uint32_t>(field_offsets);
  if (module_.num_dispatch_colors != 0) {
    mt->dispatch_count = module_.num_dispatch_colors;
    mt->dispatch_ids_off = meta_array<uint32_t>(mt->dispatch_count, kNoBodyId).off;
  }
  mt->itables = meta_array<InterfaceEntry>(impls.size(), {});
  mt->itables_fast = meta_array<InterfaceDispatch>(impls.size(), {});
  for (std::size_t i = 0; i < impls.size(); ++i) {
    const auto& [iface, methods] = impls[i];
    InterfaceEntry& ie = mt->itables.span(mt_base())[i];
    ie.iface_off = iface->mt_off;
    ie.methods = meta_copy<uint32_t>(*methods);
    ie.body_ids = meta_array<uint32_t>(methods->size(), kNoBodyId);
    mt->itables_fast.span(mt_base())[i] = {iface->mt_off, ie.body_ids.off};
  }
  return mt;
}

const MethodTable* TypeTable::make_closure_mt(const MethodTable* fn_mt, std::span<const Type> cap_types,
                                              std::string_view name) const {
  MethodTable* mt = make(name);
  mt->kind = ObjectKind::Closure;
  mt->supertype_off = fn_mt->mt_off;
  // One 8-byte slot per capture, several for a struct.
  uint32_t slots = 0;
  std::vector<GcRun> ref_runs;
  for (Type t : cap_types) {
    const uint32_t offset = kClosureDataOffset + 8 * slots;
    if (t.kind == TypeKind::Ref) add_ref_slot(ref_runs, offset);
    else if (const ValueLayout* v = value_layout(t)) add_value_refs(*v, offset, ref_runs);
    slots += t.is_wide() ? (struct_size(t) + 7) / 8 : 1;
  }
  mt->ref_runs = meta_copy<GcRun>(ref_runs);
  mt->base_size = static_cast<uint32_t>(closure_size(slots));
  adopt_any(mt);
  return mt;
}

}  // namespace kit
