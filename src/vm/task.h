#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "ir/ir.h"

namespace kit {

// Which register slots of a function's frame hold refs: one bit per
// register, derived from the register types (every register has one type
// for the whole function, so this is exact at every instruction).
struct RefMap {
  std::vector<uint64_t> words;

  static RefMap for_function(const Function& fn) {
    RefMap m;
    m.words.assign((fn.regs.size() + 63) / 64, 0);
    for (std::size_t i = 0; i < fn.regs.size(); ++i)
      if (fn.regs[i].type.is_ref()) m.words[i / 64] |= uint64_t{1} << (i % 64);
    return m;
  }

  static RefMap for_globals(const std::vector<GlobalInfo>& globals) {
    RefMap m;
    m.words.assign((globals.size() + 63) / 64, 0);
    for (std::size_t i = 0; i < globals.size(); ++i)
      if (globals[i].type.is_ref()) m.words[i / 64] |= uint64_t{1} << (i % 64);
    return m;
  }

  bool empty() const {
    for (uint64_t w : words)
      if (w) return false;
    return true;
  }

  // Calls f(register index) for every ref register.
  template <typename F>
  void for_each(F&& f) const {
    for (std::size_t w = 0; w < words.size(); ++w)
      for (uint64_t bits = words[w]; bits; bits &= bits - 1)
        f(w * 64 + static_cast<std::size_t>(std::countr_zero(bits)));
  }
};

// A Task is one green thread: its own register-slot stack and frame stack.
//
// For now there is exactly one Task (the main one), but the GC and the future
// scheduler always reach execution state through Tasks, never through
// "the current stack". Roots = the ref-typed slots of every frame of every
// Task (see Heap::register_task).
struct FnBody;  // an execution tier's per-(function, instantiation) code (vm/interpreter.h)

struct Task {
  struct Frame {
    const Function* fn;
    const Instr* pc;        // next instruction to execute (saved while calling)
    std::size_t base;       // first slot of this activation in `slots`
    Reg ret_dst;            // caller register for the result (kNoReg: discard)
    const RefMap* ref_map;  // ref slots of this frame (GC roots); per instantiation for generic code
    const FnBody* body;     // the (function, instantiation) being run; owns ref_map
  };

  // One contiguous stack of untyped 64-bit register slots. Each activation
  // owns the window [base, base + fn->regs.size()).
  std::vector<uint64_t> slots;
  std::vector<Frame> frames;
};

}  // namespace kit
