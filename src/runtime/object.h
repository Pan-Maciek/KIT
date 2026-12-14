#pragma once

// Heap object layout and type metadata (docs/internals/memory.md §2, §4).
//
//   every object   +0  MethodTable* (forwarding address | 1 during GC)
//                  +8  u32 flags
//                  +12 u32 hash (identity hash, 0 until first asked for)
//   class          +16 fields (ref fields first, then by alignment 8/4/1)
//   array          +16 u32 length, +20 u32 padding, +24 elements
//   String         regular class: +16 ArrayObject* bytes (immutable u8[len+1], trailing NUL), +24 u32 length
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

enum class ObjectKind : uint8_t { Class, Array, Closure };

struct MethodTable;

inline constexpr uint32_t kNoBodyId = 0xFFFFFFFF;

// One implemented interface entry on a class's MethodTable.
struct InterfaceEntry {
  const MethodTable* iface = nullptr;
  std::vector<uint32_t> methods;  // Module::functions index per interface slot
  // Execution-tier cache, one entry per slot (null until first dispatch): the
  // VM stores the resolved per-instantiation body here.
  mutable std::vector<const void*> bodies = {};
  mutable std::vector<uint32_t> body_ids = {};  // cached FnBody::id for inline JIT dispatch
};

// Flat dispatch entry read directly by JIT-compiled CallIface / IsType / Cast.
struct InterfaceDispatch {
  const MethodTable* iface = nullptr;
  uint32_t* body_ids = nullptr;  // points to InterfaceEntry::body_ids.data()
};
static_assert(sizeof(InterfaceDispatch) == 16);

// Standard-layout prefix at offset 0 of MethodTable so JIT code reads parent /
// vtable / itables with fixed offsets and no -Winvalid-offsetof issues.
struct MethodTableHeader {
  const MethodTable* parent = nullptr;             // +0
  uint32_t* vtable_ids = nullptr;                  // +8
  const InterfaceDispatch* itables_fast = nullptr; // +16
  uint32_t itables_count = 0;                      // +24
  uint32_t gvm_count = 0;                          // +28
  const uint32_t* gvm_ids = nullptr;               // +32: generic method bodies, by the Vm's generic method id
};
static_assert(sizeof(MethodTableHeader) == 40);

inline constexpr uint32_t kNoClass = 0xFFFFFFFF;

// Per-type runtime metadata, built from the Module at load time (later: baked
// into the module image). Must be 8-byte aligned: bit 0 of the header word
// marks a forwarded object during GC.
struct alignas(8) MethodTable {
  MethodTableHeader fast;                  // must be first (offset 0)
  ObjectKind kind = ObjectKind::Class;
  TypeKind element_kind = TypeKind::Void;  // arrays: element storage kind
  bool is_interface = false;
  bool is_abstract = false;
  bool is_any = false;  // `Any`: the supertype of every object; it has no instances
  uint32_t base_size = 0;       // class: instance size incl. header; array: 24
  uint32_t component_size = 0;  // array: element size; class: 0
  uint32_t num_vslots = 0;      // number of virtual method slots
  const MethodTable* parent = nullptr;   // superclass MT, or nullptr
  const MethodTable* element = nullptr;  // arrays: element MT; String: its bytes' MT
  std::vector<GcRun> ref_runs;  // class: ref slots of an instance; array of structs: ref slots of an element
  std::vector<uint32_t> vtable; // class: Module::functions index per vtable slot
  std::vector<InterfaceEntry> itables;   // class: all implemented interfaces (transitively)
  std::string name;             // "Node", "Array<i32>", "String", "Box<i32>", ...
  // Classes and interfaces: the ClassInfo and, for an instantiation of a
  // generic class, its exact closed type arguments (nullability included).
  // The outer nullable bit of a reference is not part of the table
  // (`Box<String>?` shares `Box<String>`; `Box<String?>` does not). One
  // MethodTable per instantiation, created on first use.
  uint32_t class_index = kNoClass;
  std::vector<Type> type_args;
  std::vector<uint32_t> field_offsets;  // class: byte offset per ClassInfo::fields entry (own fields)
  // Execution-tier cache, one entry per vtable slot (null until first
  // dispatch): the VM stores the resolved per-instantiation body.
  mutable std::vector<const void*> vtable_bodies;
  mutable std::vector<uint32_t> vtable_ids;
  // Generic virtual methods: the body for each (method, type arguments) pair the Vm has numbered, filled on first
  // dispatch (kNoBodyId until then). `fast.gvm_ids` / `fast.gvm_count` mirror it.
  mutable std::vector<uint32_t> gvm_ids;
  void set_gvm(uint32_t id, uint32_t body_id) const {
    if (id >= gvm_ids.size()) gvm_ids.resize(id + 1, kNoBodyId);
    gvm_ids[id] = body_id;
    auto& header = const_cast<MethodTableHeader&>(fast);
    header.gvm_ids = gvm_ids.data();
    header.gvm_count = static_cast<uint32_t>(gvm_ids.size());
  }
  std::vector<InterfaceDispatch> itables_fast;

  bool has_refs() const {
    if (kind == ObjectKind::Array) return element_kind == TypeKind::Ref || !ref_runs.empty();
    return !ref_runs.empty();
  }

  // Runtime subtype test for a concrete object's MethodTable against `target`.
  bool is_subtype_of(const MethodTable* target) const {
    if (this == target) return true;
    if (!target) return false;
    if (target->is_any) return true;
    if (kind == ObjectKind::Closure && target->kind == ObjectKind::Closure) {
      return parent == target;  // instance uses per-closure MT whose parent is the fn<...> MT
    }
    if (kind == ObjectKind::Array && target->kind == ObjectKind::Array) {
      return parent == target;  // the read-only view of this array type
    }
    if (kind != ObjectKind::Class || target->kind != ObjectKind::Class) return false;
    if (target->is_interface) {
      for (const InterfaceEntry& ie : itables)
        if (ie.iface == target) return true;
      return false;
    }
    for (const MethodTable* p = parent; p; p = p->parent)
      if (p == target) return true;
    return false;
  }
};

inline constexpr uint32_t kObjectHeaderSize = 16;
inline constexpr uint32_t kArrayDataOffset = 24;
inline constexpr uint32_t kClosureDataOffset = 24;
inline constexpr uintptr_t kForwardedBit = 1;

// Object::flags bits.
inline constexpr uint32_t kObjectInImage = 1u << 0;  // lives in the non-moving image area
// Young collections an object has survived (young generation only).
inline constexpr uint32_t kObjectAgeShift = 8;
inline constexpr uint32_t kObjectAgeMask = 0xFu << kObjectAgeShift;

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

// Closure object layout:
//   +0   MethodTable* (per-closure-site MT with kind = Closure, parent = fn<...> MT)
//   +8   flags / hash (Object header)
//   +16  u32 body_id (resolved target FnBody::id)
//   +20  u32 num_captures
//   +24  captures[] (8 bytes each: raw bits or Object* tracked via ref_runs)
struct ClosureObject : Object {
  uint32_t body_id;
  uint32_t num_captures;
  uint64_t* captures() { return reinterpret_cast<uint64_t*>(bytes() + kClosureDataOffset); }
  const uint64_t* captures() const { return reinterpret_cast<const uint64_t*>(bytes() + kClosureDataOffset); }
};
static_assert(sizeof(ClosureObject) == kClosureDataOffset);

// String is a regular class with two fields:
//   +16  bytes: ref<ImmutableArray<u8>>   (length = byte_length + 1, trailing NUL at [byte_length])
//   +24  length: i32
struct StringObject : Object {
  ArrayObject* data_array;
  uint32_t byte_length;
  uint32_t reserved;
  const char* c_str() const {
    return data_array ? reinterpret_cast<const char*>(data_array->data()) : "";
  }
  std::string_view view() const { return {c_str(), byte_length}; }
};
static_assert(sizeof(StringObject) == 32);

// Size in bytes of an element / field of storage type `t`. An optional value is
// a presence byte and the payload, which starts at half the size.
inline uint32_t storage_size(Type t) {
  if (t.is_opt_value()) return 2 * storage_size(t.non_null());
  switch (t.kind) {
    case TypeKind::I64:
    case TypeKind::U64:
    case TypeKind::F64:
    case TypeKind::Ref: return 8;
    case TypeKind::I32:
    case TypeKind::U32:
    case TypeKind::Char: return 4;
    case TypeKind::I16:
    case TypeKind::U16: return 2;
    case TypeKind::Bool:
    case TypeKind::I8:
    case TypeKind::U8: return 1;
    case TypeKind::Void:
    case TypeKind::Param: break;  // open types have no size (instantiate first)
    case TypeKind::Struct:        // sized by the module's StructInfo (TypeTable)
    case TypeKind::Byref: break;  // never stored in objects
  }
  return 0;
}

inline std::size_t array_size(uint32_t component_size, uint64_t length) {
  return align8(kArrayDataOffset + component_size * length);
}

inline std::size_t closure_size(uint32_t num_captures) {
  return kClosureDataOffset + 8 * std::size_t{num_captures};
}

// Total size of a (non-forwarded) object.
inline std::size_t object_size(const Object* o) {
  const MethodTable* mt = o->mt();
  switch (mt->kind) {
    case ObjectKind::Class:
    case ObjectKind::Closure: return mt->base_size;
    case ObjectKind::Array:
      return array_size(mt->component_size, static_cast<const ArrayObject*>(o)->length);
  }
  return 0;
}

}  // namespace kit
