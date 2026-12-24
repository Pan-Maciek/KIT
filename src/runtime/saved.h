#pragma once

// Precompiled programs: what `kit build` saves of the Vm it compiled a module in, so that kitrt starts from
// it (docs/internals/jit.md, "Precompiled code"). It is the image's code section: the types the program needs, its
// literals, its bodies and their linked code. Everything is found by offset and used where it is mapped; nothing is
// decoded up front, and bodies are made when they first run.
//
// It is only good for the runtime that wrote it, as compiled code knows the layout of its data (runtime_abi).

#include <array>
#include <cstdint>
#include <cstring>
#include <expected>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <vector>

#include "ir/type.h"
#include "runtime/reservation.h"

namespace kit {

inline constexpr uint32_t kNoIndex = 0xFFFFFFFF;

// --- the saved form ----------------------------------------------------------

// A saved value: 8 bits saying what the other 56 count from. The loader turns it into the value, in place.
enum class SavedBase : uint8_t {
  Plain,     // the value itself: a body id, a MethodTable offset
  Type,      // the MethodTable at this offset
  Body,      // the FnBody with this id
  Literal,   // the object at this offset of the literals
  Immortal,  // class << 16 | instance
  Entries,   // the `entries` array of this class
};
constexpr uint64_t saved_word(SavedBase base, uint64_t value) { return value << 8 | static_cast<uint64_t>(base); }
constexpr SavedBase saved_base(uint64_t word) { return static_cast<SavedBase>(word & 0xFF); }
constexpr uint64_t saved_value(uint64_t word) { return word >> 8; }

struct SavedBody {
  uint32_t fn_index;
  uint32_t inst, inst_count;  // type arguments: in InstTypes, indices of Types
  uint32_t next;              // the next body of the same function, or kNoIndex
  uint32_t block;             // in Blocks, or kNoIndex: extern, or compiled on its first call
  uint32_t pool;              // what shared code reads of this body: in Pool
  uint32_t pool_count;
  uint32_t singleton;         // the closure object of a body without captures (offset in Literals), or kNoIndex
  uint32_t extra_slots;       // of the frame, past the body's own, which only this code uses
  uint32_t refs, ref_count;   // those of them that hold references: in RefSlots
};
// Code of one body, or of several instantiations of one function.
struct SavedBlock {
  uint32_t start, size;  // in Code
  uint32_t handlers, handler_count;  // the offset of each exception handler's block: in Handlers
};
// The type of a MethodTable in the arena. kNoIndex: a closure site's own, which no type names.
struct SavedTable {
  uint32_t mt_off, type;
};
// A `Type` in the arena whose address part is to be filled in.
struct SavedTypeArg {
  uint32_t offset, type;
};
// Generic method `method` runs `body` on objects of the MethodTable at `mt_off`.
struct SavedGvmBody {
  uint32_t mt_off, method, body;
};
struct SavedGvmKey {
  uint32_t iface_off, decl_class, slot;
  uint32_t args, arg_count;  // in InstTypes
};
struct SavedAccessor {
  uint32_t iface, slot, offset;
  uint8_t kind, trap, setter, unused;
};
// The string literals of a function: in LiteralAt, offsets in Literals.
struct SavedStrings {
  uint32_t first, count;
};

enum class SavedPart : uint32_t {
  Counts,            // u32 functions and classes of the module
  Names,             // bytes the types name classes with
  Types,             // u32 stream, see TypeWriter
  Arena,             // the MethodTable arena
  Tables,            // SavedTable, in creation order
  TypeArgs,          // SavedTypeArg
  Values,            // u32 type per struct layout, by its id
  GvmKeys,           // SavedGvmKey, by generic method id
  GvmBodies,         // SavedGvmBody
  InstTypes,         // u32
  Strings,           // SavedStrings, per function
  LiteralAt,         // u32
  Bodies,            // SavedBody, by id
  FirstBody,         // u32 per function, or kNoIndex
  Blocks,            // SavedBlock
  Handlers,          // u32
  RefSlots,          // u32
  Accessors,         // SavedAccessor
  SoleImplementors,  // u32 per class
  FunctionOffsets,   // u32, image::FunctionIndex; empty if the module was not read from an image
  FunctionNames,     // u64
  Literals,          // string and closure objects; from here on, parts that are written to
  Pool,              // saved words
  Table,             // saved words, up to `table_bytes`; on a page of its own, right before the code
  Code,
  kCount
};

inline constexpr std::size_t kSavedPage = 4096;

// 'KCOD'.
inline constexpr uint32_t kCodeMagic = 0x4B434F44;
inline constexpr uint32_t kCodeVersion = 16;

// Identifies the build of the runtime whose data layout and helpers compiled code relies on.
uint64_t runtime_abi();

// The room for a table of `words`: whole pages, so that it and the code can have their own protection.
constexpr std::size_t table_bytes(std::size_t words) {
  return (words * sizeof(uint64_t) + kSavedPage - 1) / kSavedPage * kSavedPage;
}

// Puts the parts together.
class SavedWriter {
 public:
  template <typename T>
  void put(SavedPart part, std::span<const T> items) {
    static_assert(std::is_trivially_copyable_v<T>);
    const auto* p = reinterpret_cast<const uint8_t*>(items.data());
    parts_[static_cast<std::size_t>(part)].assign(p, p + items.size_bytes());
  }
  template <typename T>
  void put(SavedPart part, const std::vector<T>& items) {
    put(part, std::span<const T>(items));
  }
  std::vector<uint8_t> finish() const;

 private:
  std::array<std::vector<uint8_t>, static_cast<std::size_t>(SavedPart::kCount)> parts_;
};

// A section in memory that can be written to.
class Saved {
 public:
  // `in_place`: `bytes` are a private, writable mapping that starts on a page and outlives this, so nothing is copied.
  // An error says why the section is no use to this runtime.
  static std::expected<std::unique_ptr<Saved>, std::string> open(std::span<const uint8_t> bytes, bool in_place);

  template <typename T>
  std::span<T> part(SavedPart part) const {
    const std::span<uint8_t> p = parts_[static_cast<std::size_t>(part)];
    return {reinterpret_cast<T*>(p.data()), p.size() / sizeof(T)};
  }

 private:
  Reservation copy_;
  std::array<std::span<uint8_t>, static_cast<std::size_t>(SavedPart::kCount)> parts_;
};

// Numbers types, and writes them so that each comes after those it is made of: a head (kind, nullable, width and what
// `ref_type` is) and what the head calls for.
class TypeWriter {
 public:
  uint32_t add(Type t);
  uint32_t add_list(std::span<const Type> ts);  // appended to `lists`; returns where
  std::vector<uint32_t> stream;
  std::vector<char> names;
  std::vector<uint32_t> lists;

 private:
  struct Hash {
    std::size_t operator()(const Type& t) const {
      return std::hash<const void*>()(t.ref_type) * 31 + static_cast<std::size_t>(t.kind) * 512 + t.width * 2u + t.nullable;
    }
  };
  void put_name(const std::string& name);
  std::unordered_map<Type, uint32_t, Hash> index_;
  std::unordered_map<std::string, uint32_t> name_at_;
};
std::vector<Type> read_types(std::span<const uint32_t> stream, std::span<const char> names);

}  // namespace kit
