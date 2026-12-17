#pragma once

#include "ir/ir.h"

namespace kit {

// Which of `in.a`, `in.b`, `in.c` the opcode reads as registers (bit 0, 1, 2). Call
// arguments are not here (see has_args).
inline unsigned use_mask(const Instr& in) {
  switch (op_info(in).shape) {
    case Shape::Const:
    case Shape::ConstStr:
    case Shape::New:
    case Shape::GlobalLoad:
    case Shape::Jmp:
    case Shape::Call:
    case Shape::ClosureNew:
    case Shape::Trap: return 0;
    case Shape::Mov:
    case Shape::Unary:
    case Shape::Br:
    case Shape::Switch:
    case Shape::FieldLoad:
    case Shape::GlobalStore:
    case Shape::TypeOp:
    case Shape::Effect:
    case Shape::ClosureCap:
    case Shape::ClosureCall: return 1;
    case Shape::Ret: return in.a != kNoReg ? 1 : 0;
    case Shape::Binary: return in.imm_b() ? 1 : 3;
    case Shape::Store: return in.imm_b() ? 5 : 7;
    case Shape::FieldStore:
    case Shape::RefStore: return 5;
  }
  return 0;
}

inline bool has_args(const Instr& in) {
  const Shape s = op_info(in).shape;
  return s == Shape::Call || s == Shape::ClosureNew || s == Shape::ClosureCall;
}

// Visit fixed operands first, then the call site's variable-length arguments.
template <typename F>
void for_each_read(const Function& fn, const Instr& in, F&& f) {
  const unsigned mask = use_mask(in);
  if (mask & 1) f(in.a);
  if (mask & 2) f(in.b);
  if (mask & 4) f(in.c);
  if (has_args(in))
    for (Reg r : fn.calls[static_cast<std::size_t>(in.imm)].args) f(r);
}

}  // namespace kit
