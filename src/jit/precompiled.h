#pragma once

// Compiled code before it is linked: what a compilation makes, wherever the compiler runs
// (docs/internals/jit.md, "Precompiled code").

#include <cstdint>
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
  // What the code needs of the frame past the body's own slots, and which of those hold references.
  uint32_t extra_slots = 0;
  std::vector<uint32_t> ref_slots;
};

}  // namespace kit
