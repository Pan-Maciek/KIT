#pragma once

// Baseline JIT (docs/internals/jit.md): compiles quickened FnBodies to x86-64 with
// asmjit templates. Every body runs as compiled code, compiled on its first call
// (or precompiled by `kit build`). Compiled code keeps its state in Task::Frames
// (one slot per IR register), calls go through the code table, and runtime
// errors unwind to the innermost entry trampoline.

#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace kit {

class Vm;
struct FnBody;
struct JitImpl;
struct CodeBlock;

// There is no way to run a body without compiled code.
[[noreturn]] void jit_fatal(std::string_view what);

struct JitOptions {
  // Print the code of bodies of this function ("*": all) to stderr.
  std::string dump;
  // Print a line per compilation, tier-up, deopt and OSR entry to stderr
  // (runtime/log.h; KIT_LOG=jit, `kit run --log jit`).
  bool log = false;
  // Code Jit::precompile() made for the same module, to start with (not loaded
  // under GC stress or with `dump`, which need their own code). Read by the
  // Vm's constructor only.
  std::span<const uint8_t> precompiled;
  // `precompiled` is a private, writable mapping of its own, which outlives the Vm: used without a copy.
  bool precompiled_in_place = false;
  // Who makes tier 0 code. "": the Kit JIT the process carries (a JIT segment, image/exe.h), or the C++ JIT if
  // it carries none, as the bare runtime that bootstraps does. "0": the C++ JIT. Otherwise the file of another Kit
  // JIT: a module image of the app jit/host, or a runtime with a segment. KIT_JIT_KIT; also set in options made
  // without from_env(), so that a whole test run can be switched over.
  std::string kit_compiler = default_kit_compiler();
  static std::string default_kit_compiler();

  // Tier-up thresholds: a body is recompiled as tier 1 (with profiling) when its
  // calls or its loop-header entries reach these counts (0: at the first).
  // Compiled code reads them from the JitContext.
  uint32_t tier_calls = 1000;
  uint32_t tier_loops = 10000;
  // The same for tier 1 code (which profiles), counted from its start.
  uint32_t t1_calls = 2000;
  uint32_t t1_loops = 20000;
  // Tier 3 only bets on what T1 saw at least this many times, and only until
  // this many bets on one body have failed (after which it gets plain code).
  uint32_t bet_samples = 500;
  uint32_t max_deopts = 3;
  // Tier 3 (and plain tier 2) code inlines direct calls of callees of at most
  // `inline_max_instrs` instructions, up to `inline_max_total` per body.
  bool inlining = true;
  // Tier 2/3 code goes through SSA and back (jit/ssa.h): folding, check elision, shared registers.
  bool ssa = true;
  // Tier 2/3 code keeps the hottest integer registers of loops without calls in machine registers.
  bool pin_loops = true;
  // Instantiations of a generic function whose code of a tier is the same run one copy of it.
  bool sharing = true;
  // A trait accessor (`call.iface` of a getter or setter that every implementor backs with a stored field at one
  // offset) is compiled as a load or store at it, with no dispatch (docs/design/traits-and-composition.md §5A).
  bool uniform_fields = true;
  // The Kit JIT keeps hot values in registers across blocks in precompiled code (jit/core Allocate.kit).
  // Off: such code never tiers up, and has not yet been shown to beat the code that does.
  bool aot_opt = false;
  // Append where each block of code lies, and whose it is, to /tmp/perf-<pid>.map, which `perf` reads to name
  // samples. Precompiled code is then copied out of the executable, as perf only looks there for anonymous memory.
  bool perf_map = false;
  // A trait call that only one method can answer, by the class declarations, is a direct call in tier 0 code.
  bool exact_calls = true;
  // Verify tier 1 cache hits by re-emitting them, and check exact_calls assumptions at exit.
  bool check_facts = false;
  // Every body this Vm runs has precompiled code, and reaching one that does not ends the program. The Kit JIT's
  // own Vm is so, as it has nothing to compile itself with.
  bool sealed = false;
  // Vm::restart() will be called: code keeps checking that lazy globals and immortal instances are initialized.
  bool restartable = false;
  uint32_t inline_max_instrs = 40;
  uint32_t inline_max_total = 200;

  // KIT_LOG=jit, KIT_JIT_DUMP=<fn name|*>, KIT_TIER_CALLS, KIT_TIER_LOOPS, KIT_T1_CALLS, KIT_T1_LOOPS, KIT_BET_SAMPLES,
  // KIT_INLINE (0: no inlining), KIT_INLINE_MAX (instructions of a callee), KIT_SSA (0: not through SSA), KIT_PIN (0: no loop registers),
  // KIT_SHARE (0: no shared generic code), KIT_UNIFORM (0: no uniform-offset trait accessors), KIT_AOT_OPT (1: registers across blocks in built programs), KIT_EXACT (0: no direct
  // trait calls at tier 0), KIT_CHECK_FACTS.
  static JitOptions from_env();
};

// The file whose JIT segment is the default Kit JIT, in place of the running executable's. For processes that
// carry none, like kit_tests; call before anything is compiled. It must have one.
void set_default_jit_file(std::string path);

struct JitStats {
  uint64_t compiled = 0;    // bodies compiled
  uint64_t precompiled = 0; // bodies made with precompiled code
  uint64_t reused_tier1 = 0;  // shared tier 1 entries that skipped machine code generation
  uint64_t shared = 0;      // compilations (or precompiled bodies) that got code another instantiation had
  uint64_t shared_hot = 0;  // of those, tier 2 and 3 compilations
  uint64_t code_bytes = 0;  // machine code generated for bodies (shared code once)
  uint64_t tiered = 0;      // tier-ups: recompilations at a higher tier
  uint64_t osr_entries = 0; // running activations moved into newer code at a loop header
  uint64_t t2_compiled = 0; // tier 3 versions built
  uint64_t deopts = 0;      // failed bets
  uint64_t invalidated = 0; // tier 3 versions given up (the body went back to tier 1)
  uint64_t inlined = 0;     // tier 2/3 versions with calls inlined
  uint64_t generic_inlines = 0;  // instantiated generic callees merged into optimized views
  uint64_t fused_branches = 0;   // branches emitted directly from a comparison or test
  uint64_t skipped_pin_stores = 0;  // pinned definitions superseded before a frame read
  uint64_t pinned_loops = 0; // loops compiled with registers of their own
  uint64_t ssa_views = 0;   // tier 2/3 versions made through SSA
  uint64_t ssa_regs_in = 0; // registers of the bodies that went through SSA ...
  uint64_t ssa_regs_out = 0;  // ... and of the views made from them
  uint64_t hoisted = 0;  // loop-invariant instructions moved to preheaders
  uint64_t reused_exprs = 0;
  uint64_t reused_loads = 0;
  uint64_t checks_elided = 0; // null and bounds checks proven redundant in SSA views
  uint64_t devirtualized = 0;  // call.iface on an immortal class compiled as a direct call
  uint64_t uniform_accessors = 0;  // trait accessor calls compiled as one load or store (not counting precompiled code)
  uint64_t exact_calls = 0;        // trait calls tier 0 code makes directly (not counting precompiled code)
};

class Jit {
 public:
  Jit(Vm& vm, JitOptions options);
  ~Jit();
  Jit(const Jit&) = delete;
  Jit& operator=(const Jit&) = delete;

  // A new body exists: give it its code table entry (the slow-call stub, which
  // compiles it, or runs it if it is extern).
  void add_body(const FnBody& b);
  // Compiles `b` if it has no code yet. Not for extern bodies.
  void ensure_compiled(const FnBody& b);
  // Runs compiled body `b` on the window `regs` (arguments already written;
  // the window starts at the Task's free slot). An error comes back with the
  // message and the trace of the compiled frames; after Process.exit the
  // result is nullopt (the Vm's exit code is set).
  std::expected<std::optional<uint64_t>, std::string> enter(const FnBody& b, uint64_t* regs);

  // Compiles every body reachable from the module's entry and returns the code
  // in loadable form (runtime/saved.h). Call before anything has run.
  // `function_offsets` are of the image the module was read from (image::LoadOptions), so that it can be read lazily.
  std::vector<uint8_t> precompile(std::span<const uint32_t> function_offsets = {});
  // The same, with `replacements` for the code of some bodies, in the form of write_replacements
  // (jit/share/host.cpp). Fails on malformed input.
  std::expected<std::vector<uint8_t>, std::string> precompile_with(std::span<const uint8_t> replacements,
                                                                  std::span<const uint32_t> function_offsets = {});
  // The bodies a JIT written in Kit can compile, and the layout it compiles against (jit/core/src/Input.kit).
  std::vector<uint8_t> describe_bodies();
  const JitStats& stats() const;

 private:
  std::unique_ptr<JitImpl> impl_;
};

}  // namespace kit
