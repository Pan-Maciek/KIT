#pragma once

// Heap object layout and type metadata (docs/memory.md §2, §4).
//
//   every object   +0  MethodTable* (forwarding address | 1 during GC)
//                  +8  u32 flags
//                  +12 u32 hash (identity hash, reserved; always 0 today)
//   class          +16 fields (ref fields first, then by alignment 8/4/1)
//   array          +16 u32 length, +20 u32 padding, +24 elements
//   String         +16 u32 byteLength, +20 u32 reserved, +24 UTF-8 bytes, NUL
//
// Objects are 8-byte aligned and sized in multiples of 8.

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "ir/type.h"

namespace kit {

// A run of `count` consecutive ref slots starting at byte `offset` from the
// object start.
struct GcRun {
  uint32_t offset;
  uint32_t count;
  bool operator==(const GcRun&) const = default;
};

enum class ObjectKind : uint8_t { Class, Array, String };

// Per-type runtime metadata, built from the Module at load time (later: baked
// into the module image). Must be 8-byte aligned: bit 0 of the header word
// marks a forwarded object during GC.
struct alignas(8) MethodTable {
  ObjectKind kind = ObjectKind::Class;
  TypeKind element_kind = TypeKind::Void;  // arrays: element storage kind
  uint32_t base_size = 0;       // class: instance size incl. header; array/String: 24
  uint32_t component_size = 0;  // array: element size; String: 1; class: 0
  uint32_t num_vslots = 0;      // reserved for virtual methods
  const MethodTable* parent = nullptr;   // reserved for inheritance
  const MethodTable* element = nullptr;  // arrays of typed refs: element type (else null)
  std::vector<GcRun> ref_runs;  // class: ref slots of an instance (usually one run)
  std::string name;             // "Node", "i32[]", "String", ...
  // Future: interface map, vtable (CodeEntry* vtable[]).

  bool has_refs() const {
    return kind == ObjectKind::Class ? !ref_runs.empty()
                                     : kind == ObjectKind::Array && element_kind == TypeKind::Ref;
  }
};

inline constexpr uint32_t kObjectHeaderSize = 16;
inline constexpr uint32_t kArrayDataOffset = 24;
inline constexpr uint32_t kStringDataOffset = 24;
inline constexpr uintptr_t kForwardedBit = 1;

// Object::flags bits.
inline constexpr uint32_t kObjectInImage = 1u << 0;  // lives in the non-moving image area

constexpr std::size_t align8(std::size_t n) { return (n + 7) & ~std::size_t{7}; }

struct Object {
  uintptr_t mt_word;  // const MethodTable*, or (new address | kForwardedBit) while collecting
  uint32_t flags;
  uint32_t hash;

  const MethodTable* mt() const { return reinterpret_cast<const MethodTable*>(mt_word); }
  bool is_forwarded() const { return (mt_word & kForwardedBit) != 0; }
  Object* forwardee() const { return reinterpret_cast<Object*>(mt_word & ~kForwardedBit); }

  std::byte* bytes() { return reinterpret_cast<std::byte*>(this); }
  const std::byte* bytes() const { return reinterpret_cast<const std::byte*>(this); }

  // Unaligned-safe typed access at a byte offset from the object start.
  template <typename T>
  T load(std::size_t offset) const {
    T v;
    std::memcpy(&v, bytes() + offset, sizeof(T));
    return v;
  }
  template <typename T>
  void store(std::size_t offset, T v) {
    std::memcpy(bytes() + offset, &v, sizeof(T));
  }
};
static_assert(sizeof(Object) == 16);

struct ArrayObject : Object {
  uint32_t length;
  uint32_t padding;
  std::byte* data() { return bytes() + kArrayDataOffset; }
  const std::byte* data() const { return bytes() + kArrayDataOffset; }
};
static_assert(sizeof(ArrayObject) == kArrayDataOffset);

struct StringObject : Object {
  uint32_t byte_length;
  uint32_t reserved;
  const char* c_str() const { return reinterpret_cast<const char*>(bytes() + kStringDataOffset); }
  std::string_view view() const { return {c_str(), byte_length}; }
};
static_assert(sizeof(StringObject) == kStringDataOffset);

// Size in bytes of an element / field of storage type `t`.
inline uint32_t storage_size(Type t) {
  switch (t.kind) {
    case TypeKind::I64:
    case TypeKind::F64:
    case TypeKind::Ref: return 8;
    case TypeKind::I32: return 4;
    case TypeKind::Bool:
    case TypeKind::U8: return 1;
    case TypeKind::Void: break;
  }
  return 0;
}

inline std::size_t array_size(uint32_t component_size, uint64_t length) {
  return align8(kArrayDataOffset + component_size * length);
}
inline std::size_t string_size(uint64_t byte_length) { return align8(kStringDataOffset + byte_length + 1); }

// Total size of a (non-forwarded) object.
inline std::size_t object_size(const Object* o) {
  const MethodTable* mt = o->mt();
  switch (mt->kind) {
    case ObjectKind::Class: return mt->base_size;
    case ObjectKind::Array:
      return array_size(mt->component_size, static_cast<const ArrayObject*>(o)->length);
    case ObjectKind::String: return string_size(static_cast<const StringObject*>(o)->byte_length);
  }
  return 0;
}

}  // namespace kit
