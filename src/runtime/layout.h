#pragma once

// Object layout and MethodTables for one module (docs/internals/memory.md §2, §4).

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "ir/ir.h"
#include "runtime/object.h"
#include "runtime/reservation.h"
#include "runtime/saved.h"

namespace kit {

class TypeTable;
struct ValueLayout;

// The types of a precompiled program (runtime/saved.h).
struct SavedTypes {
  std::span<const Type> types;  // what the indices below name
  std::span<const std::byte> arena;
  std::span<const SavedTable> tables;
  std::span<const SavedTypeArg> type_args;
  std::span<const uint32_t> values;
  std::span<const SavedGvmBody> gvm_bodies;
};

struct ClassLayout {
  uint32_t instance_size = kObjectHeaderSize;  // incl. header, multiple of 8
  uint32_t end = kObjectHeaderSize;            // where the last field ends, before the padding to a multiple of 8
  std::vector<uint32_t> field_offsets;         // byte offset from object start, per ClassInfo::fields
  std::vector<GcRun> ref_runs;                 // ref fields: one run for the own ref fields, and the slots inside struct fields
  std::string error = {};                      // why there is no layout (a struct field of unknown size), else ""
};

// Field order: ref fields (one contiguous run, declaration order), then non-ref fields by decreasing alignment
// (8, 4, 1). `field_types` are the class's (closed) field types.
// `types` sizes struct fields; without it, or for a struct it does not know,
// the layout has an `error` instead of a guessed size.
// `leading` names the fields that go first, as a group of their own in the same order (refs, then by decreasing
// alignment, ties as `leading` lists them): the fields that implement a class's trait properties, which the
// implementors of the trait then keep at the same offsets (docs/design/traits-and-composition.md §5A). The refs of
// the two groups are then two runs.
ClassLayout compute_class_layout(std::span<const Type> field_types, const TypeTable* types = nullptr,
                                 std::span<const std::size_t> leading = {});
ClassLayout compute_class_layout(const ClassInfo& cls);

// A `struct<S>?`: the struct at offset 0 and a presence byte at `flag`, a byte no field covers (padding),
// else one past the struct, which then grows by its alignment.
struct OptStructLayout {
  uint32_t size = 0;
  uint32_t flag = 0;
};
OptStructLayout opt_struct_layout(const ValueLayout& v);  // from its size, alignment and fields

// Appends a reference slot at byte `offset` to `runs`, extending the last run if it ends there.
void add_ref_slot(std::vector<GcRun>& runs, uint32_t offset);
// Appends the reference slots of a value of `v`, stored at byte `base`, to `runs` (nested structs included;
// the slots of an optional struct are there whether it is present or not, and null while absent).
void add_value_refs(const ValueLayout& v, uint32_t base, std::vector<GcRun>& runs);

// The layout and value behaviour of a closed struct type (docs/internals/ir.md, Structs and byrefs): runtime metadata built once
// per struct and shared by frames, captures, fields, arrays, equality and boxing, not a heap object or a header on
// each value. There is one per non-generic struct and one per instantiation of a generic one (`Pair<i32, i64>`).
struct ValueLayout {
  const StructInfo* info = nullptr;
  uint32_t index = kUnresolved;  // into Module::structs
  uint32_t id = 0;               // TypeTable::value_layout(id) gives it back
  Type type;                     // the closed, non-null struct type
  std::vector<Type> field_types;       // per field of `info`, closed
  std::vector<uint32_t> field_offsets;  // per field: as declared, or sequential for a generic struct
  uint32_t size = 0;             // also the array stride: a multiple of `align`
  uint32_t align = 1;
  uint32_t frame_slots = 0;      // 8-byte frame or capture slots a value takes
  OptStructLayout opt;           // as `S?`
  uint32_t opt_frame_slots = 0;  // the same for `S?`
  // Per field of `info`: the layout of a struct field (optional or not), nullptr for a primitive.
  std::vector<const ValueLayout*> field_layouts;
  // Reference slots, as byte offsets in the value (8-aligned: a struct with references is 8-aligned). Empty for a
  // reference-free struct, whose copies can move raw bytes without barriers.
  std::vector<GcRun> ref_runs;
  // All-zero bytes are a valid value: no non-null reference field, here or in a nested (non-optional) struct.
  bool zero_valid = true;
  uint32_t box_class = kUnresolved;  // the class that boxes it (`box struct<S> FIELD`), index into Module::classes

  uint32_t size_of(bool optional) const { return optional ? opt.size : size; }
  bool has_refs() const { return !ref_runs.empty(); }
};
// All MethodTables a module needs: one per exact class instantiation, `String`,
// and one per array or function type (element, argument and signature
// nullability included). Non-generic classes, `String` and the array types the
// module mentions are created at load time; instantiations of generic classes
// (`Box<i32>`, `Box<String>`, `Box<String?>`, each with its own layout) and the
// array types they need are created on first use (mt_for) and cached.
// The outer nullable bit of a reference does not get a table of its own.
//
// The tables, and what they name, are bump-allocated in one reserved arena:
// their addresses are stable for the TypeTable's life, and objects and tables
// name them by their offset from mt_base().
class TypeTable {
 public:
  // With `saved`, starts from the types of a precompiled program, at the offsets they had.
  explicit TypeTable(const Module& m, const SavedTypes* saved = nullptr);
  // What it takes to make this table again. Types are given to `types`, which the caller writes.
  void save(SavedWriter& out, TypeWriter& types) const;

  // Non-generic classes only.
  const MethodTable* class_mt(uint32_t class_index) const { return mt_for(Type::ref_class(module_.classes[class_index].name)); }
  uint32_t field_offset(uint32_t class_index, uint32_t field_index) const {
    return class_mt(class_index)->field_offsets.span(mt_base())[field_index];
  }
  const MethodTable* string_mt() const { return string_mt_; }
  // `String` is a class with a single `private inline val` u8 array (length at inline_len_off, bytes from base_size;
  // see StringObject). A module that declares no `String` gets the same layout. The bytes of a `String`; empty for
  // null.
  std::string_view string_view(const Object* s) const {
    if (!s) return {};
    return {reinterpret_cast<const char*>(s->bytes() + string_mt_->base_size), s->load<uint32_t>(string_mt_->inline_len_off)};
  }
  const MethodTable* u8_array_mt() const { return u8_array_mt_; }
  const MethodTable* u8_immutable_array_mt() const { return u8_immutable_array_mt_; }
  const MethodTable* string_array_mt() const { return string_array_mt_; }
  // MethodTable of a closed typed ref type (class or instantiation, String,
  // array or function), created on first use. The outer nullable bit is
  // ignored; nullability of type arguments, elements and signatures is not.
  // nullptr for untyped `ref`, non-ref and open types, unknown classes, and
  // invalid instantiations (then error() says why).
  const MethodTable* mt_for(Type t) const;
  // The one mt_for(t) has made, else nullptr; makes none.
  const MethodTable* find_mt(Type t) const {
    if (!t.is_ref() || !t.ref_type) return nullptr;
    auto it = by_type_.find(t.ref_type);
    return it == by_type_.end() ? nullptr : it->second;
  }
  // The layout of closed struct type `t` (its nullability ignored), made on first use; nullptr if the module
  // declares no such struct, or for an invalid instantiation (then error() says why).
  const ValueLayout* value_layout(Type t) const;
  const ValueLayout& value_layout(uint32_t id) const { return *values_[id]; }
  // Size in bytes of a struct or optional value (0 if the struct is unknown).
  uint32_t struct_size(Type t) const;
  // Where the presence byte of an optional value is: 0 for a primitive (see OptStructLayout for a struct).
  uint32_t flag_offset(Type t) const;
  // Where MethodTable arena offsets (object headers, MethodTable fields) count from.
  const std::byte* mt_base() const { return arena_.begin(); }
  // Records that generic method `id` of the Vm runs body `body_id` on `mt`
  // (`mt->gvm_ids`, kNoBodyId for those not recorded).
  void set_gvm(const MethodTable* mt, uint32_t id, uint32_t body_id) const;
  // Creates a per-closure-site MethodTable (kind Closure, parent = `fn_mt`,
  // base_size + ref_runs derived from the closed `cap_types`).
  const MethodTable* make_closure_mt(const MethodTable* fn_mt, std::span<const Type> cap_types,
                                     std::string_view name) const;
  const std::string& error() const { return error_; }
  // Every MethodTable made so far, in creation order.
  std::size_t size() const { return owned_.size(); }
  const MethodTable* at(std::size_t i) const { return owned_[i]; }

 private:
  void restore(const SavedTypes& saved);
  MethodTable* make(std::string_view name) const;
  // Zeroed, 8-byte aligned arena memory.
  std::byte* meta_alloc(std::size_t size) const;
  template <typename T>
  MetaSpan<T> meta_array(std::size_t n, const T& init) const;  // n copies of `init`
  template <typename T>
  MetaSpan<T> meta_copy(std::span<const T> from) const;
  const MethodTable* make_class(Type t) const;
  void adopt_any(MethodTable* mt) const;
  // The own fields of class `c` (index `class_index`) that implement the properties of its one trait, in slot order.
  std::vector<uint32_t> trait_fields(const ClassInfo& c, uint32_t class_index) const;
  const ValueLayout* make_value(Type t) const;

  const Module& module_;
  mutable std::vector<std::unique_ptr<ValueLayout>> values_;  // by ValueLayout::id
  mutable std::unordered_map<const RefType*, const ValueLayout*> values_by_type_;
  mutable std::unordered_set<const RefType*> in_progress_;  // being laid out: a struct that contains itself
  mutable Reservation arena_;  // MethodTables and their arrays and names
  mutable std::size_t arena_used_ = kFirstMethodTableOff;
  mutable std::vector<MethodTable*> owned_;
  // The growable arrays behind MethodTable::gvm_ids.
  mutable std::unordered_map<const MethodTable*, std::vector<uint32_t>> gvm_ids_;
  mutable std::unordered_map<const RefType*, const MethodTable*> by_type_;
  mutable std::string error_;
  const MethodTable* string_mt_ = nullptr;
  const MethodTable* u8_array_mt_ = nullptr;
  const MethodTable* u8_immutable_array_mt_ = nullptr;
  const MethodTable* string_array_mt_ = nullptr;
};

}  // namespace kit
