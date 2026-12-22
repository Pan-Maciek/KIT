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

// What a 64-bit immediate in compiled code points at, relative to the body the
// code belongs to. `a` and `b` index into that body. The `..MtOff` kinds are not
// addresses but MethodTable::mt_off, what object headers hold.
enum class RelocKind : uint8_t {
  Body,              // the FnBody
  Pc,                // an instruction: block a, index b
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
  Counters,          // the FnBody's tier-up counters of tier a
  Branch,            // the Profile's branch counts of block a
  Receiver,          // the Profile's receiver counts of call a
  SpecMtOff,         // mt_off of the MethodTable tier 3 code bets on at deopt point a
  CalleeId,          // the body id `call` a resolves to (shared code only)
  ClosureBodyId,     // the body id `closure.new` a allocates for (shared code only)
  SpecCalleeId,      // the body id tier 3 code calls after bet a (shared code only)
  ImmortalInstance,  // instance b of the immortal class a (Module::classes index)
  ImmortalEntries,   // the `entries` array of the immortal class a
  ExactCalleeId,     // the body id `call` a runs on the immortal class b (shared code only)
  Helper,            // runtime helper a (jit/share/runtime_helpers.cpp)
};

struct Reloc {
  uint32_t offset;  // of the 8 bytes in the code
  RelocKind kind;
  uint32_t a, b;
};

// 'KCOD'. A section that does not start with this is an older code section
// (no identity) and is rejected before any relocation.
inline constexpr uint32_t kCodeMagic = 0x4B434F44;
inline constexpr uint32_t kCodeVersion = 12;

// One thing code shared between instantiations reads from the running body's
// pool: `reloc_value(body, kind, a, b)`.
struct PoolSlot {
  RelocKind kind;
  uint32_t a, b;
};

struct CodeBlock {
  std::vector<uint8_t> code;
  std::vector<Reloc> relocs;  // of a block with more than one body: Helper only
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

struct CodeSection {
  std::vector<CodeBlock> blocks;
  std::vector<CompiledBody> bodies;  // indexed by body id
};

std::vector<uint8_t> write_code(const CodeSection& section);
std::expected<CodeSection, std::string> read_code(std::span<const uint8_t> bytes);

}  // namespace kit
