# JIT: tiers and design

Status: shipped. The baseline JIT is the only way code runs (no interpreter). Tiers 0-3, deoptimization,
inlining, in-memory SSA and precompiled code are in place. The target-neutral boundary and porting
contract are in [jit-porting.md](jit-porting.md). Open work is at the end of this page.

Every body is compiled on its first call, or precompiled by `kit build`. The JIT consumes the VM's
**quickened per-instantiation bodies** (`FnBody`), so it never sees `.t` ops. The code map is
[src/jit/README.md](../../src/jit/README.md). The optimization catalog (done and planned) is
[jit-optimizations.md](jit-optimizations.md).

## Tiering and speculation

- **Three tiers, no interpreter.** **T0** is the template compiler with call and loop counters.
  **T1** is T0 plus profiling at `!site`s. **T2** is the optimizing tier, built as two code tiers:
  tier 2 (template code without counters or profiling, the resume point of failed guards) and tier 3
  (guards, bets, inlining and SSA). T0 and T1 do not speculate.
- **Tier-up** is driven by per-function **call counters** and **loop back-edge counters** (thresholds
  in [Integration](#integration)). A running activation in a hot loop moves to newer code through
  **on-stack replacement (OSR)** at the loop header.
- **Mixed mode.** The code table entry of an uncompiled function points at a stub that compiles it.
  All tiers are called through the same table. They share one frame and slot layout, so switching
  tiers at a block boundary (OSR in, deopt out) needs only a jump.
- **Speculation.** Compiled code may rely on assumptions (a dominant receiver class, an untaken
  branch, a non-null value, a type argument), each behind a guard. On a failed guard the code
  **deoptimizes**: it resumes the baseline code at that instruction, in the same frame. At a guard
  every IR value is already in its slot.
- **Invalidation.** A code version records its assumptions. When one fails often (a per-site deopt
  counter) or a dependency breaks, the code is invalidated: the table goes back to T1, which profiles
  again, and the function is recompiled later under different assumptions. Activations already
  running the invalidated code keep it, and each of its guards still checks its own assumption.
- **Built executables** start with precompiled, prelinked code (see [design.md](../design/design.md)).
  Code generation therefore emits relocatable code into an image section, and deopt metadata and
  assumptions are serializable.
- **Error model.** Fallible bodies return their result and an error flag in `rdx` (see
  [Error values](#error-values)). Faults are fatal to the top-level call. `throw` and handlers
  unwind through compiled frames (see [Exceptions](#exceptions)).

## What gets compiled

The unit of compilation is an `FnBody`: one (function, exact instantiation), with its quickened code
(`call.t` already turned into concrete ops, or `$eq.virt`/`$hash.virt` calls), its resolved side tables
(field offsets, MethodTables, globals) and its own RefMap. Generic code is therefore compiled once per
instantiation, as the VM quickens it. The JIT never re-derives types. [Shared generic code](#shared-generic-code)
lets instantiations run one copy of the machine code.

## Shape: one activation = one `Task::Frame`

A compiled activation has a `Task::Frame` record and a window of the Task's slot stack:

- IR register `%i` lives at `regs[i]` (`regs = slots + frame.base`), 8 bytes, in the canonical slot
  encoding of `vm/value.h` (i32 zero-extended, bool 0/1, f64 bits, ref bits).
- A compiled body pushes a 32-byte `Task::Frame {body, site, regs, pool}` (`FrameBody` is the `{fn, ref_map}`
  prefix of `FnBody`) in its prologue and pops it in its epilogue (the result is in `rax`). Acyclic
  leaf functions with no safepoints and no C++ helper calls (`leaf_no_frame`) skip the frame on the
  hot path and build it lazily in out-of-line fault stubs. The GC, stack traces and deoptimization
  therefore see one frame format.
- `Frame::site` numbers the instruction an activation is at: 1 + its index among all the instructions of its
  body, in block order (`FnBody::site_of`, `locate`). 0 is none. It is exact at every call and every error
  site. Elsewhere it is stale, which is fine, because nothing reads it there. Being a number, it is a plain
  immediate in the code. All values are flushed to slots before every safepoint or block exit.
- **Intra-block GP register cache.** Within safepoint-free stretches of a block, up to six caller-saved
  registers (`r8, r9, r10, rsi, rdi, r11`) cache live IR values and track `non_null` facts. Every
  safepoint and C++ helper call flushes dirty registers to their slots first, so the GC needs no stack
  maps.
- T1, T2 and T3 use this frame layout too.

### Task stacks never move

`Task::slots` and `Task::frames` are fixed-capacity regions reserved once with
`mmap(MAP_NORESERVE)` (committed lazily by the OS), so compiled code can hold raw pointers into them.
`frame_top` (`Task::Frame*`, one past the top frame) is the only frame-stack pointer compiled code
maintains; the slot top is derived from it. `frame_end` bounds the depth; running out of slots is the
same stack overflow error.

The prologue zeroes only the local registers that may be read before being written (forward
definite-assignment analysis), plus all local ref slots when the body has a safepoint. Byrefs rely on
the same property.

## Code generation

- **Tier 0 is made by the Kit JIT** (`jit/core`, [below](#who-makes-tier-0-code)). `kit build` precompiles with it
  too. The C++ templates make tiers 1 to 3, and tier 0 with `KIT_JIT_KIT=0` or for a body named by
  `KIT_JIT_DUMP`. `KIT_AOT_OPT=1` makes `kit build` optimize bodies with loops:
  [SSA form](../design/kit-jit-frames.md#ssa-form) and [registers across blocks](../design/kit-jit-frames.md#registers-across-blocks). They use `asmjit::x86::Assembler` (not `Compiler`): pure templates with fixed registers, owned by
  the x86-64 `jit_backend::Backend`. x86-64 SysV only. The portable lifecycle receives only bytes, relocations, pool
  slots and block/resume offsets from the backend ([jit-porting.md](jit-porting.md)).
- **Stubs and executable memory** need neither code generator. The entry, unwind, slow-call and resume stubs, and
  the code that calls C functions, `exit` and natives with a direct form, are assembly
  ([stubs_sysv_x64.S](../../src/jit/os_cpu/sysv_x64/stubs_sysv_x64.S)); a code table entry of an external function is
  a few bytes that enter one of them with what to call. Code is copied into memory of the Vm's own
  ([code_memory.h](../../src/jit/share/code_memory.h)), whose pages are never writable and executable at once.
  `KIT_NO_ASMJIT=1` makes any call of the C++ code generator fatal.
- **Fixed registers** (all callee-saved in SysV, so C++ helpers preserve them): `rbx` = `regs` of the
  current frame, `r12` = `JitContext*`, `r13` = the `Task*`, `r14` = the code table, `r15` = the
  current `Task::Frame*`. Intra-block cache: `r8-r11, rsi, rdi`; scratch: `rax, rcx, rdx, xmm0-xmm1`.
- **Internal calling convention.** A compiled body is entered with `rbx` = its window (arguments in
  `regs[0..num_params)`), the fixed registers set, and its ID in `eax`. It returns its result in `rax`
  and leaves `rbx` unchanged. A non-leaf prologue pushes `r15` (which also aligns the stack), advances
  `r15` by 32 bytes, checks `frame_end` and `slots_end`, stores `Task::frame_top`, `Frame::body` and
  `Frame::regs`, and zeroes its selective set. The epilogue restores `frame_top = r15`, pops `r15`
  and returns. A `leaf_no_frame` body only checks the limits and returns directly. One activation
  costs 16 bytes of native stack (8 for `leaf_no_frame`).
- **Calls** (`call`, `call.iface`, `$eq.virt`/`$hash.virt`, after their identity and null checks)
  copy the arguments into the callee window (`regs + nregs(caller)`), flush live cached registers,
  store the call's site in the caller's `Frame::site`, shift `rbx` up, `call [r14 + body_id*8]`, shift
  `rbx` back and return `rax`. There is no check after a call (see [Errors and unwinding](#errors-and-unwinding)).
  Direct targets are resolved when the caller is compiled. A resolution error becomes a raise at that
  instruction, so it still fails only when executed.
- **Runtime helpers** are called through a table in the context, `call [r12 + n]` (`JitContext::helpers`).
- **Interface dispatch.** `call.iface` null-checks the receiver (eliding it when `non_null` holds),
  reads the MethodTable's hot prefix ([memory.md §4](memory.md#4-method-tables-type-metadata)) and
  indexes the `u32` array at `dispatch_ids_off` by the slot's **color** (`CallInfo::color`, set by the
  linker: no class implements two interface slots of one color). That is one indexed load. An
  interface a class lists twice has no color, so its calls scan `itables_fast` (`{iface_off, body_ids_off}`)
  for the interface's `mt_off`. A cache miss (`kNoBodyId`) jumps out of line to `h_dispatch`.
  A trait accessor that every implementor backs with a field at one offset is compiled as that field's
  load or store (`JitOptions::uniform_fields`).
- **Generic virtual methods** have a body per receiver class *and* method type arguments. The `Vm`
  numbers each (declared method, closed type arguments) pair some body calls (`FnBody::call_gvm`).
  `call.iface` indexes the receiver's `gvm_ids` by that number after a bounds check. The number is a
  pool value, so calling code is still shared.
- **Code table = the single switch point.** Every `FnBody` gets a dense id and one entry in the code
  table (a fixed `mmap`ed array of code pointers, base in `r14`). An entry points at compiled code or at
  the shared **slow-call stub**. The stub passes `eax` and `rbx` to `h_slow_call`, which runs extern
  bodies (natives) or compiles the body on its first call and tail-jumps into it. Tier-up, invalidation
  and precompiled code are all table writes.

### Tiers, counters and OSR

One body goes through three code versions, each installed in the code table:

- **Tier 0**: the templates, with a call counter in the prologue and a counter of loop-header entries
  in `FnBody::counters[0]`. Compared with `JitContext::tier_calls` / `tier_loops`. This is what
  `kit build` precompiles and what a first call compiles.
- **Tier 1**: T0 plus profiling (below), with its own counters `counters[1]` and thresholds
  `t1_calls` / `t1_loops`, counted from its start.
- **Tier 2**: the templates without counters or profiling. It is the baseline that failed guards resume in.
  Tier 3 code is built alongside it (see deoptimization).

Reaching a threshold calls `h_hot(body, block, from)`, which compiles the next tier once and returns,
for a loop header, the address of the same block in the newest code. The old code jumps there (**OSR**).
Both versions have the same frame, slots and native stack, and the header has every value in its
slot (a loop header never inherits the register cache), so no frame conversion is needed. Activations
in older code just finish there. `leaf_no_frame` bodies count and profile nothing.

### T1: profiling

`Profile` (`src/vm/profile.h`) holds, per body, a taken/total count for every block that ends in a
`br`, and for every `call.iface` the first four receiver MethodTables with counts plus a count of the
rest. T1 code updates them in place. Entries are indexed by block and by `Function::calls` index, not by
`!site` id (not every instruction has one; the site id names the same call across builds when a profile
is saved). Nulls are not recorded yet: null checks raise, so only type tests (`is.type`, `cast`) would
have something to learn.

### Deoptimization and tier 3

When T1 reaches its thresholds the body is **promoted** (`JitImpl::promote`). `plan_bets` reads the
profile and picks **bets**, each a `DeoptPoint` (`src/vm/vm.h`):

- *receiver*: a `call.iface` seen at least `bet_samples` times (default 500) with one class and nothing
  else. Tier 3 compares the receiver's `mt_off` with that class's and calls the resolved method directly.
- *branch*: a `br` that went the same way every time (at least `bet_samples` runs). Tier 3 tests the
  condition, and taking the other edge is the failure. The common edge is a plain jump or fall-through.

With no bets, or after `max_deopts` (3) failed bets on the body, promotion yields plain tier 2 code.
Otherwise it builds two versions from the same plan: **tier 2 with entry points** (baseline code, plus
for each bet a copy of the code that follows it) and **tier 3**, and installs tier 3. A failing guard
jumps to a stub that calls `h_deopt`, which returns the baseline entry point for that bet. This works
because both versions keep every IR value in its slot at a guard and use the same frame and native
stack. Baseline code with entry points does not inherit registers across single-predecessor edges, which
costs a little speed.

`JitImpl::deopt` counts the failure and records it in `FnBody::no_bets`, so later plans skip that site.
If the failing version is the installed one, it is **invalidated**: tier 1 is installed again with its
counters reset and profile cleared. Activations already in tier 3 keep running (every assumption is
guarded, and entry point ids are never reused). Loop headers of tier 3 code are OSR targets like those of
tier 1. A counted loop seen only running bets typically deopts at its first exit.

### Inlining

Tier 2 and 3 code of a body with small direct callees runs as a **view**. `inline_calls`
(`src/jit/inliner.cpp`) copies the body's `Function` in memory and merges each callee into it. The
stored IR and the image are unchanged, and the view goes through the same `BodyCompiler`. Per inlined
`call`:

- the callee's registers are appended to the caller's, and its side tables (calls, members, globals,
  type ops, strings) are appended and renumbered;
- arguments are moved into the callee's parameters, and registers that some path reads before writing
  are set to `default` (a fresh activation has them zero);
- the callee's blocks are appended, and each `ret` becomes a move into the call's destination plus a jump
  to a new block holding the rest of the caller's block. `Inlined::where` maps an old (block, instruction)
  to its place in the view, which is how bets move over.

Eligible: direct calls without captures, not externs, recursion, wide bodies or handlers. Limits:
`inline_max_instrs` (40) per callee, `inline_max_total` (200) per body.

- **Generics.** The merged view keeps the caller's instantiation. Calls and closures copied from the
  callee have their type arguments substituted in the callee's scope. `JitStats::generic_inlines`
  counts merged generic call sites.
- **Nesting.** A view of a body without loops is inlined again, up to three more rounds
  (`kMaxRounds` in `lifecycle.cpp`), each followed by SSA. A view of an earlier round keeps its scopes: `InlineScope::parent` links each
  inlined call to the scope it sits in.
- **Frames.** The view is a `FnBody` of its own (`FnBody::origin` is the body it came from; the origin
  owns its views). Its frames carry it, so the GC's `RefMap` and `free_slot()` cover the callee's
  registers. A running tier 1 activation entering at a loop header (OSR) becomes a view activation.
- **Stack traces.** `block_scope` marks the view's blocks that came from a callee. A trace lists the
  callee, then its caller at the call's [source position](ir.md#source-positions), as unoptimized code does.
- **Deopt.** A failed bet resumes in the tier 2 baseline built from the same view, in the same frame.
  Bets are planned on the origin's profile only. A `call.iface` or `br` inside an inlined callee is not
  bet on. State (`deopts`, counters, `no_bets`) stays on the origin.
- **Functions with handlers** take part in no inlining as caller or callee, except that a function
  that only throws may be inlined.

### SSA

The stored IR stays non-SSA. Tier 2 and 3 code can be made from an SSA form built in memory
(`src/jit/ssa.cpp`):

- `build_ssa` computes dominators, dominance frontiers and the liveness of IR registers, and places phis
  only where a register is live (pruned SSA). A register read before it is written is a `Zero` value of
  the entry; parameters are `Param` values. A body whose entry block is a branch target is not converted.
  `verify_ssa` checks single definitions, dominance and phi arities; `print_ssa` is for debugging.
- `optimize_ssa` and `fold_constants` run the passes listed in [jit-optimizations.md](jit-optimizations.md).
  Removed instructions are only marked `dead`, so bet positions stay valid.
- `ssa_view` lowers the result back to IR: one register per value, with phis turned into parallel copies
  at the end of each predecessor, and critical edges split. The result is a view like the inliner's, so
  deopt resumes in the baseline built from the same view.
- Flags that exist only on views (`kNonNull`, `kInBounds` in `Instr::flags`) are set by `elide_checks`;
  images reject them.
- **OSR into SSA views.** `build_ssa` records, per loop header, the value each live-in register has on
  entry (`SsaBlock::osr_in`). `ssa_view` turns these into `FnBody::osr_map[header]`, pairs of (view
  register, origin register). `hot()` copies the origin's frame, zeroes the view's registers and writes
  the pairs, so a running T0/T1 activation moves into SSA code.
- SSA is on by default. `JitOptions::ssa = false` (`KIT_SSA=0`) turns it off and is the oracle the tests
  compare with.

### Loop registers

Tier 2/3 code keeps frequently used integers and read-only reference inputs of an innermost loop
in registers across blocks. `find_regions` requires one entry and no safepoints. Reference loads,
stores, identity comparisons, null constants, moves and null assertions can stay in the loop.
The inline store barrier marks cards using a scratch register. A call on a path that exits the loop (such as a
list bounds error) does not prevent pinning. Calls on a path back to the header do. With
`KIT_LOG=jit`, a rejected candidate reports the blocking instruction or structural reason.
Up to three inputs live at the header and used at least twice take `r8`, `r9`, `r10`.

- **Exits.** Written pins are flushed on exits and deoptimization. In bodies with handlers they
  are stored after each definition so faults can leave from the middle of a block.
- **Entry.** The header label loads the registers, then an `inner_` label that the loop's back edges
  jump to, so an iteration does not reload. OSR enters at the header label.
- The header is 16-byte aligned, because the back edge lands there on every iteration.
- Off with `JitOptions::pin_loops = false` (`KIT_PIN=0`). Not used in tier 2 code with entry points.
- Still excluded are mutable reference pins, `f64` and loops with calls on the back-edge path.

### Constant arithmetic and heap operations

- `div` / `rem` by an immediate never run `idiv`: a power of two is a shift (signed: with the sign fix-up),
  anything else a multiply by a magic number (Hacker's Delight for signed, Granlund-Montgomery for
  unsigned), and the remainder is `x - q*d`. Divisors 0, 1, -1 and the most negative value take the
  generic path. `mul` by 2^k is `shl`; `add` and `sub` into a different register use `lea`.
- Small `new` (`<= 128 B`) and `array.new.*` (`<= 2048 B`, bypassed under `--gc-stress`) bump-allocate
  inline against `Heap::AllocState` and zero-initialize inline. They call `h_new` / `h_new_array` only
  on overflow or for oversized objects.
- `is.type` / `cast` are inline: one comparison of the header's 32-bit `mt_off` for arrays and every
  concrete class (classes are final), and an `itables_fast` scan for interfaces.
- A conditional `br` fuses with a preceding GP comparison, `is.type` or `not` when its condition is dead
  or unused after the branch. Tier 3 integer guards use the comparison flags to jump to the deopt stub.
- Out-of-line stubs for bounds, negative-length and cast failures flush their operands to slots and call
  `h_raise`. `rem.f64`, `hash.f64`, saturating `f64`→int slow paths and print intrinsics call C++ helpers.
- Every inline heap reference load and store goes through `emit_load_barrier()` / `emit_store_barrier()`.
  The load barrier emits nothing; the store barrier marks the card of an old-generation slot
  ([memory.md §5](memory.md#5-gc-v2-generational-parallel-stop-the-world)).

### Position independence

The code table, globals, runtime helpers and the Task are reached through fixed registers or `JitContext`, a
frame's site is a number, and body ids are 32-bit immediates. What is left of the running process (addresses of
MethodTables, literals and immortal instances, type offsets) comes from `emit_runtime_ptr()`, named by a
`ValueKind`. Code made at run time by the C++ JIT holds it as an immediate. Precompiled code and the Kit JIT's
load it from a table next to the code, `mov reg, [rip + n]`, so the code is the same at any address.

## Immortal instances

`const.obj` / `const.entries` ([ir.md](ir.md#immortal-classes)) are an address
(`ValueKind::ImmortalInstance` / `ImmortalEntries`). The storage exists before any code is made or loaded
([memory.md](memory.md)).

- **Lazy initialization.** Unless the class is ready when the code is compiled, the access first tests
  `JitContext::immortal_ready[class] == 1`. Out of line, `h_immortal_init` asks `Vm::prepare_immortal`,
  which runs the initializer and marks the class ready. The states are 0 (not run), 1 (ready) and
  2 (running; asking again is a cycle). `JitImpl::initializing` records the frame of each running
  initializer, and every place that cuts frames (`prepare_raise`, `prepare_throw`, `prepare_fault`) calls
  `abandon_inits`, which resets the classes of the cut initializers to 0.
- **Type tests.** `is.type` / `cast` to a singleton compare the reference with the instance's address:
  no load, no initialization. `is.type` has no null test; `cast` still lets null through.
- **Tier 2 and 3.** A `call.iface` on a final non-generic receiver type, or on an SSA value from `new` or
  `const.obj` (also through moves), calls the known implementation directly after the null check. For a
  non-generic trait with one concrete non-generic implementor, calls on trait parameters resolve too.
  This excludes `Any`, which arrays and closures implement implicitly. Shared code reads the body id
  from the pool (`ExactCalleeId`). SSA treats `const.obj` / `const.entries` of a ready class as pure and
  folds `eq.ref` / `ne.ref` on them.

## Who makes tier 0 code

The Kit JIT is `jit/host` over `jit/core` and `jit/asm-x64`
([how it compiles](../design/kit-jit-frames.md), with its [register cache](../design/kit-jit-frames.md#registers), [the boundary](jit-porting.md#the-kit-jit-so-far)). It is code of
the Kit runtime, so it comes precompiled:

- **The runtime carries it.** A *JIT segment* is its prelinked image, appended to `kitrt` before any program image
  ([image.md](image.md#2-self-contained-executables)). `build/kitrt-jit` is `kitrt` with one; `kit` is made from it, and every
  executable `kit build` makes copies it from `kit`. So it adds its size (about 1.3 MB) to each executable.
- **It starts only when something has to be compiled.** A program that is precompiled whole maps and reads none of
  it. Starting it takes about 1 ms (`KIT_LOG=startup`, "start the Kit JIT").
- **It runs in a Vm of its own,** which compiles nothing at tier 0 (`JitOptions::sealed`): reaching a body of the
  JIT without precompiled code ends the program, so the JIT never needs itself. Its hot code tiers up in the C++
  JIT as the program's does, with the same thresholds.
- **A process without a segment**, such as the bare `kitrt` that runs `bootstrap/kit.kimg`, uses the C++ JIT.
  `kit_tests` has none of its own and names `build/kitrt-jit` (`set_default_jit_file`).
- **Bootstrap** ([build_kit.cmake](../../cmake/build_kit.cmake)). The build compiles `jit/host`, precompiles it with
  the C++ JIT, then again with the Kit JIT made so, and carries the second. `jit_kit_generations` builds one more
  generation with that one and requires identical bytes.
- **`KIT_JIT_KIT`** selects another: `0` for the C++ JIT, or a file with a JIT segment or a module image of
  `jit/host` (`kit build --image-only jit/host`), which the C++ JIT compiles as it runs.

## Precompiled code

`kit build` loads the program into a Vm, compiles every reachable body and saves that Vm's state in the image's
`Code` section: types, literals, bodies and linked code. `kitrt` maps it and starts from there
([saved_code.cpp](../../src/jit/share/saved_code.cpp); the format is in [saved.h](../../src/runtime/saved.h)).

- **What is reachable.** `Vm::load_reachable` makes the bodies reachable from the entry (calls, closures, global
  initializers, and every method of every type that can have instances). It runs only in the build. The walk stops at
  type arguments nested 8 deep; deeper instances are compiled on first call.
- **No relocations.** The table of values comes right before the code, padded to whole pages, and the build links the
  code to it (`JitImpl::link`). Each value is there once. The code bytes are therefore the same in every process.
  Shared generic blocks read their pool instead. Each block starts at a multiple of 32 bytes (`kCodeAlign`).
- **Saved values.** Table and pool words are saved as what they count from and how far (`SavedBase`): a MethodTable is
  an offset in the type arena, a literal an offset in the literals, a body its id. Loading a word is an addition.
- **Bodies are made when first called.** `Vm::body_address(id)` is known without the `FnBody` being there, so code
  and the body table can refer to it. Every entry of the code table starts as the slow-call stub. The first call
  makes the body, fills its pool and installs its code (`Vm::body`, `JitImpl::install_saved`).
- **Functions are decoded when first needed**, by a body, a stack trace or a tier-up. The section has the offset of
  each function in the image and a hash table of their names (`image::FunctionIndex`, `Module::source`).
- **Three kinds of memory.** The code is mapped read and execute, and shared between processes. Constant data is
  mapped and only read. Literals, pools and the table are written to, in pages private to the process. The type arena
  is copied, since it grows. Only a mapped executable is used in place; from any other source the section is copied.
- **Same build only.** Compiled code knows the offsets, helpers and frame rules of its runtime, so the section holds
  `runtime_abi()`, a hash of the runtime's sources and build options. If the magic, version, that hash, or the number
  of functions or classes differs, the section is ignored and the program is compiled as it runs. `KIT_LOG=jit` says
  why.
- **Not loaded** under GC stress (precompiled code allocates inline) or with `KIT_JIT_DUMP`.
- **Not done:** precompiling only worthwhile bodies; tree shaking of the walk; saving the classes and their dispatch
  slots, which are still decoded and linked at every start.

`KIT_LOG=startup` logs how long each step takes before the program runs.

## Error values

A fallible body ([ir.md](ir.md#error-values)) returns its result as any body does and says in `rdx`
whether it failed: `ret` clears it (`xor edx, edx`), `ret.err %e` loads the error into it. No other
body touches `rdx` for this, which is why fallibility is part of a signature.

A `.try` call tests `rdx` as soon as the callee returns, before the result is taken. The success path
falls through or jumps to the ok block. The error path is out of line: it stores `rdx` in the error
register's slot, where the collector finds it, and jumps to the error block. The call ends its block,
so the frame's `pc` during it is the call itself.

The result is written on the ok edge only and the error on the other, which liveness, definite
assignment and SSA all follow (`edge_def` in [analysis.h](../../src/jit/share/analysis.h)). Inlining a
fallible callee needs no test: its `ret` becomes a jump to the ok block and its `ret.err` a jump to the
error block.

## Errors and unwinding

A runtime fault (null, bounds, division by zero, bad cast, negative length, OOM, stack overflow,
unresolvable call) is fatal to the top-level call. It returns a message with a kit stack trace, and no
`catch` takes it. The happy path has **no cost**: no pending flag and no check after calls.

- **Escape points.** Compiled code is only entered through the C++ **entry trampoline** (`Jit::enter`,
  asm generated at startup). It saves the callee-saved registers, records the native `rsp`, and pushes an
  `EntryRecord {prev, saved rsp, status, frame_base}` on the `JitContext`. Entries nest (host `call()` →
  compiled code → slow-call stub → native → `call()`), and the innermost one is `ctx->entry`.
- **Raising.** Each error site jumps to an out-of-line stub that calls `h_raise(ctx, kind, instr)`. It
  sets the top frame's `pc`, reads the operands it needs from slots, formats the message and the
  `at fn (file:line:column)` lines of the frames above the innermost entry, resets `frame_top` to the
  entry's `frame_base`, restores the saved `rsp` and returns the error through the entry trampoline
  (like `longjmp`; under ASan it first calls `__asan_handle_no_return`).
- **No C++ frame is jumped over.** C++ code between two compiled regions (natives, `h_slow_call`) returns
  an error normally to the slow-call stub as a status (the message in `JitImpl::pending`). The stub then
  calls `h_raise` with kind "pending", which appends the compiled frames' trace and unwinds. The message
  is assembled layer by layer in stack order.
- **`Process.exit`** uses the non-returning `exit` intrinsic. Its code table stub requests VM exit and
  unwinds through the pending exit path to the host `call()`. The signal is explicit (`Jit::enter`
  returns `nullopt`), so a `Vm` called again after an exit runs normally.

## Exceptions

`throw` and handlers are described in [ir.md](ir.md#exceptions). Compiled code carries nothing for them
outside cold paths: `throw` spills the register cache and calls `h_throw`, and the handler ranges stay in
the IR. The unwinder is in `src/jit/share/exceptions.cpp`.

- **Faults as exceptions.** `h_raise` turns a fault into an object of a std class (`NullPointerException`,
  `ArithmeticException`, `IndexOutOfBoundsException`, `ClassCastException`, `IllegalStateException`,
  `PanicException`) if the module has it and something would catch it: a handler of a frame above
  `frame_base`, or the code around a nested entry. Otherwise it is the plain error above and nothing is
  allocated. Out of memory, stack overflow, unresolvable calls and other natives' errors are never
  exceptions.
- **Stack traces.** A thrown object with an empty `String` field `stackTrace` gets the trace of the
  frames. A rethrown object keeps what it has.
- **Finding the handler.** `h_throw` walks the frames from the top down to the innermost entry's
  `frame_base`. A frame's `pc` gives its block, and the first handler of its function that covers the
  block and takes the object's class wins (`FnBody::handler_mt`, per instantiation).
- **Finding the machine code.** An activation may run any compilation of its body (tiers, OSR, precompiled,
  shared generic code), so it is not looked up by body. Each activation takes exactly 16 bytes of native
  stack (return address and pushed `r15`), so frame `k` above `frame_base` has `rsp = saved_rsp - 16 * (k + 1)`,
  and the word below it is the return address of its current call, which lies inside its code.
  `JitImpl::handler_code` maps each block of code with handlers to the offsets of its handler blocks.
  A `leaf_no_frame` body takes 8 bytes, but it calls nothing and cannot raise an exception; a function
  with handlers or `throw` keeps a frame.
- **Resuming.** The unwinder writes the object to the handler's register, drops the frames above, and
  the `resume` stub restores `rsp`, `rbx`, `r15` and the fixed registers, then jumps to the handler block.
  The register cache is empty at a block start, and a function with handlers keeps no loop registers over
  its handler blocks.
- **Slots at the raise.** A register a handler may read (`BodyAnalysis::handler_live`) counts as used past
  every instruction and is written back before each one that may fault. It stays live over the covered
  range, so the collector keeps it. A function with handlers zeroes all its ref slots on entry, because a
  fault allocates while its frame is still live.
- **Native boundaries.** An exception that reaches an entry made by a native ends that entry with its
  message and trace, and keeps the object rooted (`JitImpl::thrown`). If the native returns that message
  as its own error, the slow-call stub's raise re-throws the same object in the outer entry, where `catch`
  works as usual.
- **GC.** The only allocations on the way are the trace of a thrown object (held in a handle) and the
  object and strings of a fault, made after the frames above the handler are dropped. After that nothing
  allocates until the object is in the handler's register (or in `thrown`, which is a root).
- **Precompiled code** records the handler offsets of each code block (`CodeBlock::handlers`).

## Shared generic code

Instantiations of a generic function keep their own body id, MethodTable slots, call targets, frame
RefMap, counters and profile. **Machine code** of each tier can be shared, so `ArrayList<String>.get` and
`ArrayList<User>.get` are two bodies that run one copy.

**How a body is compiled.** A generic body's code holds no address or id of its own body. Everything it
needs from the instantiation (MethodTables, string literals, closure singletons, profile cells, callee and closure body ids, and the receiver class and target a tier 3 bet checks) is in a
**pool**, one word per `PoolSlot`, which mirrors a table word (`runtime_value(body, kind, a, b)`). The
frame's fourth word points at the activation's pool. The tier-up counters are in the body the frame names.

Each compilation of a body has its own pool, kept as long as the body, because after a deopt a tier can
be compiled again while old activations run the old code. `FrameBody::entry_pool[tier]` and
`entry_frame[tier]` are what a new activation takes. OSR and deopt give a running frame the pool of the code
it moves into.

**Context.** Every call enters a body with its id in `eax`. The prologue looks the id up in
`JitContext::bodies` and stores the body and its pool in the frame. A leaf without a frame pushes both on
the machine stack, and its error stubs build the frame from them. Code with bets, and the baseline it
resumes in, always has a frame.

**Tier 1 reuse.** Before emitting code for a generic function, `tier_one_key` checks the frame size,
register kinds and nullability, field offsets, quickened storage kinds, allocation sizes and dispatch
forms. On a hit the body gets the same code and OSR entries with a fresh pool and profile.
`JitStats::reused_tier1` counts skipped emissions. With `KIT_CHECK_FACTS=1` a hit instead regenerates
the code and verifies the byte and slot match and the OSR entries. Wide bodies, handlers, dumps and
instructions outside the supported subset bypass this shortcut.

**General sharing.** All emitted generic code uses a second lookup by function, tier, pool slots and
machine bytes. This still shares across different representations when they yield identical code,
including tier 3 bets at the same sites on different receiver classes. `KIT_SHARE=0` turns both
lookups off. Tests live in `tests/jit/sharing.cpp`.

**Not done:**
- Tiers 0, 2 and 3 still compile each body before comparing it.
- Code that differs only in constants a pool could supply (a struct's size, a field offset) is not shared.
- Only type arguments are considered: two unrelated functions with equal bytes are compiled and kept apart.

## Integration

- `Vm(module, heap_options, jit_options)`. `JitOptions` fields are listed in `src/jit/jit.h`.
- **Environment variables** (read by `JitOptions::from_env`, `src/jit/jit.cpp`):

  | Variable | Option | Default | Effect |
  |---|---|---|---|
  | `KIT_JIT_KIT=0\|FILE` | `kit_compiler` | the runtime's | who makes tier 0 code ([above](#who-makes-tier-0-code)) |
  | `KIT_NO_ASMJIT=1` | | off | a check: the C++ code generator must not be reached |
  | `KIT_JIT_DUMP=<fn\|*>` | `dump` | off | print the asmjit listing of matching bodies to stderr; the C++ JIT compiles those |
  | `KIT_PERF_MAP=1` | `perf_map` | off | name compiled code in `/tmp/perf-<pid>.map`, for `perf` ([profiling](jit-optimizations.md)) |
  | `KIT_LOG=startup` | | off | log how long each step before the program runs took |
  | `KIT_LOG=jit` (or `kit run --log jit`) | `log` | off | log compiles, tier-ups, inlines, deopts, OSR entries and a stats summary; does not change which code runs |
  | `KIT_TIER_CALLS` / `KIT_TIER_LOOPS` | `tier_calls` / `tier_loops` | 1000 / 10000 | thresholds for T0 to T1 (0: at the first) |
  | `KIT_T1_CALLS` / `KIT_T1_LOOPS` | `t1_calls` / `t1_loops` | 2000 / 20000 | thresholds for T1 to tier 2 and 3 |
  | `KIT_BET_SAMPLES` | `bet_samples` | 500 | samples a site needs before it is bet on |
  | `KIT_INLINE=0` | `inlining` | on | no inlining |
  | `KIT_INLINE_MAX` | `inline_max_instrs` | 40 | largest callee (instructions) to inline; `inline_max_total` (200) has no variable |
  | `KIT_SSA=0` | `ssa` | on | no SSA; the oracle for tests |
  | `KIT_PIN=0` | `pin_loops` | on | no loop registers |
  | `KIT_SHARE=0` | `sharing` | on | no shared generic code |
  | `KIT_UNIFORM=0` | `uniform_fields` | on | no uniform-field trait accessors |
  | `KIT_EXACT=0` | `exact_calls` | on | no direct trait calls in tier 0 code made by the Kit JIT |
  | `KIT_CHECK_FACTS=1` | `check_facts` | off | a check: at exit, every type agrees with what direct calls assumed |

  `max_deopts` (3) has no variable either.
- `JitStats` (`jit.h`) counts compiled, shared, tiered, OSR, deopt, inlined and elided-check events.

## Testing

- `tests/jit/`: targeted tests per op family and edge case (i32 wrap, `INT_MIN / -1`, shift masking,
  f64→int saturation and NaN, u8 truncation), generics with several instantiations, interface calls,
  errors and traces, GC during deep recursion with refs in many frames, `Process.exit`, loops, inline
  allocation, fused branches, register-cache eviction and aliasing, selective zeroing, `leaf_no_frame`
  faults and overflows, and precompiled code.
- `jit_tier_up` runs a broad set of programs under many tier-up threshold combinations and requires the
  same outcome as without tier-up, including errors in the middle of an OSR'd loop, `Process.exit` and
  GC stress. `jit_profile` checks what T1 recorded. Running the whole suite with
  `KIT_TIER_CALLS=0 KIT_TIER_LOOPS=0 KIT_T1_CALLS=0 KIT_T1_LOOPS=0` is a good stress test of the mechanism.
- **Recorded outcomes** (`tests/outcome.h`): what each of these calls does (result, output, error with its
  trace, exit code) is compared with `tests/expected/vm/<test>.txt`. `KIT_UPDATE_OUTCOMES=1` rewrites them;
  review the diff.
- ctest also runs the unit suite under GC stress and `self_host_bootstrap`. JIT code is not instrumented,
  but the helpers, the runtime and the heap poisoning are.

## Open

- The T2 backend and optimizer work is open: cross-block register allocation over SSA, guarded inlining
  with deopt inside inlined code, struct SROA, escape analysis, more guard kinds. See
  [jit-optimizations.md](jit-optimizations.md).
- Not covered: safepoint polls for green threads, and a native stack per Task.
- Precompiled code and shared generic code: the "Not done" lists above.
