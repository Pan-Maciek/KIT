#pragma once

// Object layout and MethodTables for one module (docs/memory.md §2, §4).

#include <cstdint>
#include <memory>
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
ClassLayout compute_class_layout(const ClassInfo& cls, const ClassLayout* parent_layout = nullptr);

// All MethodTables a module needs: one per class, `String`, and one per array
// type used anywhere in the module (registers, return types, fields). Built
// once at load time; MethodTable addresses are stable for the table's life.
class TypeTable {
 public:
  explicit TypeTable(const Module& m);

  const MethodTable* class_mt(uint32_t class_index) const { return classes_[class_index].mt; }
  uint32_t field_offset(uint32_t class_index, uint32_t field_index) const {
    return classes_[class_index].layout.field_offsets[field_index];
  }
  const ClassLayout& layout(uint32_t class_index) const { return classes_[class_index].layout; }
  const MethodTable* string_mt() const { return string_mt_; }
  const MethodTable* u8_array_mt() const { return u8_array_mt_; }
  const MethodTable* string_array_mt() const { return string_array_mt_; }
  // MethodTable of a typed ref type (class, String or array); nullptr for
  // untyped `ref`, non-ref types, or types the module never mentions.
  const MethodTable* mt_for(Type t) const;

 private:
  struct ClassEntry {
    ClassLayout layout;
    MethodTable* mt;
  };

  MethodTable* make(std::string name);
  const MethodTable* intern(Type t);  // creates array MTs on demand (load time only)

  std::vector<std::unique_ptr<MethodTable>> owned_;
  std::vector<ClassEntry> classes_;
  const MethodTable* string_mt_ = nullptr;
  const MethodTable* u8_array_mt_ = nullptr;
  const MethodTable* string_array_mt_ = nullptr;
  std::unordered_map<const RefType*, const MethodTable*> by_type_;
};

}  // namespace kit
