#pragma once

// Precompiled code: the compiled bodies of a module in a form another process
// can load (docs/internals/jit.md, "Precompiled code"). Written by `kit build` into the
// image's code section and read by kitrt, so writer and reader are always the
// same build of kit.

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <vector>

namespace kit {

// A value only the running process knows and compiled code reads, by what it is of one body
// (JitImpl::runtime_value). `a` and `b` index into that body. The `..MtOff` kinds are not
// addresses but MethodTable::mt_off, what object headers hold.
enum class ValueKind : uint8_t {
  Body,              // the FnBody
  MemberMt,          // member_mt[a]
  MemberMtOff,       // its mt_off
  CallIfaceMtOff,    // mt_off of call_iface_mt[a]
  GvmId,             // call_gvm[a]
  TypeOpMtOff,       // mt_off of type_op_mt[a]
  RegMt,             // reg_mt[a]
  RegMtOff,          // its mt_off
  ClosureMt,         // closure_sites[a].mt
  ClosureMtOff,      // its mt_off
  ClosureSingleton,  // closure_sites[a].singleton
  String,            // string literal a
  Branch,            // the Profile's branch counts of block a
  Receiver,          // the Profile's receiver counts of call a
  SpecMtOff,         // mt_off of the MethodTable tier 3 code bets on at deopt point a
  CalleeId,          // the body id `call` a resolves to (shared code only)
  ClosureBodyId,     // the body id `closure.new` a allocates for (shared code only)
  SpecCalleeId,      // the body id tier 3 code calls after bet a (shared code only)
  ImmortalInstance,  // instance b of the immortal class a (Module::classes index)
  ImmortalEntries,   // the `entries` array of the immortal class a
  ExactCalleeId,     // the body id `call` a runs on the immortal class b (shared code only)
};

// A place in code that has the distance to a table word holding such a value. Whoever puts the code
// next to a table fills it in (jit_backend::link); the code is not touched again.
struct TableRef {
  uint32_t offset;  // of the 4 bytes in the code
  ValueKind kind;
  uint32_t a, b;
};

// 'KCOD'. A section that does not start with this is an older code section
// (no identity) and is rejected before anything else is read.
inline constexpr uint32_t kCodeMagic = 0x4B434F44;
inline constexpr uint32_t kCodeVersion = 14;

// One thing code shared between instantiations reads from the running body's
// pool: `runtime_value(body, kind, a, b)`.
struct PoolSlot {
  ValueKind kind;
  uint32_t a, b;
};

// The code of one compilation, before it is linked.
struct CodeBlock {
  std::vector<uint8_t> code;
  std::vector<TableRef> refs;  // none in code shared between instantiations
  std::vector<uint32_t> handlers = {};  // the offset of each exception handler's block
};

// The code a JIT written outside gives one body in place of this one's (read_replacements in
// jit/share/host.cpp). `slots` is its pool, when the body shares code.
struct Replacement {
  CodeBlock block;
  std::vector<PoolSlot> slots;
};

inline constexpr uint32_t kNoCode = 0xFFFFFFFF;  // not precompiled (extern, or compiled on first call)

struct CompiledBody {
  uint32_t fn_index;
  // Closed type arguments, as element_spelling. Empty for a non-generic body.
  // Process pointers are not stored: another process compares these spellings
  // with its own FnBody::inst before patching.
  std::vector<std::string> args;
  uint32_t block = kNoCode;     // in CodeSection::blocks; generic bodies may share one
  std::vector<PoolSlot> slots;  // what the block reads from this body
};

// A word of the section's table: `runtime_value(body, kind, a, b)`.
struct TableWord {
  uint32_t body;
  ValueKind kind;
  uint32_t a, b;
};

struct PlacedBlock {
  uint32_t start, size;  // in CodeSection::code
  std::vector<uint32_t> handlers = {};
};

// Linked code: it runs unchanged at any address, right after its table (`table_bytes`).
struct CodeSection {
  std::vector<TableWord> table;
  std::vector<uint8_t> code;
  std::vector<PlacedBlock> blocks;
  std::vector<CompiledBody> bodies;  // indexed by body id
};

// The room for a table of `words`: whole pages, so that it and the code can be mapped apart.
constexpr std::size_t table_bytes(std::size_t words) { return (words * sizeof(uint64_t) + 4095) / 4096 * 4096; }

std::vector<uint8_t> write_code(const CodeSection& section);
std::expected<CodeSection, std::string> read_code(std::span<const uint8_t> bytes);

}  // namespace kit
