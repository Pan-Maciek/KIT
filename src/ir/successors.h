#pragma once

#include "ir/ir.h"

namespace kit {

// Visit every edge in terminator order, including repeated destinations. The
// second argument names the register defined only on that edge, if any.
template <typename F>
void for_each_successor(const Function& fn, const Instr& t, F&& visit) {
  if (t.op == Op::Jmp) visit(t.b, kNoReg);
  else if (t.op == Op::Br) {
    visit(t.b, kNoReg);
    visit(t.c, kNoReg);
  } else if (t.op == Op::Switch) {
    const SwitchInfo& sw = fn.switches[static_cast<std::size_t>(t.imm)];
    visit(sw.default_block, kNoReg);
    for (const SwitchCase& c : sw.cases) visit(c.target, kNoReg);
  } else if (is_try_call(t.op)) {
    const CallInfo& ci = fn.calls[static_cast<std::size_t>(t.imm)];
    visit(ci.ok_block, t.dst);
    visit(ci.err_block, ci.err_reg);
  }
}

inline bool has_back_edge(const Function& fn) {
  for (std::size_t bi = 0; bi < fn.blocks.size(); ++bi) {
    bool found = false;
    for_each_successor(fn, fn.blocks[bi].instrs.back(), [&](BlockId target, Reg) {
      if (target <= bi) found = true;
    });
    if (found) return true;
  }
  return false;
}

}  // namespace kit
