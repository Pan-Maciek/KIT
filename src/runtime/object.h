#pragma once

// Heap object layout and type metadata (docs/internals/memory.md §2, §4).
//
//   every object   +0  u32 mt_off (MethodTable = TypeTable::mt_base() + mt_off)
//                  +4  u32 flags
//                  (the two are one u64 `header_word`: forwarding address | 1 during GC)
//   class          +8  fields (ref fields first, then by alignment 8/4/1)
//   array          +8  u32 length, +12 u32 padding, +16 elements
//   String         +8 u32 length, +12 the bytes (a class with one `private inline val` u8 array)
//   inline array   class whose last "field" is a dynamic array: the fixed fields, then at `inline_len_off` a u32 count and
//                  from `base_size` the elements (MethodTable::inline_len_off)
//
// Objects are 8-byte aligned and sized in multiples of 8.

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

// Data in the MethodTable arena (runtime/layout.h) is named by its byte offset
// from TypeTable::mt_base(), never by address, so that a table reads the same
// wherever the arena is mapped. Offset 0 names nothing. Constness is shallow,
// as of a pointer.
template <typename T>
T* meta_at(const std::byte* mt_base, uint32_t off) {
  return off ? reinterpret_cast<T*>(const_cast<std::byte*>(mt_base) + off) : nullptr;
}

// A fixed-size array in the MethodTable arena: plain data, so that a
// MethodTable needs no destructor. An empty one has offset 0.
template <typename T>
struct MetaSpan {
  uint32_t off = 0;
  uint32_t count = 0;

  T* data(const std::byte* mt_base) const { return meta_at<T>(mt_base, off); }
  std::span<T> span(const std::byte* mt_base) const { return {data(mt_base), count}; }
  std::size_t size() const { return count; }
  bool empty() const { return count == 0; }
};
static_assert(sizeof(MetaSpan<uint32_t>) == 8);

// One implemented interface entry on a class's MethodTable.
struct InterfaceEntry {
  uint32_t iface_off = 0;     // the interface's MethodTable
  MetaSpan<uint32_t> methods;  // Module::functions index per interface slot
  // Execution-tier cache, one entry per slot (null until first dispatch): the
  // VM stores the resolved per-instantiation body here.
  MetaSpan<const void*> bodies;
  MetaSpan<uint32_t> body_ids;  // cached FnBody::id for inline JIT dispatch

  const MethodTable* iface(const std::byte* mt_base) const { return meta_at<const MethodTable>(mt_base, iface_off); }
};

// Flat dispatch entry read directly by JIT-compiled CallIface / IsType / Cast.
struct InterfaceDispatch {
  uint32_t iface_off = 0;     // the interface's MethodTable
  uint32_t body_ids_off = 0;  // InterfaceEntry::body_ids
};
static_assert(sizeof(InterfaceDispatch) == 8);

inline constexpr uint32_t kNoClass = 0xFFFFFFFF;

// Per-type runtime metadata, built from the Module at load time (later: baked
// into the module image). Lives, with the arrays and the name it names, in its
// TypeTable's arena; objects name it by its byte offset there (`mt_off`), and
// it names other arena data the same way (meta_at). Plain data: nothing to
// destroy. Must be 8-byte aligned, so that `mt_off` is too: bit 0 of the header
// word marks a forwarded object during GC.
struct alignas(8) MethodTable {
  // What JIT code reads, at fixed offsets within the first 64 bytes.
  uint32_t parent_off = 0;                   // closures: the fn<...> MT; arrays: the ReadOnlyArray MT; else 0 (classes have no superclass)
  MetaSpan<InterfaceDispatch> itables_fast;  // one entry per `itables` entry, in the same order
  uint32_t gvm_count = 0;                    // generic virtual methods (TypeTable::set_gvm)
  uint32_t mt_off = 0;                       // this table, from TypeTable::mt_base()
  // Generic method bodies, by the Vm's generic method id. The one raw pointer:
  // the array grows, so it is a side vector of the TypeTable, not arena data.
  const uint32_t* gvm_ids = nullptr;
  // Interface dispatch (Module::num_dispatch_colors entries, JIT-read): the cached FnBody::id of the interface slot
  // whose selector has this color (CallInfo::color), kNoBodyId until its first call. A concrete class implements no
  // two interface slots of one color. 0: none (an interface, or no interface is called on this type).
  uint32_t dispatch_ids_off = 0;

  ObjectKind kind = ObjectKind::Class;
  TypeKind element_kind = TypeKind::Void;  // arrays: element storage kind
  bool is_interface = false;
  bool is_abstract = false;
  bool is_native_buffer = false;  // hidden slot, never a Kit field
  bool is_any = false;  // `Any`: the supertype of every object; it has no instances
  uint32_t base_size = 0;       // class: instance size incl. header; array: kArrayDataOffset
  uint32_t component_size = 0;  // array: element size; class: 0
  uint32_t dispatch_count = 0;  // entries of the table at dispatch_ids_off
  uint32_t element_off = 0;     // arrays: element MT; 0: none
  // Dynamic tail (arrays, and classes with a `private inline val` array): where the u32 element count is. The elements
  // start at base_size, `component_size` bytes each. Unused (0) while component_size == 0.
  uint32_t inline_len_off = 0;
  MetaSpan<GcRun> ref_runs;  // class: ref slots of an instance; array of structs: ref slots of an element
  MetaSpan<InterfaceEntry> itables;   // class: all implemented interfaces (transitively)
  MetaSpan<const char> name;          // "Node", "Array<i32>", "String", "Box<i32>", ...
  // Classes and interfaces: the ClassInfo and, for an instantiation of a
  // generic class, its exact closed type arguments (nullability included).
  // The outer nullable bit of a reference is not part of the table
  // (`Box<String>?` shares `Box<String>`; `Box<String?>` does not). One
  // MethodTable per instantiation, created on first use.
  uint32_t class_index = kNoClass;
  MetaSpan<Type> type_args;
  MetaSpan<uint32_t> field_offsets;  // class: byte offset per ClassInfo::fields entry (own fields)

  const MethodTable* parent(const std::byte* mt_base) const { return meta_at<const MethodTable>(mt_base, parent_off); }
  const MethodTable* element(const std::byte* mt_base) const { return meta_at<const MethodTable>(mt_base, element_off); }
  std::string_view name_view(const std::byte* mt_base) const { return {name.data(mt_base), name.count}; }
  // `count` is the number of colors the table holds: Module::num_dispatch_colors, but for an array or closure only
  // those of `Any`.
  std::span<uint32_t> dispatch_ids_span(const std::byte* mt_base) const {
    uint32_t* ids = meta_at<uint32_t>(mt_base, dispatch_ids_off);
    return {ids, ids ? dispatch_count : 0};
  }

  // A dynamic tail: array elements, or the inline array of a class.
  bool has_tail() const { return component_size != 0; }

  bool has_refs() const {
    if (kind == ObjectKind::Array) return element_kind == TypeKind::Ref || !ref_runs.empty();
    return !ref_runs.empty();
  }

  // Runtime subtype test for a concrete object's MethodTable against `target`,
  // both of the TypeTable whose arena starts at `mt_base`.
  bool is_subtype_of(const MethodTable* target, const std::byte* mt_base) const {
    if (this == target) return true;
    if (!target) return false;
    if (target->is_any) return true;
    if (kind == ObjectKind::Closure && target->kind == ObjectKind::Closure) {
      return parent_off == target->mt_off;  // instance uses per-closure MT whose parent is the fn<...> MT
    }
    if (kind == ObjectKind::Array && target->kind == ObjectKind::Array) {
      return parent_off == target->mt_off;  // the read-only view of this array type
    }
    // A concrete class has no superclass: it is a subtype of itself (above), of `Any`, and of its interfaces.
    if (kind != ObjectKind::Class || target->kind != ObjectKind::Class || !target->is_interface) return false;
    for (const InterfaceDispatch& d : itables_fast.span(mt_base))
      if (d.iface_off == target->mt_off) return true;
    return false;
  }
};

static_assert(std::is_standard_layout_v<MethodTable>);
static_assert(std::is_trivially_destructible_v<MethodTable> && std::is_trivially_destructible_v<InterfaceEntry>);
// The JIT-read prefix (parent_off .. dispatch_ids_off) stays in the first cache line's worth of the table.
static_assert(offsetof(MethodTable, gvm_ids) + sizeof(MethodTable::gvm_ids) <= 64);
static_assert(offsetof(MethodTable, dispatch_ids_off) + sizeof(MethodTable::dispatch_ids_off) <= 64);

inline constexpr uint32_t kObjectHeaderSize = 8;
inline constexpr uint32_t kArrayDataOffset = 16;
inline constexpr uint32_t kOffArrayLengthField = 8;  // ArrayObject::length: an array's `inline_len_off`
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

// The address is opaque data, never a GC edge or a resource owned by the heap.
inline constexpr std::string_view kNativePtrName = "[std]NativePtr";
struct NativePtrObject : Object {
  void* address;
};

inline constexpr std::string_view kNativeBufferName = "[std]NativeBuffer";

// One-based index into the owning heap's weak allocation table. Zero means
// closed (also the safe default for a zero-initialized, unregistered object).
struct NativeBufferObject : Object {
  std::size_t slot;
};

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

// String is a class with a cached 64-bit hash and a single `private inline val` u8 array
// (docs/design/inline-fields.md): one object, no references, no trailing NUL.
//   +0   header
//   +8   u64 cached_hash
//   +16  u32 byte_length
//   +20  u8 bytes[byte_length]   (padded to 8)
inline constexpr uint32_t kStringLengthOffset = 16;  // a String's `inline_len_off`
inline constexpr uint32_t kStringDataOffset = 20;    // a String's `base_size`
struct StringObject : Object {
  uint64_t cached_hash;
  uint32_t byte_length;
  const std::byte* data() const { return bytes() + kStringDataOffset; }
  std::string_view view() const { return {reinterpret_cast<const char*>(data()), byte_length}; }
};
static_assert(sizeof(Object) == 8 && kStringLengthOffset == sizeof(Object) + sizeof(uint64_t) &&
              kStringDataOffset == kStringLengthOffset + sizeof(uint32_t) &&
              sizeof(StringObject) == align8(kStringDataOffset));

// Size in bytes of an element / field of storage type `t`. An optional value is
// a presence byte and the payload, which starts at half the size.
inline uint32_t storage_size(Type t) {
  if (t.is_opt_value()) return 2 * storage_size(t.non_null());
  switch (t.kind) {
    case TypeKind::I64:
    case TypeKind::U64:
    case TypeKind::F64:
    case TypeKind::Ref:
    case TypeKind::Ptr: return 8;  // an arena or frame address, never traced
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

// Total size of a (non-forwarded) object. One rule for every kind: a fixed part of `base_size` bytes and, when the
// type has a dynamic tail (an array, or a class with an inline array), `component_size` bytes per element of the
// count stored at `inline_len_off`.
// (The overload with the table is for a collector that read the header word itself and must not read it again.)
inline std::size_t object_size(const Object* o, const MethodTable* mt) {
  if (mt->component_size == 0) return mt->base_size;
  return align8(mt->base_size + std::size_t{mt->component_size} * o->load<uint32_t>(mt->inline_len_off));
}
inline std::size_t object_size(const Object* o, const std::byte* mt_base) { return object_size(o, o->mt(mt_base)); }

}  // namespace kit
