#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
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
    const Instr* pc;        // next instruction to execute (saved while calling); compiled frames: see jit.md
    std::size_t base;       // first slot of this activation in `slots`
    Reg ret_dst;            // caller register for the result (kNoReg: discard; unused by compiled frames)
    const RefMap* ref_map;  // ref slots of this frame (GC roots); per instantiation for generic code
    const FnBody* body;     // the (function, instantiation) being run; owns ref_map
  };

  // Both stacks are fixed-capacity regions reserved once (mmap with
  // MAP_NORESERVE, committed lazily by the OS) that never move, so compiled
  // code may keep raw pointers into them (docs/jit.md). The slot stack has no
  // separate top: the first free slot is the end of the top frame's window
  // (free_slot()), so compiled code only maintains `frame_count`.
  static constexpr std::size_t kDefaultSlotBytes = std::size_t{512} << 20;  // virtual
  static constexpr std::size_t kDefaultFrameCapacity = std::size_t{1} << 20;
  // Mapped beyond slot_capacity: compiled code writes a callee's arguments
  // (at most kMaxRegs) before the callee's prologue checks the capacity.
  static constexpr std::size_t kSlotSlack = std::size_t{1} << 16;

  explicit Task(std::size_t slot_bytes = kDefaultSlotBytes, std::size_t frame_capacity = kDefaultFrameCapacity);
  ~Task();
  Task(const Task&) = delete;
  Task& operator=(const Task&) = delete;

  // One contiguous stack of untyped 64-bit register slots. Each activation
  // owns the window [base, base + fn->regs.size()), zeroed when it is pushed.
  uint64_t* slots = nullptr;
  std::size_t slot_capacity = 0;  // in slots
  // frames[0 .. frame_count) are live.
  Frame* frames = nullptr;
  std::size_t frame_count = 0;
  std::size_t frame_capacity = 0;
  // The current maximum depth (Interpreter::max_frames, clamped to frame_capacity).
  std::size_t frame_limit = 0;

  std::span<const Frame> active_frames() const { return {frames, frame_count}; }
  Frame& top() { return frames[frame_count - 1]; }
  // First slot not used by any live frame.
  std::size_t free_slot() const {
    if (frame_count == 0) return 0;
    const Frame& f = frames[frame_count - 1];
    return f.base + f.fn->regs.size();
  }
};

}  // namespace kit
