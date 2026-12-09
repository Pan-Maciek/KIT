#include "runtime/layout.h"

#include <algorithm>
#include <numeric>

namespace kit {

ClassLayout compute_class_layout(const ClassInfo& cls) {
  ClassLayout l;
  l.field_offsets.assign(cls.fields.size(), 0);

  // Refs first, then by decreasing size (= alignment for primitives); the
  // stable sort keeps declaration order within each group.
  std::vector<std::size_t> order(cls.fields.size());
  std::iota(order.begin(), order.end(), 0);
  auto rank = [&](std::size_t i) {
    Type t = cls.fields[i].type;
    return t.is_ref() ? 0u : 16u - storage_size(t);
  };
  std::ranges::stable_sort(order, {}, rank);

  uint32_t offset = kObjectHeaderSize;
  uint32_t num_refs = 0;
  for (std::size_t i : order) {
    uint32_t size = storage_size(cls.fields[i].type);
    offset = (offset + size - 1) / size * size;  // align to own size
    l.field_offsets[i] = offset;
    offset += size;
    if (cls.fields[i].type.is_ref()) ++num_refs;
  }
  l.instance_size = static_cast<uint32_t>(align8(offset));
  if (num_refs) l.ref_runs.push_back({kObjectHeaderSize, num_refs});
  return l;
}

MethodTable* TypeTable::make(std::string name) {
  owned_.push_back(std::make_unique<MethodTable>());
  MethodTable* mt = owned_.back().get();
  mt->name = std::move(name);
  return mt;
}

TypeTable::TypeTable(const Module& m) {
  // Classes first (a field may refer to any class, including later ones).
  for (const ClassInfo& c : m.classes) {
    MethodTable* mt = make(c.name);
    ClassLayout l = compute_class_layout(c);
    mt->kind = ObjectKind::Class;
    mt->base_size = l.instance_size;
    mt->ref_runs = l.ref_runs;
    by_type_[Type::ref_class(c.name).ref_type] = mt;
    classes_.push_back({std::move(l), mt});
  }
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
  for (const ClassInfo& c : m.classes)
    for (const FieldInfo& f : c.fields) intern(f.type);
  for (const Function& fn : m.functions) {
    intern(fn.ret);
    for (const RegInfo& r : fn.regs) intern(r.type);
  }
}

const MethodTable* TypeTable::intern(Type t) {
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
  if (!t.ref_type) return nullptr;
  auto it = by_type_.find(t.ref_type);
  return it == by_type_.end() ? nullptr : it->second;
}

}  // namespace kit
