#pragma once

// Baseline JIT (docs/jit.md): compiles quickened FnBodies to x86-64 with
// asmjit templates. Compiled frames are interpreter frames (Task::Frame, one
// slot per IR register), bodies switch tiers through the code table, and
// runtime errors unwind to the innermost entry trampoline.

#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <string>

namespace kit {

class Interpreter;
struct FnBody;
struct JitImpl;

struct JitOptions {
  bool enabled = false;
  // A body is compiled when it is entered interpreted more than this many
  // times (0: on its first call).
  uint32_t threshold = 100;
  // Print the code of bodies of this function ("*": all) to stderr.
  std::string dump;

  // KIT_JIT=0|1, KIT_JIT_THRESHOLD=<n>, KIT_JIT_DUMP=<fn name|*>.
  static JitOptions from_env();
};

struct JitStats {
  uint64_t compiled = 0;    // bodies compiled
  uint64_t failed = 0;      // bodies that could not be compiled (stay interpreted)
  uint64_t code_bytes = 0;  // machine code generated for bodies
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
  // Runs compiled body `b` on the window `regs` (arguments already written;
  // the window starts at the Task's free slot). An error comes back with the
  // message and the trace of the compiled frames; after Process.exit the
  // result is nullopt (the interpreter's exit code is set).
  std::expected<std::optional<uint64_t>, std::string> enter(const FnBody& b, uint64_t* regs);

  const JitOptions& options() const;
  const JitStats& stats() const;

 private:
  std::unique_ptr<JitImpl> impl_;
};

}  // namespace kit
