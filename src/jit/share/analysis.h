#pragma once

// Analysis of a body that does not depend on the instruction set: the control
// flow graph, liveness, and what decides the shape of its frame.

#include <cstddef>
#include <cstdint>
#include <vector>

#include "ir/op.h"
#include "vm/vm.h"

namespace kit {

struct JitImpl;

// A set of registers, one bit each.
using RegBits = std::vector<uint64_t>;
inline void bit_set(RegBits& b, std::size_t r) { b[r / 64] |= uint64_t{1} << (r % 64); }
inline bool bit_test(const RegBits& b, std::size_t r) { return ((b[r / 64] >> (r % 64)) & 1) != 0; }

// Calls f(reg) for every register `in` reads.
template <typename F>
void for_each_read(const Function& fn, const Instr& in, F&& f) {
  const OpInfo& info = op_info(in);
  switch (info.shape) {
    case Shape::Const:
    case Shape::ConstStr:
    case Shape::New:
    case Shape::GlobalLoad:
    case Shape::Jmp:
    case Shape::Trap:
      break;
    case Shape::Mov:
    case Shape::Unary:
    case Shape::Br:
    case Shape::Switch:
    case Shape::FieldLoad:
    case Shape::GlobalStore:
    case Shape::TypeOp:
    case Shape::Effect:
      f(in.a);
      break;
    case Shape::Ret:
      if (in.a != kNoReg) f(in.a);
      break;
    case Shape::Binary:
      f(in.a);
      if (!in.imm_b()) f(in.b);
      break;
    case Shape::Store:
      f(in.a);
      if (!in.imm_b()) f(in.b);
      f(in.c);
      break;
    case Shape::FieldStore:
    case Shape::RefStore:
      f(in.a);
      f(in.c);
      break;
    case Shape::Call:
    case Shape::ClosureNew:
      for (Reg r : fn.calls[static_cast<std::size_t>(in.imm)].args) f(r);
      break;
    case Shape::ClosureCap:
      f(in.a);
      break;
    case Shape::ClosureCall:
      f(in.a);
      for (Reg r : fn.calls[static_cast<std::size_t>(in.imm)].args) f(r);
      break;
  }
}

// The blocks the terminator of `b` goes to (`out` is cleared first).
void block_successors(const Function& fn, const Block& b, std::vector<BlockId>& out);

// The register the terminator of `b` writes on the edge to its `successor`th
// block: a fallible call defines its result on the ok edge (0) and its error
// on the other (1), so neither counts as written by the block itself.
inline Reg edge_def(const Function& fn, const Block& b, std::size_t successor) {
  const Instr& t = b.instrs.back();
  if (!is_try_call(t.op)) return kNoReg;
  return successor == 0 ? t.dst : fn.calls[static_cast<std::size_t>(t.imm)].err_reg;
}

// Per block: 1 if some jump to it goes backwards (a loop header).
std::vector<uint8_t> loop_headers(const Function& fn);

// Whether `in` accesses a global that is not ready yet, so that its code has to
// run the initializer. A global that is ready when its user is compiled stays ready.
bool needs_init_check(const JitImpl& j, const FnBody& b, const Instr& in);

// Whether executing `in` can raise an exception (docs/internals/jit.md, "Exceptions"): a `throw`, a call, or a
// global access that may run its initializer. Faults (null, bounds, ...) are not catchable.
inline bool may_throw(const Instr& in) {
  const Shape s = op_info(in).shape;
  return in.op == Op::Throw || s == Shape::Call || s == Shape::ClosureCall || s == Shape::GlobalLoad ||
         s == Shape::GlobalStore;
}

struct BodyAnalysis {
  bool has_safepoint = false;
  bool has_helper = false;
  bool leaf_no_frame = false;
  std::vector<uint8_t> is_header;   // per block: target of a back edge
  std::vector<Reg> zero_regs;       // registers the prologue zeroes
  std::vector<uint32_t> pred_count;  // per block
  std::vector<RegBits> live_in;
  std::vector<RegBits> live_out;
  // Exception handlers; both empty in a function without them. A covered block may be left for its handlers
  // from any instruction that may throw, which then needs what they read in the slots.
  std::vector<RegBits> handler_live;  // per block: what the handlers covering it read
  std::vector<uint8_t> is_handler;    // per block: a handler block
};

// `has_slots`: the code is shared between instantiations; `has_plan`: it has deopt points.
BodyAnalysis analyze_body(const JitImpl& j, const FnBody& b, bool has_slots, bool has_plan);

// Per instruction of a block: the index of the last read of what it defines
// (`ninstrs` if live out of the block, -1 if never read). `handler_live`: the block's
// BodyAnalysis::handler_live, or null; an instruction that may throw counts as reading it just after itself, so
// that the value is stored before the instruction runs.
void compute_block_uses(const Function& fn, const RegBits& live_out, const RegBits* handler_live, const Instr* code,
                        std::size_t ninstrs, std::vector<int32_t>& def_last_use);

}  // namespace kit
