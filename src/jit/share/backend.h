#pragma once

// asmjit is confined to the CPU/OS backends. The portable JIT core talks to
// this interface with plain bytes, table references and offsets.

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "jit/precompiled.h"
#include "jit/share/jit_internal.h"

namespace kit::jit_backend {

struct RuntimeStubs {
  // The entry trampoline: runs `code` on the window `regs`.
  EntryResult (*entry)(JitContext*, void* code, uint64_t* regs, EntryRecord* rec, uint32_t body_id) = nullptr;
  // Back into the trampoline that pushed `rec`.
  void (*unwind)(EntryRecord* rec) = nullptr;
  // The code table entry of every body that is not compiled.
  void* slow = nullptr;
  // Into compiled code at `target`, as the activation `frame` with the stack pointer `rsp`
  // (an exception handler).
  void (*resume)(JitContext*, Task::Frame* frame, uint64_t rsp, void* target) = nullptr;
};

// The result of compiling one body: bytes, table references, pool slots read by
// shared code, and label offsets the portable lifecycle needs for OSR/deopt and
// exception handlers.
struct BodyImage {
  bool failed = false;
  std::vector<uint8_t> code;
  std::vector<TableRef> refs;
  std::vector<PoolSlot> slots;
  std::vector<uint32_t> block_offsets;   // per Function::blocks
  std::vector<uint32_t> resume_points;   // per DeoptPoint in the plan
  std::string listing;                   // KIT_JIT_DUMP text, when requested
};

// What the portable JIT core needs from a target backend (one per host target).
// The x86-64/asmjit implementation lives under cpu/ and os_cpu/; a Kit backend
// implements this same surface over its own assembler and executable memory.
class Backend {
 public:
  virtual ~Backend() = default;
  // The target runtime stubs (entry, unwind, slow call, resume).
  virtual RuntimeStubs runtime_stubs() = 0;
  // Entry code for a C or intrinsic binding (BindingKind::C / Intrinsic).
  virtual void* binding_stub(const Function& fn) = 0;
  // Entry code for a native with a direct form; `slow` takes over when it fails.
  virtual void* leaf_stub(LeafFn leaf, Vm& vm, uint32_t body_id, void* slow) = 0;
  // Compiles `b` at `tier`; with `share`, also records the pool slots the
  // emitted code reads from the instantiation.
  virtual BodyImage compile_body(JitImpl& j, const FnBody& b, int tier, const std::vector<DeoptPoint>* plan,
                                 bool share, bool dump) = 0;
  // Copies finished machine code into executable memory and returns its entry.
  // Null on failure.
  virtual void* install(std::span<const uint8_t> code) = 0;
};

std::unique_ptr<Backend> make_backend();

// Makes the place `at` of `code` (TableRef::offset) refer to the table word `distance` bytes from the start of `code`.
void link(std::span<uint8_t> code, uint32_t at, int64_t distance);
// Fills `code` with trapping bytes up to a multiple of `alignment`.
void pad_code(std::vector<uint8_t>& code, std::size_t alignment);

}  // namespace kit::jit_backend
