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
struct FnBody;  // per-(function, instantiation) code (vm/vm.h)

// Common prefix of FnBody so Task::Frame stays independent of the Vm.
struct FrameBody {
  const Function* fn = nullptr;
  RefMap ref_map;
  // The slots of an activation's window: one per register, then the storage of
  // the struct and byref registers ("wide" registers, docs/internals/ir.md "Structs").
  uint32_t frame_slots = 0;
  std::vector<uint32_t> wide_offset;  // per register: its first storage slot, or 0 if not wide (empty: none is)
  // For code shared between instantiations (docs/internals/jit.md, "Shared generic code"), per
  // tier: what a new activation of this body puts in its frame, the body it runs as (itself
  // or a view) and the values the code reads of it.
  mutable const FrameBody* entry_frame[4] = {};
  mutable const uint64_t* entry_pool[4] = {};

  bool has_wide() const { return !wide_offset.empty(); }
};

struct Task {
  struct Frame {
    const FrameBody* body;  // +0: FnBody (owns fn and ref_map)
    const Instr* pc;        // +8: return or fault pc (for stack traces)
    uint64_t* regs;         // +16: slot window start (slots + base)
    const uint64_t* pool = nullptr;  // +24: shared code only: its values for this activation
  };
  static_assert(sizeof(Frame) == 32);

  // Both stacks are fixed-capacity regions reserved once (mmap with
  // MAP_NORESERVE, committed lazily by the OS) that never move, so compiled
  // code may keep raw pointers into them (docs/internals/jit.md). The slot stack has no
  // separate top: the first free slot is the end of the top frame's window
  // (free_slot()), so compiled code only maintains `frame_top`.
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
  // owns the window [base, base + body->frame_slots), zeroed when it is pushed.
  uint64_t* slots = nullptr;
  std::size_t slot_capacity = 0;  // in slots
  // frames[0 .. frame_count()) are live; frame_top points one past the top frame.
  Frame* frames = nullptr;
  Frame* frame_top = nullptr;
  // The current maximum depth pointer (frames + min(max_frames, frame_capacity)).
  Frame* frame_end = nullptr;
  std::size_t frame_capacity = 0;

  std::size_t frame_count() const { return static_cast<std::size_t>(frame_top - frames); }
  void set_frame_limit(std::size_t limit) {
    frame_end = frames + (limit < frame_capacity ? limit : frame_capacity);
  }
  std::span<const Frame> active_frames() const { return {frames, frame_top}; }
  Frame& top() { return *(frame_top - 1); }
  // First slot not used by any live frame.
  std::size_t free_slot() const {
    if (frame_top == frames) return 0;
    const Frame& f = *(frame_top - 1);
    return static_cast<std::size_t>(f.regs - slots) + f.body->frame_slots;
  }
};

}  // namespace kit
