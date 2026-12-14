#pragma once

// Heap object layout and type metadata (docs/internals/memory.md §2, §4).
//
//   every object   +0  u32 mt_off (MethodTable = TypeTable::mt_base() + mt_off)
//                  +4  u32 flags
//                  (the two are one u64 `header_word`: forwarding address | 1 during GC)
//   class          +8  fields (ref fields first, then by alignment 8/4/1)
//   array          +8  u32 length, +12 u32 padding, +16 elements
//   String         regular class: +8 ArrayObject* bytes (immutable u8[len+1], trailing NUL), +16 u32 length
//
// Objects are 8-byte aligned and sized in multiples of 8.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string_view>
#include <type_traits>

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

// A fixed-size array in the MethodTable arena (runtime/layout.h): plain data, so
// that a MethodTable needs no destructor. Constness is shallow, as of a pointer.
template <typename T>
struct MetaSpan {
  T* data = nullptr;
  uint32_t count = 0;

  T* begin() const { return data; }
  T* end() const { return data + count; }
  std::size_t size() const { return count; }
  bool empty() const { return count == 0; }
  T& operator[](std::size_t i) const { return data[i]; }
  // Compares the elements.
  bool operator==(const MetaSpan& o) const { return std::ranges::equal(*this, o); }
  bool operator==(std::span<const T> o) const { return std::ranges::equal(*this, o); }
};

// One implemented interface entry on a class's MethodTable.
struct InterfaceEntry {
  const MethodTable* iface = nullptr;
  MetaSpan<uint32_t> methods;  // Module::functions index per interface slot
  // Execution-tier cache, one entry per slot (null until first dispatch): the
  // VM stores the resolved per-instantiation body here.
  MetaSpan<const void*> bodies;
  MetaSpan<uint32_t> body_ids;  // cached FnBody::id for inline JIT dispatch
};

// Flat dispatch entry read directly by JIT-compiled CallIface / IsType / Cast.
struct InterfaceDispatch {
  const MethodTable* iface = nullptr;
  uint32_t* body_ids = nullptr;  // points to InterfaceEntry::body_ids.data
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
// into the module image). Lives, with the arrays and the name it points at, in
// its TypeTable's arena; objects name it by its byte offset there (`mt_off`).
// Plain data: nothing to destroy. Must be 8-byte aligned, so that `mt_off` is
// too: bit 0 of the header word marks a forwarded object during GC.
struct alignas(8) MethodTable {
  MethodTableHeader fast;                  // must be first (offset 0)
  uint32_t mt_off = 0;                     // from TypeTable::mt_base()
  ObjectKind kind = ObjectKind::Class;
  TypeKind element_kind = TypeKind::Void;  // arrays: element storage kind
  bool is_interface = false;
  bool is_abstract = false;
  bool is_any = false;  // `Any`: the supertype of every object; it has no instances
  uint32_t base_size = 0;       // class: instance size incl. header; array: kArrayDataOffset
  uint32_t component_size = 0;  // array: element size; class: 0
  uint32_t num_vslots = 0;      // number of virtual method slots
  const MethodTable* parent = nullptr;   // superclass MT, or nullptr
  const MethodTable* element = nullptr;  // arrays: element MT; String: its bytes' MT
  MetaSpan<GcRun> ref_runs;  // class: ref slots of an instance; array of structs: ref slots of an element
  MetaSpan<uint32_t> vtable; // class: Module::functions index per vtable slot
  MetaSpan<InterfaceEntry> itables;   // class: all implemented interfaces (transitively)
  std::string_view name;             // "Node", "Array<i32>", "String", "Box<i32>", ...
  // Classes and interfaces: the ClassInfo and, for an instantiation of a
  // generic class, its exact closed type arguments (nullability included).
  // The outer nullable bit of a reference is not part of the table
  // (`Box<String>?` shares `Box<String>`; `Box<String?>` does not). One
  // MethodTable per instantiation, created on first use.
  uint32_t class_index = kNoClass;
  MetaSpan<Type> type_args;
  MetaSpan<uint32_t> field_offsets;  // class: byte offset per ClassInfo::fields entry (own fields)
  // Execution-tier cache, one entry per vtable slot (null until first
  // dispatch): the VM stores the resolved per-instantiation body.
  MetaSpan<const void*> vtable_bodies;
  MetaSpan<uint32_t> vtable_ids;
  // Generic virtual methods have no member here: `fast.gvm_ids` / `fast.gvm_count` (TypeTable::set_gvm).
  MetaSpan<InterfaceDispatch> itables_fast;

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

static_assert(std::is_trivially_destructible_v<MethodTable> && std::is_trivially_destructible_v<InterfaceEntry>);

inline constexpr uint32_t kObjectHeaderSize = 8;
inline constexpr uint32_t kArrayDataOffset = 16;
inline constexpr uint32_t kClosureDataOffset = 16;
inline constexpr uint64_t kForwardedBit = 1;

// `mt_off` values that name no MethodTable: 0 is never a header; the two fillers
// cover gaps in GC spaces (runtime/gc.h). Tables start after them.
inline constexpr uint32_t kFillerWordOff = 8;  // an 8-byte filler
inline constexpr uint32_t kFillerOff = 16;     // a longer one
inline constexpr uint32_t kFirstMethodTableOff = 24;

// Object::flags bits.
// Young collections an object has survived (young generation only).
inline constexpr uint32_t kObjectAgeShift = 8;
inline constexpr uint32_t kObjectAgeMask = 0xFu << kObjectAgeShift;

constexpr std::size_t align8(std::size_t n) { return (n + 7) & ~std::size_t{7}; }

struct Object {
  // u32 mt_off (low half), u32 flags (high half); or (new address | kForwardedBit) while collecting.
  uint64_t header_word;

  static constexpr uint64_t make_header(uint32_t mt_off, uint32_t flags = 0) {
    return uint64_t{mt_off} | uint64_t{flags} << 32;
  }
  uint32_t mt_off() const { return static_cast<uint32_t>(header_word); }
  uint32_t flags() const { return static_cast<uint32_t>(header_word >> 32); }
  // `mt_base`: TypeTable::mt_base() of the table that made the object's type.
  const MethodTable* mt(const std::byte* mt_base) const {
    return reinterpret_cast<const MethodTable*>(mt_base + mt_off());
  }
  bool is_forwarded() const { return (header_word & kForwardedBit) != 0; }
  Object* forwardee() const { return reinterpret_cast<Object*>(header_word & ~kForwardedBit); }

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
static_assert(sizeof(Object) == 8);

struct ArrayObject : Object {
  uint32_t length;
  uint32_t padding;
  std::byte* data() { return bytes() + kArrayDataOffset; }
  const std::byte* data() const { return bytes() + kArrayDataOffset; }
};
static_assert(sizeof(ArrayObject) == kArrayDataOffset);

// Closure object layout:
//   +0   header (per-closure-site MT with kind = Closure, parent = fn<...> MT)
//   +8   u32 body_id (resolved target FnBody::id)
//   +12  u32 num_captures
//   +16  captures[] (8 bytes each: raw bits or Object* tracked via ref_runs)
struct ClosureObject : Object {
  uint32_t body_id;
  uint32_t num_captures;
  uint64_t* captures() { return reinterpret_cast<uint64_t*>(bytes() + kClosureDataOffset); }
  const uint64_t* captures() const { return reinterpret_cast<const uint64_t*>(bytes() + kClosureDataOffset); }
};
static_assert(sizeof(ClosureObject) == kClosureDataOffset);

// String is a regular class with two fields:
//   +8   bytes: ref<ImmutableArray<u8>>   (length = byte_length + 1, trailing NUL at [byte_length])
//   +16  length: i32
struct StringObject : Object {
  ArrayObject* data_array;
  uint32_t byte_length;
  uint32_t reserved;
  const char* c_str() const {
    return data_array ? reinterpret_cast<const char*>(data_array->data()) : "";
  }
  std::string_view view() const { return {c_str(), byte_length}; }
};
static_assert(sizeof(StringObject) == 24);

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
inline std::size_t object_size(const Object* o, const std::byte* mt_base) {
  const MethodTable* mt = o->mt(mt_base);
  switch (mt->kind) {
    case ObjectKind::Class:
    case ObjectKind::Closure: return mt->base_size;
    case ObjectKind::Array:
      return array_size(mt->component_size, static_cast<const ArrayObject*>(o)->length);
  }
  return 0;
}

}  // namespace kit
