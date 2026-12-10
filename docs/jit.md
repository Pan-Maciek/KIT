# Baseline JIT: design and plan

Status: **paused** (2026-12-10) until IR v2 phase P2b ([ir-v2.md](ir-v2.md)): kitc's speed depends
on generic IR, while structs, byrefs and spans only need their specs settled first. The JIT consumes
the interpreter's **quickened per-instantiation bodies** (ir-v2.md D1), so it never sees `.t` ops.
The barrier contract changed: JIT code must emit **both** the load barrier (`load_ref`) and the store
barrier (`store_ref`) on heap ref accesses (design.md §4). The started fixed-capacity Task stacks
are in `git stash` ("WIP baseline JIT: fixed-capacity Task stacks"), and they land with IR v2 P4
(byrefs need them too). The P1–P3 phases below predate the tiering decision and get rewritten
when the JIT resumes.

## Tiering and speculation (user decisions, 2026-12-10)

- **The JIT runtime starts with the app**, but compiles nothing up front. Every function starts in
  the interpreter, which is itself generated machine code (a template interpreter, design.md
  "Tier 0 is a template interpreter"). Per-function **call counters** and **loop back-edge counters** trigger
  compilation when they cross a threshold. Hot loops in a long-running function enter compiled code
  through **on-stack replacement (OSR)** at a loop header.
- **Mixed mode from day one.** The code table entry of an uncompiled function points at a
  trampoline into the interpreter. Interpreted code calls compiled code through the same table.
  Because a baseline activation uses exactly the interpreter's frame and slot layout, switching
  tiers at a block boundary (OSR in, deopt out) only needs a `pc` and a jump.
- **Speculative compilation must be possible.** Compiled code may rely on assumptions (a dominant
  receiver type, an untaken branch, a non-null value, a type argument), each guarded by a check.
  On a failed guard it **deoptimizes**: it rebuilds the interpreter frame(s) from deopt metadata (the
  slot values at the guard; for baseline code they are already in the slots) and resumes the
  interpreter at that instruction.
- **Invalidation and recompilation.** A code version records its assumptions. When one fails often
  (a per-site deopt counter), or a dependency breaks, the code is **invalidated**: the code table goes
  back to the interpreter (or a lower tier), activations still on the stack deopt when control
  returns to them, and the function is recompiled later **under different assumptions** (the failed
  speculation is not repeated at that site).
- **Built executables start in precompiled, prelinked code** (design.md, "Precompiled code in
  built executables"), so code generation must also emit relocatable code into an image section,
  and its deopt metadata and assumptions must be serializable.
- **Error model (tentative, design.md §7):** error values are union *types* (`T | E...`: the value
  slots plus one error-ref slot, null meaning success), so they need nothing from the JIT beyond
  multi-slot registers and compare-and-branch. Exceptions for unexpected failures are meant to be
  **zero-cost on the happy path**, so compiled code needs unwind metadata (protected ranges or
  handler edges mapped to machine-code ranges), serializable for precompiled images too. The
  "pending flag after every call" unwinding in the P1 sketch below does not fit that. Revisit when
  the error model is settled.
- The baseline tier itself speculates little. These mechanisms are built with it (counters, mixed
  mode, OSR, a deopt path, the code table as the single switch point) so the optimizing tier can use
  them unchanged.

The baseline JIT is roadmap item 6: template code generated with asmjit, one stack slot per
IR register. Its first job is to make the self-hosted compiler fast enough to replace the
C++ front end. Baseline (Release, `build-rel`): kitc compiling itself takes **1.47 s** in the
interpreter, compared with 0.08 s for the C++ front end. **Target: under 0.3 s.**

## Design

### Shape: one JIT frame = one interpreter frame

The JIT does not invent a new stack layout. A JIT-compiled activation uses the **same
`Task::Frame` record and the same slot window** as an interpreted one:

- IR register `%i` lives at `regs[i]` (`regs = slots + frame.base`), 8 bytes, with the
  canonical slot encoding from `vm/value.h` (i32 zero-extended, bool 0/1, f64 bits, ref bits).
- Every JIT function pushes a `Task::Frame {fn, pc, base, ret_dst, ref_map}` in its prologue and
  pops it in its epilogue. The GC (`Heap` walks Tasks), stack traces and any future mixed-mode
  or deoptimization path therefore work unchanged.
- Template code keeps **no values in machine registers across IR instructions**. Every
  instruction loads its operands from slots and stores its result to a slot. So a GC that moves
  objects during a helper call (allocation) just updates slots, and no JIT stack map is needed.
  Register caching is a later optimization, limited to stretches with no safepoint.

### Prerequisite: Task stacks never move

Today `Task::slots` and `Task::frames` are `std::vector`s that grow with `resize`/`push_back`, so
raw pointers into them go stale. JIT code holds such pointers, so:

- `slots` becomes a fixed-capacity region reserved once (`mmap` with `MAP_NORESERVE`, lazily
  committed, for example 512 MiB virtual) with a `slot_top`. Overflow is reported as a kit stack
  overflow.
- `frames` becomes a fixed-capacity array of `max_frames` records with a `frame_count`.
- The interpreter moves to the same structures (bump pointers instead of `resize`), so both tiers
  share one Task format.

### Code generation

- `asmjit::x86::Assembler` (not `Compiler`): pure templates and fixed registers, which compile
  quickly and predictably. Code goes into one `asmjit::JitRuntime` per VM.
- New directory `src/jit/` (`jit.h`, `jit.cpp`, `helpers.cpp`), in the `kitcore` library.
- Fixed registers (SysV, all callee-saved): `rbx` = `regs` of the current frame, `r12` = the
  `JitContext*` (Task, heap, globals, code table, pending-error flag), `r13` = the current
  `Task::Frame*`. Scratch: `rax rcx rdx rsi rdi r8-r11`, `xmm0-xmm1`.
- **Entry ABI** of every compiled function: `uint64_t f(JitContext* ctx, uint64_t* regs)`, with
  the result in `rax` (0 for void). The caller has already written the arguments to
  `regs[0..num_params)`.
- **Prologue**: save `rbx`, `r12` and `r13`; check `frame_count < max_frames` and that the slot window
  fits (otherwise raise a stack overflow); push the Frame; zero `regs[num_params..nregs)`
  (registers start zeroed, and ref slots must never hold garbage for the GC).
- **Calls (`call`)**: the callee window starts at `regs + nregs(caller)`. Copy the arguments there,
  store the return-pc (`&instr + 1`, matching the interpreter) into the caller's `Frame::pc`, then
  `call [code_table + idx*8]`. The code table has one entry per `Module::functions`, so lazy
  compilation (a compile stub) and later tier-up are just table patches. After the call, check
  the pending flag and store `rax` to `dst`.
- **`call.virt` / `call.iface`**: the null check is inline. v1 resolves the callee index in a helper,
  phase 2 inlines the vtable load (this needs a raw `vtable` pointer on `MethodTable`).
- **Extern calls**: a C++ helper builds the `Value` args and runs the `NativeEntry` through the
  same path as `Interpreter::call_extern`. `Process.exit` sets the exit code, which unwinds like an
  error.
- **Heap ops**: v1 calls C++ helpers for `new`, `array.new.*` and `is.type`/`cast`, and emits field
  and array access inline with null and bounds checks that branch to out-of-line slow paths.
  Every inline ref load and store goes through `emit_load_barrier()` / `emit_store_barrier()`.
  They emit nothing while the GC's barriers are no-ops, so the ZGC-style collector has exactly
  two places to change.

### Errors and unwinding

- Runtime errors (null, bounds, division by zero, bad cast, OOM, stack overflow) jump to an
  out-of-line stub that calls `jit_raise(ctx, kind, const Instr*, ...)`. It formats **exactly the
  interpreter's message and `at fn (block 'label')` trace**, built from the Task frames (all still
  pushed), and sets `ctx->pending`.
- After each call and each fallible helper, JIT code tests `ctx->pending` and, if it is set, jumps to
  the function's unwind path (epilogue: pop Frame, restore registers, `ret`). The C++ entry
  point sees `pending`, resets `frame_count`/`slot_top` to their entry values and returns
  `std::unexpected(msg)` or the exit code. No `longjmp`, no C++ exceptions through JIT frames.
- Native stack: one JIT activation uses a few dozen bytes of machine stack, so
  `max_frames = 100'000` fits in the default 8 MiB main stack. A separate native stack per Task
  comes with green threads.

### Integration

- `Interpreter` stays the VM facade (heap, natives, globals, Task), and gains an execution mode:
  `ExecMode::{Interp, Jit}`, chosen in the constructor (`VmOptions`), and read from the environment
  variable `KIT_JIT=0|1` the same way `KIT_GC_STRESS` is. The CLI gets `--jit`/`--no-jit`, and built
  executables honour `KIT_JIT`.
- `Interpreter::call(idx, args)` with `Jit`: write the args into a fresh window and call the
  entry trampoline. The interpreter loop is unchanged and stays the reference semantics.
- Debugging: `KIT_JIT_DUMP=<fn name|*>` prints the generated assembly through the asmjit Logger.

### Testing

- `tests/test_jit.cpp`: targeted tests per op family, including edge cases (i32 wrap, `INT_MIN / -1`,
  shift masking, f64→int saturation and NaN, u8 truncation), errors and traces, GC during
  deep recursion with refs in many frames, and `Process.exit`.
- Twins: `kit_tests_jit` and `kit_tests_jit_gc_stress` (the whole unit suite with `KIT_JIT=1`), plus
  `_jit` twins of the example/ctest programs. Then `self_host_bootstrap` under the JIT, and the
  kitc parity suite with kitc itself running JIT-compiled.
- Both the Debug build and `build-asan` stay green. JIT code is not instrumented, but the helpers
  and the heap poisoning are.

## Phases

1. **[ ] P1 — Task stacks + JIT v1 (correctness).** Fixed-capacity Task stacks (and the interpreter
   moved onto them). `src/jit/` with every opcode supported: arithmetic, compare, convert, control
   flow, direct calls inline, heap ops inline or through helpers, virt/iface/extern calls through
   helpers, errors and traces identical to the interpreter. Eager compilation of the whole module
   through the code table. `KIT_JIT`, `--jit`, `test_jit.cpp`, the `*_jit` ctest twins. Default stays
   the interpreter.
2. **[ ] P2 — Performance.** Inline fast paths: bump-pointer allocation (inline `top`/`limit` with
   a helper slow path), vtable dispatch, the frame push, cheap constants/moves, `br` fused with
   the preceding compare when the compare's `dst` is used only by the branch (still stored to its
   slot). Lazy per-function compilation via a compile stub. Measure kitc self-compile in `build-rel`
   and profile with `perf`. Target < 0.3 s.
3. **[ ] P3 — JIT by default.** Flip the default to `Jit` (`KIT_JIT=0` / `--no-jit` forces the
   interpreter). Keep an interpreter twin of the unit suite, update README/roadmap, `docs/ir.md`
   and this doc. With kitc fast, the C++ front-end removal (CLAUDE.md) can follow as separate work.

Later (not in this plan): register caching across instructions, safepoint polls for green
threads, a native stack per Task, profiling counters at `!site`, and the optimizing tier.
