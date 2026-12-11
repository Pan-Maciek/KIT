#pragma once

// Baseline JIT (docs/jit.md): compiles quickened FnBodies to x86-64 with
// asmjit templates. Compiled frames are interpreter frames (Task::Frame, one
// slot per IR register), bodies switch tiers through the code table, and
// runtime errors unwind to the innermost entry trampoline.

#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kit {

class Interpreter;
struct FnBody;
struct JitImpl;

struct JitOptions {
  bool enabled = true;
  // A body is compiled when it is entered interpreted more than this many
  // times (0: on its first call).
  uint32_t threshold = 30;
  // A body with loops is compiled on-stack when interpreted jumps to its
  // loop headers reach this count (0: on the first loop-header jump).
  uint32_t osr_threshold = 200;
  // Print the code of bodies of this function ("*": all) to stderr.
  std::string dump;
  // Code Jit::precompile() made for the same module, to start with (not loaded
  // under GC stress or with `dump`, which need their own code). Read by the
  // Interpreter's constructor only.
  std::span<const uint8_t> precompiled;

  // KIT_JIT=0|1, KIT_JIT_THRESHOLD=<n>, KIT_JIT_OSR_THRESHOLD=<n>, KIT_JIT_DUMP=<fn name|*>.
  static JitOptions from_env();
};

struct JitStats {
  uint64_t compiled = 0;    // bodies compiled
  uint64_t precompiled = 0; // bodies loaded precompiled
  uint64_t code_bytes = 0;  // machine code generated for bodies
  uint64_t osr_entries = 0; // on-stack replacement transfers into compiled code
};

class Jit {
 public:
  Jit(Interpreter& interp, JitOptions options);
  ~Jit();
  Jit(const Jit&) = delete;
  Jit& operator=(const Jit&) = delete;

  // A new body exists: give it its code table entry (the slow-call stub).
  void add_body(const FnBody& b);
  // Called on every interpreted entry of `b`: counts it, compiles `b` once it
  // is hot, and returns its code (nullptr: run it in the interpreter).
  void* hot_code(const FnBody& b);
  // Called on every interpreted back-edge targeting `block` of `b`: counts
  // back-edges, compiles `b` when hot, and returns the OSR entry address.
  void* osr_code(const FnBody& b, uint16_t block);
  // Runs compiled body `b` on the window `regs` (arguments already written;
  // the window starts at the Task's free slot). An error comes back with the
  // message and the trace of the compiled frames; after Process.exit the
  // result is nullopt (the interpreter's exit code is set).
  std::expected<std::optional<uint64_t>, std::string> enter(const FnBody& b, uint64_t* regs);
  // Transfers an already-pushed interpreted frame `b` at `block` into its
  // compiled OSR entry. The frame is popped when compiled code returns or
  // raises; `regs` is the frame's slot window.
  std::expected<std::optional<uint64_t>, std::string> enter_osr(const FnBody& b, uint16_t block, uint64_t* regs);

  // Compiles every body reachable from the module's entry and returns the code
  // in loadable form (jit/precompiled.h). Call before anything has run.
  std::vector<uint8_t> precompile();
  // Installs what precompile() returned. Call before anything has run.
  void load_precompiled(std::span<const uint8_t> code);

  const JitOptions& options() const;
  const JitStats& stats() const;

 private:
  std::unique_ptr<JitImpl> impl_;
};

}  // namespace kit
