# JIT: tiers, baseline design and plan

Status: **the baseline JIT is the only way code runs** (the interpreter was removed on
2026-12-11). Every body is compiled on its first call, or precompiled by `kit build`. The JIT
consumes the VM's **quickened per-instantiation bodies** (`FnBody`, ir-v2.md D1), so it never sees
`.t` ops. The Phases section is history: J1–J3 were built next to the interpreter, and its notes
describe the system of that time. For the list of optimizations (done and planned), see
[jit-optimizations.md](jit-optimizations.md).

## Tiering and speculation (user decisions, 2026-12-10)

- **Three tiers, no interpreter** (user decision, 2026-12-11; design.md "Execution tiers"):
  **T0** is the template compiler described below plus call and loop counters, **T1** is T0 plus
  profiling at `!site`s, **T2** is the optimizing, speculative compiler. The baseline JIT of phases
  J1–J3 is the base of T0; it has no counters yet (K3).
- **Tier-up** is driven by per-function **call counters** and **loop back-edge counters**. Hot loops
  in a long-running function move to better code through **on-stack replacement (OSR)** at a loop
  header.
- **Mixed mode.** The code table entry of an uncompiled function points at a stub that compiles it.
  All tiers are called through the same table. Because a baseline activation uses one frame and slot
  layout, switching tiers at a block boundary (OSR in, deopt out) only needs a `pc` and a jump.
- **Speculative compilation must be possible.** Compiled code may rely on assumptions (a dominant
  receiver type, an untaken branch, a non-null value, a type argument), each guarded by a check.
  On a failed guard it **deoptimizes**: it rebuilds the baseline frame(s) from deopt metadata (the
  slot values at the guard; for baseline code they are already in the slots) and resumes baseline
  code at that instruction.
- **Invalidation and recompilation.** A code version records its assumptions. When one fails often
  (a per-site deopt counter), or a dependency breaks, the code is **invalidated**: the code table goes
  back to T1, which profiles again, activations still on the stack deopt when control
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
- The baseline tiers (T0, T1) do not speculate. These mechanisms are built with it (counters, mixed
  mode, OSR, a deopt path, the code table as the single switch point) so the optimizing tier can use
  them unchanged.


The baseline JIT is roadmap item 6: template code generated with asmjit, one stack slot per
IR register. Its first job is to make the self-hosted compiler fast enough to replace the
C++ front end. Baseline (Release, `build/release`): kitc compiling itself took **1.24–1.29 s** in the
interpreter before J1 (**1.12–1.17 s** with the J2 `Task::Frame` layout), compared with 0.08 s for
the C++ front end; J1 cut that to **0.37–0.38 s**, and J2 reaches **0.26 s** (default thresholds,
beating the **target: under 0.3 s**).

## Design

### What gets compiled: one `FnBody` at a time

Today the unit of compilation is an `FnBody`: one (function, exact instantiation), with its
quickened code (`.t` ops already concrete, `call.t` turned into concrete ops or
`$eq.virt`/`$hash.virt` calls), its resolved side tables (field offsets, MethodTables, globals) and
its own RefMap. Generic code is therefore compiled once per instantiation, exactly as the
VM quickens it. The JIT never re-derives types: everything it needs is in the `FnBody`.
[Shared generic code](#shared-generic-code) separates exact bodies from the code they run.

### Shape: one activation = one `Task::Frame`

A compiled activation has a `Task::Frame` record and a window of the Task's slot stack:

- IR register `%i` lives at `regs[i]` (`regs = slots + frame.base`), 8 bytes, with the canonical
  slot encoding of `vm/value.h` (i32 zero-extended, bool 0/1, f64 bits, ref bits).
- Compiled code pushes a 32-byte `Task::Frame {body, pc, regs}` (where `FrameBody` is
  the `{fn, ref_map}` prefix of `FnBody`) in its prologue and pops it in its epilogue
  (the result is returned in `rax`). Acyclic leaf functions without
  safepoints or C++ helper calls (`leaf_no_frame`) omit pushing/popping the `Task::Frame` on the
  hot path and materialize it lazily in out-of-line fault stubs. The GC, stack traces
  and later deoptimization therefore see one frame format. `Frame::pc` of a compiled frame is exact
  at every call and every error site (the instruction calling out or faulting);
  elsewhere it is stale, which is fine because nothing reads it there. Deopt metadata for baseline
  code is just this pc: all values are flushed to the slots before every safepoint or block exit.
- **Intra-block GP register cache.** Within safepoint-free stretches of a basic block, up to 6
  caller-saved GP registers (`r8, r9, r10, rsi, rdi, r11`) cache live IR values, avoiding redundant
  loads/stores and reusing dead-source registers in-place. The cache tracks flow-sensitive
  intra-block `non_null` facts (preserved across safepoints), inherits clean cached registers and
  `non_null` state across single-predecessor non-loop-header fallthrough edges, and elides dead
  stores. Every safepoint (allocation slow path, call) and C++ helper call flushes live dirty
  registers to their slots beforehand, so GC remains safepoint-safe without stack maps.
- T1 and T2 use this frame layout too. T0 and T1 share the op templates.

### Prerequisite: Task stacks never move

`Task::slots` and `Task::frames` were `std::vector`s; compiled code holds raw pointers into them.
They become fixed-capacity regions reserved once with `mmap(MAP_NORESERVE)` (committed lazily
by the OS) that never move: 512 MiB of slots (64 Mi registers) and 1 Mi frames. `frame_top`
(`Task::Frame*`, one past the top frame) is the frame stack top; the slot top is derived
(`free_slot()`: the end of the top frame's window), so compiled code maintains only `frame_top`.
Instead of clearing the entire local window, forward definite-assignment analysis finds local
registers that may be read before being written (plus all local ref slots when the body has any
safepoint), and the prologue zeroes only those slots (`rep stosq` for contiguous runs > 16). `frame_end` (`frames + min(max_frames, frame_capacity)`)
bounds the depth; running out of slots is reported as the same stack overflow. Byrefs (IR v2 P4)
rely on the same property.

### Code generation

- `asmjit::x86::Assembler` (not `Compiler`): pure templates with fixed registers, compiled
  quickly and predictably. One `asmjit::JitRuntime` per `Vm`. x86-64 SysV only for now.
- `src/jit/` (`jit.h`; `jit.cpp`: stubs, code generation and the runtime helpers, which are static
  members of `JitImpl`, the friend of `Vm`), in `kitcore`. `Vm` is the
  facade and owns the `Jit`.
- **Fixed registers** (all callee-saved in SysV, so C++ helpers preserve them):
  `rbx` = `regs` of the current frame, `r12` = `JitContext*`, `r13` = the `Task*`,
  `r14` = the code table, `r15` = the current `Task::Frame*`. Intra-block cache: `r8-r11, rsi, rdi`;
  scratch: `rax, rcx, rdx, xmm0-xmm1`.
- **Internal calling convention.** A compiled body is entered with `rbx` = its window (arguments
  already in `regs[0..num_params)`) and the fixed registers set; it returns its result in `rax` and
  leaves `rbx` unchanged. Non-leaf prologues `push r15` (which also aligns the stack), advance `r15`
  by `sizeof(Frame)` (32 B), check `frame_end` and `slots_end`, store `Task::frame_top`, `Frame::body`,
  and `Frame::regs`, and zero the selective `zero_regs_` set; the epilogue restores
  `Task::frame_top = r15`, `pop r15`, `ret`. `leaf_no_frame` bodies only check `frame_end` and
  `slots_end`, run without updating `frame_top`, and `ret` directly (pushing the frame lazily on an
  out-of-line fault). One activation costs 16 bytes of native stack (8 bytes for `leaf_no_frame`),
  so the default 100 000 frames need <= 1.6 MB.
- **Calls** (`call`, `call.iface`, the quickened `$eq.virt`/`$hash.virt`, after their identity and null checks): copy the
  arguments into the callee window (`regs + nregs(caller)`), flush live cached regs, store the
  return pc into the caller's `Frame::pc`, `lea rbx, [rbx + nregs*8]`, resolve `eax = body_id`,
  `call [r14 + body_id*8]`, `lea rbx, [rbx - nregs*8]`, return `rax` (no check after calls; see
  Errors). Direct targets are resolved when the caller is compiled (a resolution error becomes a
  raise at that instruction, so it still only fails when executed). `call.iface` elides
  redundant null checks when `non_null` holds, then read the hot prefix of `MethodTable`
  ([memory.md §4](memory.md#4-method-tables-type-metadata)), whose references are 32-bit offsets from
  `JitContext::mt_base`: `call.iface` indexes the `u32`
  array at `dispatch_ids_off` by the slot's *color* (`CallInfo::color`, set by the linker: no class implements two
  interface slots of one color), so it is one indexed load. (Class vtables and `call.virt` were removed in stage 2E-2.) An interface a class lists twice has no color, and its
  calls scan `itables_fast` (`{iface_off, body_ids_off}`, 8 bytes each) for the interface's `mt_off`. Cache misses (`kNoBodyId`) jump out-of-line to `h_dispatch`.
  A `call.iface` of a trait property accessor that every implementor backs with a field at one offset
  (`JitImpl::find_uniform_accessors`) is compiled as that field's load or store, with no dispatch.
  A **generic virtual method** has a body per receiver class *and* method type arguments, so a
  slot cannot cache it. The `Vm` numbers each (declared method, closed type arguments) pair that
  some body calls (`FnBody::call_gvm`), and `call.iface` indexes the receiver
  MethodTable's `gvm_ids` by that number, after a bounds check. The table grows on first
  dispatch. The number is a pool value, so the calling code is still shared between
  instantiations. Precompilation resolves every numbered method on every MethodTable that
  implements it. Profiling and tier 3 bets work as for other virtual calls: at one site the
  receiver class alone decides the target.
- **Code table = the single switch point.** Every `FnBody` gets a dense id when it is created and
  one entry in the code table (a fixed `mmap`ed array of code pointers, never moved, base in
  `r14`). An entry points either at compiled code or at the shared **slow-call stub**: it passes
  `eax` (the body id) and `rbx` to `h_slow_call`, which runs extern bodies (natives), or compiles
  the body on its first call and tail-jumps into the new code. Later tier-up and invalidation, like
  precompiled code, are just table writes.
- **Tiers, counters and OSR (K3, K6).** One body goes through three versions of its code, each
  installed in the code table:
  - **tier 0** (T0): the templates, plus a call counter (in the prologue) and a counter of loop-header
    entries (the first thing in the block) in `FnBody::counters[0]`, compared with
    `JitContext::tier_calls` / `tier_loops` (1000 and 10000; `KIT_TIER_CALLS`, `KIT_TIER_LOOPS`; 0
    tiers up at the first). This is what `kit build` precompiles and what a first call compiles.
  - **tier 1** (T1): T0 plus profiling (below), with its own counters `counters[1]` and thresholds
    `t1_calls` / `t1_loops` (2000 and 20000; `KIT_T1_CALLS`, `KIT_T1_LOOPS`), counted from its start.
  - **tier 2**: the templates without counters or profiling. It is the placeholder for T2: the
    optimizing tier will replace it and read the profile T1 left in `FnBody::profile`.

  Reaching a threshold calls `h_hot(body, block, from)`, which compiles the next tier once and
  returns, for a loop header, the address of the same block in the newest code. The old code jumps
  there (**OSR**): both versions of one body have the same frame, slots and native stack, and the
  header has every value in its slot (a loop header never inherits the register cache), so no frame
  conversion is needed. Activations that stay in older code just finish there. Bodies without a
  frame (`leaf_no_frame`) count and profile nothing.
- **T1: profiling (K6).** `Profile` (`src/vm/profile.h`) holds, per body, a taken/total count for
  every block that ends in a `br`, and for every `call.iface` the first four
  receiver MethodTables with counts plus a count of the rest. T1 code updates them in place:
  branches are not fused with their comparison (the condition must be a value), and the receiver
  check is a short inline compare chain after the dispatch's MethodTable load. Entries are indexed
  by block and by `Function::calls` index, not by `!site` id (not every instruction has one; the
  site id names the same call across builds when a profile is saved). **Not recorded yet:** nulls.
  Null checks raise, so only type tests (`is.type`, `cast`) would have something to learn.
- **Deoptimization and tier 3 (K7, K8a).** When T1 reaches its own thresholds the body is *promoted*
  (`JitImpl::promote`). `plan_bets` reads the profile and picks **bets**, each a `DeoptPoint`
  (`src/vm/vm.h`):
  - *receiver*: a `call.iface` seen at least `bet_samples` times (default 500) with one
    class and nothing else. Tier 3 code compares the receiver's `mt_off` with that class's and calls
    the method it resolved to directly, skipping the dispatch-table lookup and its slow path;
  - *branch*: a block's `br` that went the same way every time (at least `bet_samples` runs). Tier 3
    code tests the condition, and leaving through the other edge is the failure; the common edge is
    a plain jump (or fall through), so the code after the other one is not even compiled into it.

  With no bets, or after `max_deopts` (3) failed bets on the body, promotion produces plain
  tier 2 code as before. Otherwise it builds two versions with the same plan: **tier 2 with entry
  points** (baseline code, no counters, no profiling, plus for each bet a copy of the code that follows
  it: the rest of the block for a receiver, the whole other target block for a branch) and **tier 3**,
  and installs tier 3. A failing guard jumps to a stub that calls `h_deopt`, which returns the
  baseline entry point for that bet and the stub jumps there. This works because both versions
  keep every IR value in its slot at a guard (receiver guards flush first) and use the same frame
  and native stack. When inlining leaves a frameless leaf, the x86-64 stub aligns the stack
  for `h_deopt` and restores it before jumping to the baseline entry. The copies of blocks ending
  in a jump to other blocks, so baseline code with entry points never gives a block registers
  inherited from its one predecessor (`can_fallthrough_cache`); it only loses a little speed.

  `JitImpl::deopt` counts the failure, records it in `FnBody::no_bets` (so later plans skip that
  call or branch) and, if the failing version is the installed one, **invalidates** it: the
  tier 1 code is installed again, its counters reset and its profile cleared, so later calls run
  T1 and gather a fresh profile before the next promotion. Activations already running tier 3 code
  stay valid: every assumption in it is guarded, and the entry point ids are never reused
  (`FnBody::deopts` only grows). Loop headers of tier 3 code are OSR targets like those of tier 1.
  Tests: `jit_deopt` and `bet_samples` in the `jit_tier_up` matrix; the whole suite also passes with
  every threshold at 0 and `KIT_BET_SAMPLES=1` (so every body is promoted on its first run and bets
  on one sample). Because a counted loop that was only seen running bets that it never exits, the
  first exit of a promoted hot loop is typically a deopt.

  **Inlining (K8b, first slice).** Tier 2 and 3 code of a body that has small direct callees runs
  as a *view*: `inline_calls` (`jit/inliner.cpp`) copies the body's `Function` in memory and merges
  each callee into it. The stored IR and the image are not changed, and the view goes through the same
  `BodyCompiler`. Per inlined `call`:
  - the callee's registers are appended to the caller's (the frame is bigger), its side tables
    (calls, members, globals, type ops, strings) are appended and its instructions renumbered;
  - the arguments are `mov`ed into the callee's parameters; registers that some path reads before
    writing get `default` (a fresh activation has them zero, so each inlined entry must too);
  - the callee's blocks are appended, each `ret` becomes `mov dst, value` + `jmp` to a new block
    holding the rest of the caller's block. Caller blocks keep their numbers; `Inlined::where` maps
    an old (block, instruction) to its place in the view, which is how the bets planned on the
    original body move over.
  Direct calls with no captures are eligible, excluding externs, recursion, wide bodies and
  functions with handlers. The limits are `inline_max_instrs` (40) instructions per callee
  and `inline_max_total` (200) per body. Callees keep their own calls.
  - **Generics.** Both sides use the instantiated body's quickened instructions and closed
    register types. The merged view retains the caller's instantiation. Calls and closures
    copied from the callee have their type arguments substituted in the callee's scope, so
    a cold site can still resolve after inlining. `JitStats::generic_inlines` counts merged
    generic call sites.
  - **Frames.** The view is a `FnBody` of its own (`FnBody::origin` is the body it came from, the
    origin keeps its views alive in `views`), and its frames carry it, so the GC's `RefMap` and
    `free_slot()` cover the callee registers. A running tier 1 activation that enters the code at a
    loop header (OSR) becomes a view activation: `hot()` zeroes the new registers and swaps the
    frame's body.
  - **Stack traces.** `block_scope` marks the view's blocks that came from a callee; a trace lists
    the callee and then the caller (at the call's [source position](ir.md#source-positions), which
    the scope keeps) as the unoptimized code did. Instructions keep their positions through
    inlining and SSA.
  - **Deopt.** A failed bet resumes in the tier 2 baseline built from the same view, in the same
    frame, so no frames have to be rebuilt. Bets are planned on the origin body's profile only:
    a `call.iface` or `br` inside an inlined callee is not bet on (the callee's own tier 3 code does).
    State (`deopts`, counters, `no_bets`) stays on the origin.
  - Off with `JitOptions::inlining = false` or `KIT_INLINE=0`; `JitStats::inlined` counts views.
  Tests: `jit_inline` (results, errors and traces against the un-tiered run, with and without
  inlining, with GC stress and OSR); the whole suite also passes with every threshold at 0.

  **SSA (K8b, phase 1; `jit/ssa.cpp`).** The stored IR stays non-SSA (decision of 2026-12-11); tier 2/3
  code can be made from an SSA form built in memory. `build_ssa` computes dominators (Cooper, Harvey,
  Kennedy), dominance frontiers and the liveness of the IR registers, places phis only where the
  register is live (pruned SSA), and renames. A register read before it is written is a `Zero` value
  of the entry (it reads as zero, see "Definite assignment" in ir.md); parameters are `Param` values.
  A body whose entry block is a branch target is not converted. `verify_ssa` checks single
  definitions, dominance of every use and the phi arities; `print_ssa` is for debugging.
  `ssa_view` lowers it back to IR: one register per value (parameters keep theirs), a phi becomes
  moves at the end of each predecessor as one parallel copy (cycles break with a temporary), critical
  edges get a block of their own, and the result is a view like the inliner's (`renumbered`: its
  registers are not the origin's, so OSR goes through a map (below); deopt resumes in the baseline built from
  the same view, which has every value in its slot). Inlining runs first, SSA on the merged view.
  On by default (user decision, 2026-12-12); `JitOptions::ssa = false` / `KIT_SSA=0` turns it off and is
  the oracle the tests compare with. The whole suite, the examples and the self-hosted compiler also pass
  through it with every threshold at 0, with `KIT_SSA=0` and without.
  **OSR into SSA views.** `build_ssa` records, per loop header, the value each live-in IR register has on
  entry (`SsaBlock::osr_in`; `optimize_ssa` keeps them current through copy propagation), and `ssa_view`
  turns them into `FnBody::osr_map[header]`: pairs (register of the view, register of the origin). `hot()`
  copies the frame of the origin, zeroes the view's registers and writes the pairs, so a running T0/T1
  activation moves into SSA code (a program that calls its hot loop once now gets it).
  **Phase 2.** `optimize_ssa` propagates copies (between registers of one type), drops phis whose
  arguments are all one value, and removes pure instructions nobody reads (instructions that can
  trap or have effects stay, so errors and their traces are unchanged; removed instructions are only
  marked `dead`, so the `where` indices of bets stay valid). Registers are then assigned by
  interference: liveness over values (phi arguments are live to the end of their predecessor, phi
  results from the block start), a matrix of values that are live together, and greedy coloring in
  definition order among registers of the same type, preferring the register of a related value (a
  copy, a phi and its arguments) so the copy disappears. Above 6000 values a body gets a register per
  value. On the test corpus the merged views end up with fewer registers than before SSA.
  **Constant folding.** `fold_constants` (run to a fixpoint with copy propagation) evaluates i32 / i64
  operations on constants (never one that would trap: division by zero stays), turns a constant second
  operand into an immediate (a commutative operation with a constant first operand swaps), and turns
  identities (`x + 0`, `x * 1`, `x & -1`, ...) into copies. The immediates reach the emitter's
  strength reduction (constant division, `lea`). Branches on a known condition are not folded yet.
  **Null and bounds checks (`elide_checks`).** After optimization a walk over the dominator tree sets two
  flags that exist only on the code of views (`kNonNull`, `kInBounds` in `Instr::flags`; images reject
  them): `kNonNull` on an instruction whose reference was allocated, or dereferenced by an instruction
  that dominates it; `kInBounds` on an `array.load` / `array.store` whose (array, index) pair was
  accessed before on every path, or whose index is provably in `[0, len)`. Facts come from the single
  in-edge of a block after a `br` on an i32 compare (`i < n` with `n = array.len a`), and two loop
  shapes are recognized: `while (i < a.size)` with `i = phi(init >= 0, i + 1)`, and the counted loop the
  front end emits for `for (i in 0..<a.size)` (`last = len - 1`, entry guard `0 < len`, the increment
  reached only when `i != last`). The emitter then skips the test (`array_elem`, field accesses,
  `array.len`). Everything else keeps its check: `i <= len`, a start that may be negative, another
  array's length. `KIT_LOG=jit` shows the number per compile; `JitStats::checks_elided`. Test:
  `jit_elide_checks` (results and errors against the unoptimized run over thresholds, plus exact counts).
  **Next:** a backend that allocates
  registers across blocks (first step: loop registers, below) (values spilled to their slots at safepoints and guards, so the GC's
  `RefMap` and deopt keep working).

  **Loop registers (K8b, first backend step).** Tier 2/3 code keeps the hottest integer registers of
  an innermost loop in machine registers for the whole loop, not only inside a block, which is where
  the template compiler's cache stops (every block ends by storing its live values and the next one
  loads them again, so a loop-carried value goes through store-to-load forwarding every iteration).
  `find_regions` picks loops with a single entry (the header), no loop inside and only instructions
  from a short list (`region_op_ok`: integer constants, moves, arithmetic (division too) and compares,
  array and field accesses of integer storage, branches and jumps; no calls, allocations
  or helpers, so no safepoint). Up to three registers (two if the loop stores) that are live into the
  header and used at least twice take `r8`, `r9`, `r10`; they are cache entries marked `pinned`,
  which eviction, `flush_all` and `cache_reset` leave alone.
  - **Write-through.** A pinned definition reaches its frame slot before an exit or
    possible fault. `after_instr` skips the store when another definition overwrites it
    within a straight-line sequence of moves, constants and nontrapping arithmetic.
    The register cache supplies intermediate reads. Handlers disable this optimization.
  - **Entry.** The header's label loads the registers, then binds an `inner_` label that the loop's own
    back edges jump to (`target`), so an iteration does not reload. OSR enters at the header label.
  - The header of a pinned loop is aligned to 16 bytes (the back edge lands there every iteration). Without it
    an identical loop body ran 20% slower or faster depending on where it happened to start (collatz, SSA vs not).
  - Off with `JitOptions::pin_loops = false` / `KIT_PIN=0`; `JitStats::pinned_loops` counts the loops.
    Not used in tier 2 code with deopt entries (the baseline).
  - Measured: a 7-operation integer loop, 400 million iterations in tier 3: 0.67 s before, 0.33 s after.
  - **Not yet:** references (a GC can move them, so they need a reload after every safepoint), `f64`,
    loops with calls (the registers are caller-saved: they would be flushed and reloaded around each
    call), and straight-line code outside loops. Tests: `jit_pinned_loops`; the whole suite also passes
    with every threshold at 0, with and without `KIT_SSA=1`.

  Further work includes cross-block register allocation, inlining profiled interface
  targets behind guards, nested inlining and profiling calls within inlined bodies.
- **Constant arithmetic (all tiers; `emit_div_const`, `mul_const`).** `div` / `rem` by an immediate never
  run `idiv`: a power of two is a shift (signed: with the sign fix-up), anything else a multiply by a
  magic number (Hacker's Delight for signed, Granlund-Montgomery for unsigned, computed at compile
  time), and the remainder is `x - q*d`. Left to the generic path: divisors 0 (raises), 1, -1 and the
  most negative value. A division whose result nobody reads and cannot trap is not emitted. `mul` by
  2^k is `shl`, by 3, 5, 9 a `lea`; `add` / `sub` whose destination is not the first operand's
  register use `lea` instead of `mov` + `add`. Test: `jit_const_arith` (generated functions against C++
  arithmetic on edge and random values). Measured (Release): a loop of `/7`, `%10`, `*5`, `/16` on
  i32, 300 million iterations, 2.41 s to 0.89 s; `examples/collatz.kit 1000000` (`%2`, `/2` on i64) 2.22 s to 0.39 s.
- **Heap ops & branches.** Small `new` (`<= 128 B`) and `array.new.*` (`<= 2048 B`, bypassed under
  `--gc-stress`) bump-allocate inline against `Heap::AllocState*` (`top`/`limit`/`objects_allocated`)
  and zero-initialize inline, calling `h_new` / `h_new_array` only on overflow or oversized objects;
  `Heap::stats()` computes current usage and byte totals on demand. `is.type` / `cast` are inline
  (one comparison of the header's 32-bit `mt_off` for arrays and every concrete class, since classes are final;
  an `itables_fast` scan for interfaces, comparing 32-bit offsets and decoding a table as `JitContext::mt_base + offset`, as every interface and
  generic dispatch does). Conditional
  `br` fuses with preceding GP comparisons (dead or live-out cond reg) and with dead-result f64
  comparisons, `is.type`, and `not`. SSA moves a comparison past independent pure instructions
  to expose this pattern. Tier 3 integer branch guards use the comparison flags to jump to
  the deopt stub. Tier 1 still materializes the condition for profiling. Out-of-line bounds/negative-length/cast stubs flush their
  faulting operands to slots before calling `h_raise`. `rem.f64`, `hash.f64`, saturating `f64`→int
  slow paths and print intrinsics call C++ helpers; field, array, string-length and global accesses
  are inline. Every inline heap ref load and store goes through `emit_load_barrier()` /
  `emit_store_barrier()`: the load barrier emits nothing, the store barrier marks the card of an
  old-generation slot (memory.md §5). A ZGC-style collector (design.md §4) has these two places
  to change.
- **Relocatability.** Accesses to the code table, globals and the Task go through the fixed
  registers / `JitContext`, so they are position-independent. Everything else compiled code points at
  is a 64-bit immediate emitted by `emit_runtime_ptr()` and recorded as a relocation (see
  "Precompiled code"). Body ids are 32-bit immediates and are not relocated.

### Immortal instances

`const.obj` / `const.entries` ([ir.md](ir.md#immortal-classes)) are a 64-bit immediate (`RelocKind::ImmortalInstance`
/ `ImmortalEntries`): the storage exists before any code is made or loaded ([memory.md](memory.md)).

- **Lazy initialization.** Unless the class is ready when the code is compiled (always so without an initializer;
  ready classes stay ready), the access first tests `JitContext::immortal_ready[class] == 1`. Out of line,
  `h_immortal_init` asks `Vm::prepare_immortal`, the code calls the initializer body with the instance or the
  entries as its argument, and calls the helper again to mark the class ready. The states are 0 (not run), 1
  (ready) and 2 (running; asking again is a cycle). `JitImpl::initializing` records the frame each running
  initializer takes; every place that cuts frames (`prepare_raise`, `prepare_throw`, `prepare_fault`) calls
  `abandon_inits`, which puts the classes of the cut initializers back to 0. A handler inside the initializer's
  own frame or above leaves it running. Such an access is a safepoint, so its body has a frame.
- **Type tests.** `is.type` / `cast` to a singleton (`immortal 1`) compare the reference with the instance's
  address: no load from the object, no null test for `is.type` (`cast` still lets null through), no
  initialization.
- **Tier 2 and 3.** A `call.iface` can call a known implementation directly after the null check.
  The JIT recognizes final non-generic receiver types and SSA values from `new` or `const.obj`,
  including through moves. For a non-generic trait with just one concrete non-generic implementor
  it can also resolve calls on trait parameters. This last rule excludes `Any`, which arrays and
  closures implement implicitly. Shared code reads the body id from the pool (`ExactCalleeId`).
  SSA treats a `const.obj` /
  `const.entries` of a ready class as pure (dead ones go), marks all of them non-null, and folds `eq.ref` /
  `ne.ref` of `const.obj`, `const.entries` and `const.null` (ready or not).

### Precompiled code

`kit build` compiles the program and stores the code in the image's `Code` section; `kitrt` loads it
before running anything (`src/jit/precompiled.*`, `Jit::precompile` / `load_precompiled`).

- **Same walk on both sides.** `Vm::load_reachable` makes the bodies reachable from the
  entry (calls, closures, global initializers, and every method of every type that can have
  instances) in an order that depends only on the module. The build and the executable therefore
  give each body the same id. Each body also stores its closed type arguments as text
  (`element_spelling`), so the loader can check that the id still denotes that instantiation.
  The section starts with magic `KCOD` and a version (`kCodeVersion`); a section without that magic, or with
  another version, is rejected before any relocation. The walk stops at type
  arguments nested 8 deep, which bounds polymorphic recursion; anything beyond is compiled on first
  call.
- **Relocations** are symbolic and relative to their body: the body, an instruction, one of its
  MethodTables or their `mt_off`s, string literals, closure singletons, immortal instances or entries, or a runtime
  helper. Generic bodies have
  only helper relocations and a pool instead ("Shared generic code").
- **Loading** checks the magic, version, body count, function index and closed arguments, then
  copies all code blocks into one piece, patches it, fills the pools and fills the code table. A mismatch is fatal
  (`the precompiled code does not match the module`). An old or unknown section is fatal
  (`incompatible code section`) before patching. Writer and reader are the same build of kit.
- **Not loaded** under GC stress (precompiled code allocates inline) or with `KIT_JIT_DUMP`.
- **Cost and benefit (Release).** JIT compilation was already cheap, so the gain is small and only
  at startup: `kitc` compiling a hello world takes 59 ms instead of 66 ms, a self-compile is
  unchanged at 0.45 s, and a hello-world program takes 2.5 ms instead of 2.1 ms (it loads code for
  methods it never calls). `kitc`'s code section is about 3.6 MB.
- **Not done yet** (design.md "Precompiled code in built executables"): precompiling only what is
  worth it (a body without code is already compiled on first call, but the walk still makes it at
  startup), prelinking and `mmap`ing the code instead of copying and patching it, and tree shaking
  of the walk.

### Error values

A fallible body ([ir.md](ir.md#error-values)) returns its result as any body does and says in `rdx`
whether it failed: `ret` clears it (`xor edx, edx`), `ret.err %e` loads the error into it. No other
body touches `rdx` for this, which is why fallibility is part of a signature.

A `.try` call tests `rdx` as soon as the callee returns, before the result is taken (copying a
struct result uses `rdx`). The success path falls through or jumps to the ok block; the error path
is out of line, stores `rdx` in the error register's slot, where the collector finds it, and jumps
to the error block. The call ends its block, so the frame's `pc` during it is the call itself
rather than the next instruction.

The result is written on the ok edge only and the error on the other, which liveness, definite
assignment and SSA all follow (`edge_def` in [analysis.h](../../src/jit/share/analysis.h); SSA gives
each edge a block of its own for the definition). Inlining a fallible callee needs no test at all:
its `ret` becomes a jump to the ok block and its `ret.err` a jump to the error block.

### Errors and unwinding

A runtime error (a fault) is fatal to the top-level call and returns a message with a kit stack
trace; no `catch` takes it. There is **zero cost on the happy path**: no pending flag, no check
after calls.

- **Escape points.** Compiled code is only ever entered through the C++ **entry trampoline**
  (`Jit::enter`, asm generated at startup). It saves the callee-saved registers, records the native
  `rsp`, and pushes an `EntryRecord {prev, saved rsp, status, frame_base}` on the `JitContext`.
  Entries nest: host `call()` → compiled code → slow-call stub → native → `call()` ... Each entry
  trampoline is an escape point; the innermost one is `ctx->entry`.
- **Raising.** Each error site in compiled code (null, bounds, division by zero, bad cast, negative
  length, OOM, stack overflow, unresolvable call) jumps to an out-of-line stub that calls
  the raise helper `h_raise(ctx, kind, instr)`. It sets the top frame's `pc` to the faulting
  instruction, reads the operands it needs from the frame's slots (index and length, the object of a
  failed cast), formats the message and the `at fn (file:line:column)` lines for the frames above the
  innermost entry, resets `frame_top` to the entry's `frame_base`, then restores the saved `rsp` and
  returns the error through the entry trampoline (like `longjmp`; under ASan it first calls
  `__asan_handle_no_return`). The only C++ frame skipped is `h_raise` itself, which holds no
  objects with destructors at that point.
- **No C++ frames are jumped over.** C++ code that runs between two compiled regions (natives,
  `h_slow_call`) never gets unwound by a jump: an error inside it returns normally to the slow-call
  stub as a status (the message in `JitImpl::pending`), and the stub (asm) calls `h_raise` with kind
  "pending", which appends the compiled frames' trace and unwinds as above. The message is thus
  assembled layer by layer in stack order.
- **`exitProcess`** uses the non-returning `exit` intrinsic. Its code table stub requests VM exit
  and unwinds directly through the pending exit path. Every layer unwinds to its entry and the
  host `call()` returns. The signal is explicit (`Jit::enter` returns `nullopt`), not the sticky
  exit code, so a `Vm` called again after an exit runs normally.

### Exceptions

`throw` and handlers are described in [ir.md](ir.md#exceptions). Compiled code carries nothing for
them outside cold paths: `throw` spills the register cache and calls `h_throw`, and the handler
ranges stay in the IR. The unwinder is in `src/jit/share/exceptions.cpp`.

- **Faults.** `h_raise` turns a fault into an object of a std class (`NullPointerException`,
  `ArithmeticException`, `IndexOutOfBoundsException`, `ClassCastException`,
  `IllegalStateException`, `PanicException`), if the module has it and something would catch it: a
  handler of a frame above `frame_base`, or the code around a nested entry. Otherwise it is the
  plain error above and nothing is allocated. Out of memory, stack overflow, unresolvable calls
  and other natives' errors are never exceptions.
- **Stack traces.** A thrown object with an empty `String` field `stackTrace` gets the trace of the
  frames; a rethrown one keeps what it has.

- **Finding the handler.** `h_throw` walks the frames from the top down to the innermost entry's
  `frame_base`. A frame's `pc` gives its block; the first handler of its function that covers the
  block and takes the object's class wins (`FnBody::handler_mt`, per instantiation).
- **Finding the machine code.** An activation may run any compilation of its body (tiers, OSR,
  precompiled, shared generic code), so it is not looked up by body. Each activation takes exactly
  16 bytes of native stack (return address and pushed `r15`), so frame `k` above `frame_base` has
  `rsp = saved_rsp - 16 * (k + 1)`, and the word below it is the return address of the call it is
  making, which lies inside its code. `JitImpl::handler_code` maps each block of code that has
  handlers to the offsets of its handler blocks. A `leaf_no_frame` body takes 8 bytes, but it
  calls nothing and cannot raise an exception; a function with handlers or `throw` keeps a frame.
- **Resuming.** The unwinder writes the object to the handler's register, drops the frames above,
  and the `resume` stub sets `rsp`, `rbx` (the frame's slots), `r15` and the fixed registers and
  jumps to the handler block. Nothing else is restored: the register cache is empty at a block
  start, and a function with handlers keeps no loop registers over its handler blocks.
- **Slots at the raise.** A handler reads frame slots, so a register it may read
  (`BodyAnalysis::handler_live`) counts as used past every instruction, since any may fault, and is
  written back before each one (`BodyCompiler::write_back`; fault stubs spill nothing). It is also
  live throughout the covered range, so the collector keeps it and updates it. A function with
  handlers zeroes all its ref slots on entry, because a fault allocates with its frame still live.
- **Optimizations.** Functions with handlers are not rewritten in SSA form and take part in no
  inlining, neither as caller nor as callee. A function that only throws can be inlined, since the
  frame it leaves out changes neither the handler found nor the frames that resume (the trace of an
  uncaught exception lists the merged callee as it does for errors).
- **Native boundaries.** No C++ frame is jumped over. An exception that reaches an entry made by a
  native ends that entry with its message and trace, like an error, and keeps the object rooted
  (`JitImpl::thrown`). If the native returns that message (possibly with context around it) as its
  own error, the slow-call stub's raise re-throws the same object in the outer entry, where `catch`
  works as usual. A native that returns success or a different error has handled it.
- **GC.** The only allocations on the way are the trace of a thrown object, held in a handle
  meanwhile, and the object and strings of a fault, made after the frames above the handler's are
  dropped. After that nothing allocates until the object is in the handler's register (or in
  `thrown`, which is a root).
- **Precompiled code** records the handler offsets of each code block (`CodeBlock::handlers`).

### Integration

- `Vm(module, heap_options, jit_options)`; `JitOptions{dump, precompiled, tier_calls, tier_loops, t1_calls, t1_loops}`.
  `KIT_JIT_DUMP=<fn name|*>` prints the asmjit listing of each compiled body to stderr.
- **Log:** `KIT_LOG=jit` or `kit run --log jit` (`JitOptions::log`; combine with the GC's: `--log gc,jit`)
  prints a stamped line per `compile NAME tier N (BYTES bytes, ...)` (tier 2 with bets is the resume
  target of failed ones; tier 3 notes its bets and loops kept in registers), `inline` (calls merged),
  `deopt` (which bet, and whether the body went back to tier 1), `osr` (tier change of a running
  activation) and `loaded N precompiled bodies`, then a `summary` of `JitStats` at exit. Unlike
  `KIT_JIT_DUMP` it does not change which code runs.

### Testing

- `tests/jit/`: targeted tests per op family and edge cases (i32 wrap, `INT_MIN / -1`, shift
  masking, f64→int saturation and NaN, u8 truncation), generics with several instantiations,
  virtual/interface calls, errors and traces, GC during deep recursion with refs in many frames,
  `Process.exit`, loops, inline `new`/`array.new.*` and `Heap::stats()`, inline
  `call.iface`/`is.type`/`cast`, fused branches, register-cache eviction/aliasing,
  selective zeroing, `leaf_no_frame` faults/overflows and precompiled code.
- `jit_tier_up` runs a broad set of programs with many combinations of tier-up thresholds (T0 to
  T1 and T1 to tier 2) and requires the same outcome as without tier-up, including errors in the
  middle of an OSR'd loop, `Process.exit` and GC stress, and checks the counters of tiering and
  OSR. `jit_profile` checks what T1 recorded (receiver classes, overflow into `other`, branch
  counts). Running the whole suite with `KIT_TIER_CALLS=0 KIT_TIER_LOOPS=0 KIT_T1_CALLS=0
  KIT_T1_LOOPS=0` (or small numbers) is a good stress test of the mechanism.
- **Recorded outcomes** (`tests/outcome.h`): what each of these calls does (result, output, error
  with its trace, exit code) is compared with `tests/expected/vm/<test>.txt`. The records were first
  written from the interpreter. `KIT_UPDATE_OUTCOMES=1` rewrites them; review the diff.
- ctest also runs the unit suite under GC stress and `self_host_bootstrap`. Both the Debug build
  and `build/asan` stay green. JIT code is not instrumented, but the helpers, the runtime and the
  heap poisoning are.

## Phases

1. **[x] J1 — Correctness.** Non-moving Task stacks (interpreter moved onto them). `src/jit/`:
   every quickened op compiled (helpers for the rare or complex ones), code table and slow-call
   stub, mixed mode in both directions, call-count threshold, the error path above, `KIT_JIT`,
   `KIT_JIT_THRESHOLD`, `KIT_JIT_DUMP`, `--jit`/`--no-jit`, `tests/jit/` and the twins. Default stays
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
     The frame push stores all six `Frame` fields and zeroes every register; `call.iface`,
     `new`, `array.new`, `is.type`/`cast` always call helpers. x86-64 SysV only.
2. **[x] J2 — Performance.** Inline bump-pointer allocation (`new <= 128 B`, `array.new.* <= 2048 B`,
   `Heap::AllocState`), inline `call.iface` (`MethodTable` `dispatch_ids_off`/`itables_fast`),
   inline `is.type`/`cast` (single-MT check for leaf classes/arrays, parent walk, `itables_fast` scan),
   32-byte `Task::Frame` + pointer `frame_top`/`frame_end` + `leaf_no_frame` frame elision, selective
   local-slot zeroing (definite assignment + safepoint refs), fused `br` (`cmp`/`is.type`/`not`),
   6-reg intra-block GP cache with non-null tracking and single-pred fallthrough inheritance, and
   loop-header OSR (`KIT_JIT_OSR_THRESHOLD`). Done; notes:
   - **kitc self-compile (Release, `stage/current/kitc.kimg`):** interpreter `1.12–1.17 s`; J1
     baseline (`stage/current/kitc`, threshold 100) `0.37–0.38 s`; J2 reaches **`0.26 s`** at default
     thresholds (`30 / 200`, `user 0.20–0.21 s`), `0.26–0.27 s` at `100 / 500`, and `0.25 s` at `0 / 0`,
     meeting the `< 0.3 s` target. Default `30 / 200` compiles `0` bodies on trivial scripts
     (`examples/hello.kit`) and `690` bodies (`869 KB`) on `kitc`.
   - **Compute examples (Release, J2 defaults vs interpreter):** `fib.kit 36` `0.25 s` vs `2.63 s`;
     `primes.kit 200000` `0.01 s` vs `0.07 s`; `binary_trees.kir 14` `0.05 s` vs `0.25 s`;
     `collatz.kit 200000` `0.43 s` vs `0.84 s`.
   - **Debug CTest timing:** `self_host_bootstrap_jit` `5.85 s` (vs `43.59 s` interpreted) and
     `kit_tests_kitc_jit` `43.70 s` (vs `164.54 s` interpreted).
   - **`perf` on Release J2 self-compile (`30 / 200`):** all J1 helper hotspots (`h_new`, `h_new_array`,
     `h_dispatch`, `jit_is_subtype`) dropped to `0%`; remaining time is `[JIT]` `36.8%`, kernel/page
     faults `[unknown]` `29.4%`, `kit` `25.9%` (GC `~13.6%`, `Interpreter::execute` `1.9%`,
     compile/asmjit `< ~2%`), and `libc.so.6` `7.9%` (`__memmove` in GC `4.85%`).
   - **Remaining gaps:** native-stack check for cold interpreted recursion (same caveat as J1),
     absolute runtime addresses via `emit_runtime_ptr()`, and x86-64 SysV only.
3. **[x] J3 — JIT by default.** Flipped the default (`KIT_JIT=0` / `--no-jit` force the
   interpreter), switched CTest twins to `_interp` plus `kit_tests_jit0*`, removed the frozen C++
   front end (`src/front/`) in favor of embedded `kitc.kimg` bootstrapped from `bootstrap/kitc.kir`,
   and updated README/CLAUDE/ir/language docs. Done.

Not covered by J1–J3: safepoint polls for green threads and a native stack per Task.

## Plan: the tiers

**Generic instantiations share baseline code** ([below](#shared-generic-code)). Use the existing template compiler and tiering machinery; do not wait for
the rest of K8 or offline PGO. Each step keeps both trees green.

1. **[x] K1 — Compile every body.** Compiled code runs anything, so nothing needs the
   interpreter. Compiled code now does lazy global initialization itself (a flag test, only for
   globals not ready at compile time; the out-of-line path saves the register cache and calls the
   initializer like any body), and failing to compile is fatal.
2. **[x] K2 — No interpreter.** First `kitrt` dropped the `switch` loop; then `kit` did too
   (2026-12-11), along with `--jit`/`--no-jit`, `KIT_JIT`, the tier-up thresholds and OSR.
3. **[x] K3 — Counters and tier-up in compiled code** (2026-12-11; "Counters, tier-up and OSR"
   above). The consumer is a counter-free recompile; T1 replaces it.
4. **[x] K4 — Relocatable code** (done before K3).
5. **[x] K5 — `kit build` precompiles T0** (done before K3; "Precompiled code" above). When K3 adds
   counters, precompiled code carries them too (it does).
6. **[x] K6 — T1** (2026-12-11): receiver and branch profiles ("T1: profiling" above). Null profiles
   of type tests are still to do.
7. **[x] K7 — Deopt** (2026-12-11): entry points into baseline code at each guard, invalidation, back
   to T1 ("Deoptimization and tier 3" above).
8. **[~] K8 — T2:** guarded tier 3 (speculative devirtualization and branch pruning), inlining of
   small direct calls, and in-memory SSA with constant folding and null/bounds-check elision are
   done ([jit-optimizations.md](jit-optimizations.md)).
   **Still to do (K8b):** cross-block register allocation over SSA, inlining of guarded virtual
   calls with deopt inside inlined code, struct SROA, escape analysis, and more guard kinds
   (types, nulls, bounds).

### Shared generic code

Implemented 2026-12-14 (IR v2 P3.5). Instantiations of a generic function keep their own body ID,
MethodTable slots, call targets, frame RefMap, counters and profile. **Code** of every tier is
shared, so `ArrayList<String>.get` and `ArrayList<User>.get` are two bodies that run one copy, cold
or hot.

**How a body is compiled.** A generic body's code holds no address or ID of that body. Everything
it needs from the instantiation (MethodTables, pcs, string literals, closure singletons, counters,
profile cells, callee and closure body IDs, and the receiver class and target a tier 3 bet checks)
is in a **pool**, one word per `PoolSlot`, which mirrors a relocation
(`reloc_value(body, kind, a, b)`). The frame's fourth word points at the activation's pool. Only
runtime helper addresses stay immediates. Non-generic bodies are compiled as before.

Every compilation of a body has its own pool, kept as long as the body: after a deopt a tier can be
compiled again while activations still run the old code. `FrameBody::entry_pool[tier]` and
`entry_frame[tier]` (the body, or its view) are what a new activation takes; OSR and deopt give a
running frame the pool of the code it moves into (`FnBody::deopt_pools` for the latter).

**The context.** Every call enters a body with its ID in `eax`: direct, virtual, interface and
closure calls, global initializers, the entry trampoline and the slow-call stub. The prologue looks
the ID up in `JitContext::bodies` and stores the body and its pool in the frame. A leaf without a
frame pushes both on the machine stack, and its error stubs build the frame from them. Code with
bets, and the baseline it resumes in, always has a frame.

**The rule.** Two compilations are one piece of code when the function, the tier, the list of pool
slots and **the bytes** are all equal. There is no separate description of which types are
compatible: a different field offset, width, signedness, GC map or type-test form gives different
bytes. So references share with each other, `size` can share across primitives and references, and
`Int` and `UInt` `get` share while their ordered comparisons would not. Each body is still compiled
before the comparison, so sharing saves code, not compile time.

**Precompiled code.** `kit build` does the same over the bodies of `Vm::load_reachable`. The code
section (version 3) holds each block once, and per body its function, closed arguments, block and
pool slots. A block that more than one body runs may only relocate helpers; the reader rejects
anything else. Lazy compilation past the reachability walk shares among itself, not with the
precompiled blocks (registering them cost about 13 ms per `kit` start).

**Tiers 2 and 3.** Each instantiation still warms up, profiles, inlines and bets on its own; only
the resulting code is compared. Two tier 3 compilations share when they bet at the same places,
even on different receiver classes, since those are pool values. `KIT_SHARE=0` turns sharing off.
Tests: `tests/jit/sharing.cpp`.

On the self-hosted compiler, 2477 of 4221 precompiled bodies reuse another's block, its built
executable went from 12.65 MB to 10.25 MB, the code generated while it compiles itself went from
3.85 MB to 3.53 MB, and compiling itself takes the same time.

**Not done:**
- A body is compiled before it can be compared, so a hot instantiation still costs compile time
  even when its code turns out to exist already.
- Code that differs only in baked constants a pool could supply (a struct's size, a field offset)
  is not shared.
- Type arguments are the only difference considered: two unrelated functions with equal bytes are
  compiled and kept apart.
