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
// code belongs to. `a` and `b` index into that body.
enum class RelocKind : uint8_t {
  Body,              // the FnBody
  Pc,                // an instruction: block a, index b
  MemberMt,          // member_mt[a]
  CallIfaceMt,       // call_iface_mt[a]
  TypeOpMt,          // type_op_mt[a]
  RegMt,             // reg_mt[a]
  ClosureMt,         // closure_sites[a].mt
  ClosureSingleton,  // closure_sites[a].singleton
  String,            // string literal a
  Counters,          // the FnBody's tier-up counters of tier a
  Branch,            // the Profile's branch counts of block a
  Receiver,          // the Profile's receiver counts of call a
  SpecMt,            // the MethodTable tier 3 code bets on at deopt point a
  Helper,            // runtime helper a (jit.cpp)
};

struct Reloc {
  uint32_t offset;  // of the 8 bytes in the code
  RelocKind kind;
  uint32_t a, b;
};

// 'KCOD'. A section that does not start with this is an older code section
// (no identity) and is rejected before any relocation.
inline constexpr uint32_t kCodeMagic = 0x4B434F44;
inline constexpr uint32_t kCodeVersion = 1;

struct CompiledBody {
  uint32_t fn_index;
  std::vector<uint8_t> code;  // empty: not precompiled (extern, or compiled on first call)
  std::vector<Reloc> relocs;
  // Closed type arguments, as element_spelling. Empty for a non-generic body.
  // Process pointers are not stored: another process compares these spellings
  // with its own FnBody::inst before patching.
  std::vector<std::string> args;
};

// Indexed by body id.
std::vector<uint8_t> write_code(std::span<const CompiledBody> bodies);
std::expected<std::vector<CompiledBody>, std::string> read_code(std::span<const uint8_t> bytes);

}  // namespace kit
