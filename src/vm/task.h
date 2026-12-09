#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "ir/ir.h"

namespace kit {

// A Task is one green thread: its own register-slot stack and frame stack.
//
// For now there is exactly one Task (the main one), but the GC and the future
// scheduler should always reach execution state through Tasks, never through
// "the current stack". Roots = the ref-typed slots of every frame of every Task.
struct Task {
  struct Frame {
    const Function* fn;
    const Instr* pc;     // next instruction to execute (saved while calling)
    std::size_t base;    // first slot of this activation in `slots`
    Reg ret_dst;         // caller register for the result (kNoReg: discard)
  };

  // One contiguous stack of untyped 64-bit register slots. Each activation
  // owns the window [base, base + fn->regs.size()).
  std::vector<uint64_t> slots;
  std::vector<Frame> frames;
};

}  // namespace kit
