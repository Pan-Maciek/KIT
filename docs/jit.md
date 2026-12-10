# Baseline JIT: design and plan

Status: **phase J1 done** (2026-12-10; off by default, `--jit` / `KIT_JIT=1`). Resumed after IR v2 P2b ([ir-v2.md](ir-v2.md)). The
JIT consumes the interpreter's **quickened per-instantiation bodies** (`FnBody`, ir-v2.md D1), so it
never sees `.t` ops. The Design and Phases sections below were rewritten for IR v2 and the tiering
decisions; the old P1–P3 plan (eager whole-module compilation, a pending-error flag tested after
every call) is replaced by J1–J3.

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
- **Error model:** how error values are represented is undecided (design.md §7). The leaning for
  exceptions is **zero-cost unwinding on the happy path**: compiled code then needs unwind metadata
  (protected ranges or handler edges mapped to machine-code ranges), serializable for precompiled
  images too. The "pending flag after every call" unwinding in the P1 sketch below does not fit
  that; revisit it once the error model is settled.
- The baseline tier itself speculates little. These mechanisms are built with it (counters, mixed
  mode, OSR, a deopt path, the code table as the single switch point) so the optimizing tier can use
  them unchanged.


The baseline JIT is roadmap item 6: template code generated with asmjit, one stack slot per
IR register. Its first job is to make the self-hosted compiler fast enough to replace the
C++ front end. Baseline (Release, `build-rel`): kitc compiling itself takes **1.24–1.29 s** in the
interpreter (generic IR since P2b), compared with 0.08 s for the C++ front end. **Target: under 0.3 s.**

## Design

### What gets compiled: one `FnBody` at a time

The unit of compilation is an `FnBody`: one (function, erased instantiation), with its
quickened code (`.t` ops already concrete, `eq.t`/`hash.t` turned into concrete ops or
`$eq.hook`/`$hash.hook` calls), its resolved side tables (field offsets, MethodTables, globals) and
its own RefMap. Generic code is therefore compiled once per instantiation, exactly as the
interpreter quickens it. The JIT never re-derives types: everything it needs is in the `FnBody`.

### Shape: one JIT frame = one interpreter frame

A compiled activation uses the **same `Task::Frame` record and the same slot window** as an
interpreted one:

- IR register `%i` lives at `regs[i]` (`regs = slots + frame.base`), 8 bytes, with the canonical
  slot encoding of `vm/value.h` (i32 zero-extended, bool 0/1, f64 bits, ref bits).
- Compiled code pushes a complete `Task::Frame {fn, pc, base, ret_dst, ref_map, body}` in its
  prologue and pops it in its epilogue. `ret_dst` is unused by compiled frames (the result is
  returned in `rax`). The GC, stack traces, mixed mode and later deoptimization therefore see
  one frame format. `Frame::pc` of a compiled frame is exact at every call (the return pc,
  `&instr + 1`, as in the interpreter) and at every error site; elsewhere it is stale, which is
  fine because nothing reads it there. Deopt metadata for baseline code is just this pc: all
  values are already in the slots.
- **No values live in machine registers across IR instructions.** Every template loads its
  operands from slots and stores its result to a slot. Every safepoint (allocation, calls) is
  therefore GC-safe without a stack map: a moving collection rewrites the slots, and the next
  instruction reloads them. Register caching is a phase-J2+ optimization, limited to stretches
  without a safepoint.
- This is also the frame layout the future template interpreter (design.md "Tier 0 is a template
  interpreter") uses, so the two tiers can share op templates and switch at a block boundary.

### Prerequisite: Task stacks never move

`Task::slots` and `Task::frames` were `std::vector`s; compiled code holds raw pointers into them.
They become fixed-capacity regions reserved once with `mmap(MAP_NORESERVE)` (committed lazily
by the OS) that never move: 512 MiB of slots (64 Mi registers) and 1 Mi frames. `frame_count` is the
frame stack top; the slot top is derived (`free_slot()`: the end of the top frame's window), so
compiled code maintains only `frame_count`. A new window is zeroed when its frame is pushed
(registers start zeroed, and the GC must never see garbage in a ref slot). The interpreter moved
onto the same structures. `frame_limit` (from `Interpreter::max_frames`, clamped to the capacity)
bounds the depth; running out of slots is reported as the same stack overflow. Byrefs (IR v2 P4)
rely on the same property.

### Code generation

- `asmjit::x86::Assembler` (not `Compiler`): pure templates with fixed registers, compiled
  quickly and predictably. One `asmjit::JitRuntime` per `Interpreter`. x86-64 SysV only for now.
- `src/jit/` (`jit.h`; `jit.cpp`: stubs, code generation and the runtime helpers, which are static
  members of `JitImpl`, the friend of `Interpreter`), in `kitcore`. `Interpreter` stays the VM
  facade and owns an optional `Jit`.
- **Fixed registers** (all callee-saved in SysV, so C++ helpers preserve them):
  `rbx` = `regs` of the current frame, `r12` = `JitContext*`, `r13` = the `Task*`,
  `r14` = the code table, `r15` = the current `Task::Frame*`. Scratch: `rax rcx rdx rsi rdi r8-r11`,
  `xmm0-xmm1`.
- **Internal calling convention.** A compiled body is entered with `rbx` = its window (arguments
  already in `regs[0..num_params)`) and the fixed registers set; it returns its result in `rax` and
  leaves `rbx` unchanged. Its prologue `push r15` (which also aligns the stack), checks the frame
  limit and the slot capacity, pushes the Frame (`r15` = its record) and zeroes
  `regs[num_params..nregs)`; the epilogue decrements `frame_count`, `pop r15`, `ret`. One activation
  costs 16 bytes of native stack, so the default 100 000 frames need 1.6 MB.
- **Calls** (`call`, `call.virt`, `call.iface`, the quickened `$eq.hook`/`$hash.hook`): copy the
  arguments into the callee window (`regs + nregs(caller)`), store the return pc into the caller's
  `Frame::pc`, `lea rbx, [rbx + nregs*8]`, `mov eax, body_id`, `call [r14 + body_id*8]`,
  `lea rbx, [rbx - nregs*8]`, store `rax` to `dst`. No check after the call (see Errors).
  Direct targets are resolved when the caller is compiled (a resolution error becomes a raise at
  that instruction, so it still only fails when executed). `call.virt`/`call.iface` check the
  receiver for null inline and get the body id from a helper (`h_dispatch`, using the same
  per-MethodTable-slot cache as the interpreter); J2 inlines the vtable load.
- **Code table = the single switch point.** Every `FnBody` gets a dense id when it is created and
  one entry in the code table (a fixed `mmap`ed array of code pointers, never moved, base in
  `r14`). An entry points either at compiled code or at the shared **slow-call stub**: it passes
  `eax` (the body id) and `rbx` to `h_slow_call`, which runs extern bodies (natives), counts the
  call and compiles the body when it crosses the threshold (then tail-jumps into the new code), or
  runs the body in the interpreter on the frame window the caller prepared. Tier-up, and later
  invalidation, OSR exits and precompiled code, are just table writes.
- **Counters.** Each `FnBody` has a call counter, bumped by every interpreted entry (host
  `call()`, interpreter calls and hooks, the slow-call stub). When it exceeds `KIT_JIT_THRESHOLD`
  (default 100; `0` compiles on the first call) the body is compiled; a body that cannot be
  compiled stays interpreted. Back-edge counters and OSR at loop headers come with J2/J3 (the
  interpreter already has the frame the compiled code needs).
- **Heap ops.** `new`, `array.new.*`, `is.type`/`cast`, `rem.f64`, saturating `f64`→int slow paths and
  the print intrinsics call C++ helpers; field, array, string-length and global accesses are inline,
  with null and bounds checks that branch to out-of-line error stubs. Every inline heap ref load and
  store goes through `emit_load_barrier()` / `emit_store_barrier()`: they emit nothing while the GC's
  barriers are no-ops, so the ZGC-style collector (design.md §4) has exactly two places to change.
- **Relocatability.** Accesses to the code table, globals and the Task go through the fixed
  registers / `JitContext`, so they are position-independent. Still baked as absolute 64-bit
  immediates (each emitted by one function, `emit_runtime_ptr()`, so a precompiled image can record
  them as fixups later): the Frame's `fn`/`ref_map`/`body` and `pc` values (`Instr*`), string literal
  objects, MethodTables passed to helpers, and helper addresses. Body ids are assigned in creation
  order, which a precompiled image will have to make deterministic.

### Errors and unwinding (chosen for J1)

The error model of the language is undecided; today a runtime error is fatal to the top-level
call and returns a message with a kit stack trace. The JIT keeps that **byte-identical** to the
interpreter and has **zero cost on the happy path**: no pending flag, no check after calls.

- **Escape points.** Compiled code is only ever entered through the C++ **entry trampoline**
  (`Jit::enter`, asm generated at startup). It saves the callee-saved registers, records the native
  `rsp`, and pushes an `EntryRecord {prev, saved rsp, frame_count at entry}` on the `JitContext`.
  Entries nest: host `call()` → compiled code → slow-call stub → interpreter → compiled code ...
  Each entry trampoline is an escape point; the innermost one is `ctx->entry`.
- **Raising.** Each error site in compiled code (null, bounds, division by zero, bad cast, negative
  length, OOM, stack overflow, unresolvable call) jumps to an out-of-line stub that calls
  the raise helper `h_raise(ctx, kind, instr)`. It sets the top frame's `pc` to the faulting instruction, reads the
  operands it needs from the frame's slots (index and length, the object of a failed cast), formats
  **exactly the interpreter's message** and the `at fn (block 'label')` lines for the frames
  above the innermost entry, resets `frame_count` to the entry's value, then restores the saved
  `rsp` and returns the error through the entry trampoline (like `longjmp`; under ASan it first
  calls `__asan_handle_no_return`). The only C++ frame skipped is `h_raise` itself, which holds no
  objects with destructors at that point.
- **No C++ frames are jumped over.** C++ code that runs between two compiled regions — the
  interpreter, natives, `h_slow_call` — never gets unwound by a jump: an error inside it returns
  normally to the slow-call stub as a status (the message in `JitImpl::pending`), and the stub (asm)
  calls `h_raise` with kind "pending", which appends the compiled frames' trace and unwinds as
  above. In the other direction, when the interpreter calls compiled code, `Jit::enter` returns
  `std::expected`, and the interpreter's own `fail()` appends its frames. The message is thus assembled layer by layer in stack order, which
  is exactly the interpreter's trace.
- **`Process.exit`** (`kit.rt.exit`) is a native: it sets the exit code, and the slow-call stub
  raises a message-less "exit" through the same path; every layer unwinds to its entry and the
  host `call()` returns as the interpreter does. The signal is explicit (`Jit::enter` returns
  `nullopt`; a nested `execute()` sets `Interpreter::exiting_`), not the sticky exit code, so an
  Interpreter called again after an exit behaves exactly like the interpreter.
- When the error model is decided (exceptions with zero-cost unwinding are the leaning), the raise
  path becomes the unwinder: compiled code then needs per-call-site unwind info (handler ranges),
  which this design does not preclude because nothing on the happy path depends on it.

### Integration

- `Interpreter(module, heap_options, jit_options)`; `JitOptions{enabled, threshold, dump}` default
  from the environment: `KIT_JIT=0|1` (default 0 in J1), `KIT_JIT_THRESHOLD=<n>`,
  `KIT_JIT_DUMP=<fn name|*>` (prints the asmjit listing of each compiled body to stderr). The CLI
  gets `--jit`/`--no-jit`; built executables and the kitc front end honour the environment.
- The C++ `switch` interpreter stays the reference semantics.

### Testing

- `tests/test_jit.cpp`: targeted tests per op family and edge cases (i32 wrap, `INT_MIN / -1`, shift
  masking, f64→int saturation and NaN, u8 truncation), generics with several instantiations,
  virtual/interface/hook calls, errors and traces compared with the interpreter, GC during deep
  recursion with refs in many frames, `Process.exit`, and interpreter↔JIT nesting in both
  directions with errors crossing each boundary.
- ctest twins with `KIT_JIT=1 KIT_JIT_THRESHOLD=0`: the unit suite (`kit_tests_jit`), the unit suite
  under GC stress (`kit_tests_jit_gc_stress`), the example programs (`*_jit`) and
  `self_host_bootstrap_jit`. Both the Debug build and `build-asan` stay green. JIT code is not
  instrumented, but the helpers, the runtime and the heap poisoning are.

## Phases

1. **[x] J1 — Correctness.** Non-moving Task stacks (interpreter moved onto them). `src/jit/`:
   every quickened op compiled (helpers for the rare or complex ones), code table and slow-call
   stub, mixed mode in both directions, call-count threshold, the error path above, `KIT_JIT`,
   `KIT_JIT_THRESHOLD`, `KIT_JIT_DUMP`, `--jit`/`--no-jit`, `test_jit.cpp` and the twins. Default stays
   the interpreter. Done; notes:
   - **kitc self-compile (Release):** interpreter 1.23–1.30 s (unchanged by the new Task stacks);
     JIT 0.35 s with threshold 0 or 10, 0.36 s at 100, 0.44 s at 1000. The default threshold is
     therefore 100. In the Debug build, `self_host_bootstrap` drops from ~36 s to ~4.5 s and the kitc
     parity suite from ~110 s to ~27 s.
   - Every body compiles (no fallbacks so far); `JitStats` counts compiled and failed bodies.
   - **Known gaps.** No native-stack check: compiled frames cost 16 bytes each, but every
     interpreted activation *between* compiled ones (a cold function inside a hot recursion) costs
     a C++ `execute()` plus a trampoline frame. That depth is bounded by the threshold per cold
     function, but a pathological case can overflow the native stack (SIGSEGV) instead of
     reporting "stack overflow". Absolute addresses are baked as listed under "Relocatability".
     The frame push stores all six `Frame` fields and zeroes every register; `call.virt`/`call.iface`,
     `new`, `array.new`, `is.type`/`cast` always call helpers. x86-64 SysV only.
2. **[ ] J2 — Performance.** Inline fast paths: bump-pointer allocation (inline `top`/`limit`, helper
   slow path), vtable/itable dispatch, a cheaper frame push (fewer stored fields), zeroing only ref
   registers once definite assignment is complete, `br` fused with the preceding compare, register
   caching within safepoint-free stretches, back-edge counters and OSR at loop headers, tuning the
   threshold. Profile kitc with `perf`. Target < 0.3 s.
3. **[ ] J3 — JIT by default.** Flip the default (`KIT_JIT=0` / `--no-jit` force the interpreter),
   keep interpreter twins of the unit suite, update README/roadmap and ir.md. Then the C++ front
   end can be removed (CLAUDE.md), and the template interpreter (design.md) can reuse the templates.

Later (not in this plan): safepoint polls for green threads and a native stack per Task,
profiling at `!site`, speculation with deopt and invalidation, the optimizing tier, precompiled
code in built executables.
