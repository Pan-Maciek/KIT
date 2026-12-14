#pragma once

// Object layout and MethodTables for one module (docs/internals/memory.md §2, §4).

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include "ir/ir.h"
#include "runtime/object.h"

namespace kit {

struct ClassLayout {
  uint32_t instance_size = kObjectHeaderSize;  // incl. header, multiple of 8
  std::vector<uint32_t> field_offsets;         // byte offset from object start, per ClassInfo::fields
  std::vector<GcRun> ref_runs;                 // ref fields (one run, or none)
};

// Field order: parent prefix (if any), then own ref fields (one contiguous run,
// declaration order), then own non-ref fields by decreasing alignment (8, 4, 1).
// `field_types` are the own fields' (closed) types.
// `module` sizes struct fields; it is needed only if a field is a struct.
ClassLayout compute_class_layout(std::span<const Type> field_types, const ClassLayout* parent_layout = nullptr,
                                 const Module* module = nullptr);
ClassLayout compute_class_layout(const ClassInfo& cls, const ClassLayout* parent_layout = nullptr);

// A `struct<S>?`: the struct at offset 0 and a presence byte at `flag`, a byte no field covers (padding),
// else one past the struct, which then grows by its alignment.
struct OptStructLayout {
  uint32_t size = 0;
  uint32_t flag = 0;
};
OptStructLayout opt_struct_layout(const Module& m, const StructInfo& st);

// All MethodTables a module needs: one per exact class instantiation, `String`,
// and one per array or function type (element, argument and signature
// nullability included). Non-generic classes, `String` and the array types the
// module mentions are created at load time; instantiations of generic classes
// (`Box<i32>`, `Box<String>`, `Box<String?>`, each with its own layout) and the
// array types they need are created on first use (mt_for) and cached.
// MethodTable addresses are stable for the table's life. The outer nullable
// bit of a reference does not get a table of its own.
class TypeTable {
 public:
  explicit TypeTable(const Module& m);

  // Non-generic classes only.
  const MethodTable* class_mt(uint32_t class_index) const { return mt_for(Type::ref_class(module_.classes[class_index].name)); }
  uint32_t field_offset(uint32_t class_index, uint32_t field_index) const {
    return class_mt(class_index)->field_offsets[field_index];
  }
  const MethodTable* string_mt() const { return string_mt_; }
  const MethodTable* u8_array_mt() const { return u8_array_mt_; }
  const MethodTable* u8_immutable_array_mt() const { return u8_immutable_array_mt_; }
  const MethodTable* string_array_mt() const { return string_array_mt_; }
  // MethodTable of a closed typed ref type (class or instantiation, String,
  // array or function), created on first use. The outer nullable bit is
  // ignored; nullability of type arguments, elements and signatures is not.
  // nullptr for untyped `ref`, non-ref and open types, unknown classes, and
  // invalid instantiations (then error() says why).
  const MethodTable* mt_for(Type t) const;
  // Size in bytes of a struct or optional value (0 if the struct is unknown).
  uint32_t struct_size(Type t) const;
  // Where the presence byte of an optional value is: 0 for a primitive (see OptStructLayout for a struct).
  uint32_t flag_offset(Type t) const;
  // Creates a per-closure-site MethodTable (kind Closure, parent = `fn_mt`,
  // base_size + ref_runs derived from the closed `cap_types`).
  const MethodTable* make_closure_mt(const MethodTable* fn_mt, std::span<const Type> cap_types,
                                     std::string name) const;
  const std::string& error() const { return error_; }
  // Every MethodTable made so far, in creation order.
  std::size_t size() const { return owned_.size(); }
  const MethodTable* at(std::size_t i) const { return owned_[i].get(); }

 private:
  MethodTable* make(std::string name) const;
  const MethodTable* make_class(Type t) const;
  void adopt_any_vtable(MethodTable* mt) const;

  const Module& module_;
  mutable std::vector<std::unique_ptr<MethodTable>> owned_;
  mutable std::unordered_map<const RefType*, const MethodTable*> by_type_;
  mutable std::string error_;
  const MethodTable* string_mt_ = nullptr;
  const MethodTable* u8_array_mt_ = nullptr;
  const MethodTable* u8_immutable_array_mt_ = nullptr;
  const MethodTable* string_array_mt_ = nullptr;
};

}  // namespace kit
