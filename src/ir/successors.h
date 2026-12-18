#pragma once

#include <cstdint>
#include <utility>
#include <vector>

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

// Whether the blocks reachable from the entry contain a cycle. Unlike `has_back_edge`, which only sees a jump to a
// block of a lower or equal index (blocks that inlining appends make plain straight lines look like that), it
// answers for the graph.
inline bool has_cycle(const Function& fn) {
  enum : uint8_t { White, Grey, Black };
  std::vector<uint8_t> color(fn.blocks.size(), White);
  std::vector<std::pair<BlockId, std::vector<BlockId>>> stack;
  auto successors = [&](BlockId bi) {
    std::vector<BlockId> out;
    for_each_successor(fn, fn.blocks[bi].instrs.back(), [&](BlockId target, Reg) { out.push_back(target); });
    return out;
  };
  stack.emplace_back(0, successors(0));
  color[0] = Grey;
  while (!stack.empty()) {
    auto& [bi, rest] = stack.back();
    if (rest.empty()) {
      color[bi] = Black;
      stack.pop_back();
      continue;
    }
    const BlockId next = rest.back();
    rest.pop_back();
    if (color[next] == Grey) return true;
    if (color[next] == White) {
      color[next] = Grey;
      stack.emplace_back(next, successors(next));
    }
  }
  return false;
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
