# JIT optimizations

The catalog of JIT optimizations: what exists and where it lives, how to switch it off, and what is
planned. Mechanisms (tiers, deoptimization, OSR, SSA construction, inlining views) are in
[jit.md](jit.md). Status of the overall work is in [roadmap.md](../roadmap.md). When an optimization
lands, move its row to Done with its test.

Where code comes from: **T0** templates, **T1** templates plus profiling, **T2** templates without
counters (the baseline that failed guards resume in), **T3** the optimized tier (guards, inlining, SSA).
"All tiers" means the template compiler (`src/jit/cpu/x64/body_compiler.*`); "T2/T3 views" means code
made from a view of the body (`src/jit/inliner.cpp`, `src/jit/ssa.cpp`).

## Done

### Template compiler (all tiers)

| Optimization | What it does | Test |
|---|---|---|
| Inline allocation | `new` (<= 128 B) and `array.new.*` (<= 2048 B) bump-allocate inline; helper call only on overflow | `jit_*` heap tests, GC stress |
| Inline dispatch | `call.iface` reads the receiver's table of interface slots by the slot's color (selector coloring, `link_dispatch`) | `jit_*`, `trait_dispatch_*` |
| Uniform trait fields | a trait getter or setter that every implementor stores at one offset is a field load or store, not a call (`JitOptions::uniform_fields`) | `trait_dispatch_uniform_*` |
| Inline type tests | `is.type` / `cast`: one MethodTable compare for classes and arrays, parent walk, itable scan | `jit_*` |
| Frame elision | leaf bodies with no safepoint and no C++ helper call get no frame (`leaf_no_frame`) | `jit_*` |
| Selective zeroing | only locals that may be read before written (and ref slots, when a safepoint exists) are zeroed | `jit_*` |
| Block-local register cache | six GP registers cache IR registers inside a block, with non-null tracking | `jit_*` |
| Fused branches | a compare, `is.type` or `not` feeds the branch directly; SSA moves a compare past independent pure instructions to expose this. Integer guards use the flags | `jit_scheduled_compare_and_pinned_overwrite` |
| Constant div / rem | by an immediate: shifts for powers of two, magic-number multiply otherwise (no `idiv`); not for 0, 1, -1, the minimum | `jit_const_arith` |
| Constant mul and lea | by 2^k: `shl`; by 3, 5, 9: `lea`; three-operand `add` / `sub` without a `mov` | `jit_const_arith` |
| Loop registers | hot integers and read-only reference inputs of a safepoint-free loop stay in `r8`..`r10` across reference loads, stores, comparisons and cold exits. `KIT_PIN=0` turns it off | `jit_pinned_loops`, `jit_pinned_reference_load`, `jit_pinned_reference_stores` |
| Compare with zero | `cmp r, 0` is emitted as `test r, r` | `jit_*` |
| Loop header alignment | pinned-loop headers are 16-byte aligned (an identical loop body otherwise swung by 20% with its start address) | benchmarks |

### Tiering and speculation (T2/T3)

| Optimization | What it does | Switch | Test |
|---|---|---|---|
| OSR | a running T0/T1 activation enters newer code at a loop header, including SSA views (through a register map) | thresholds | `jit_tier_up`, `jit_inline`, `jit_ssa_fold` |
| Exact trait calls | final concrete receiver, known allocation, or a sole concrete implementor: a direct call with the null check kept | T2/T3 | `trait_dispatch_exact_receivers` |
| Guarded devirtualization | `call.iface` seen with one receiver class: compare MethodTable, direct call | `KIT_BET_SAMPLES` | `jit_deopt` |
| Branch pruning | a `br` that always went one way: the other edge is a deopt | `KIT_BET_SAMPLES` | `jit_deopt` |
| Inlining | small direct callees, including generic instantiations (<= 40 instructions, <= 200 per body), merged into a view | `KIT_INLINE=0`, `KIT_INLINE_MAX` | `jit_inline`, `jit_generic_inlining`, `jit_inline_cold_generic_call` |
| Nested and exact-receiver inlining | in a body without loops, up to three more rounds of inline + SSA: the calls the merged code brings, and `call.iface`s whose receiver SSA proved to be a fresh or immortal object (`FnBody::exact_receiver`). Trait property accessors on a `new C` become `field.store` / `field.load` that SSA sees. Stack traces keep a frame per inlined call (`InlineScope::parent`) | `KIT_INLINE=0` | `trait_dispatch_exact_receivers`, `jit_tier_up` |

### SSA (T2/T3 views; on by default)

| Optimization | What it does | Switch | Test |
|---|---|---|---|
| Copy propagation, phi merging | `mov`s and phis with one distinct argument disappear | `KIT_SSA=0` | `ssa_construction` |
| Local value numbering | identical pure binary expressions and array lengths reused within a block; field and element loads also need no intervening memory effect | `KIT_SSA=0` | `jit_ssa_local_value_numbering` |
| Store-to-load forwarding | a load of `o.f` after a store to `o.f` (same object, looking through copies) is the stored value. A field store kills only loads of that field; calls, allocations and array stores kill all loads. Tables follow the dominator tree into single-predecessor blocks | `KIT_SSA=0` | `jit_ssa_store_to_load_forwarding` |
| Dead code | unread pure instructions are removed; anything that can trap or has effects stays | `KIT_SSA=0` | `ssa_construction` |
| Register sharing | registers assigned by interference and coloring, preferring a copy's source, so views often need fewer registers | `KIT_SSA=0` | `jit_inline` |
| Constant folding | i32 / i64 operations on constants evaluated (never one that traps); a constant second operand becomes an immediate, which feeds strength reduction and immediate compares | `KIT_SSA=0` | `jit_ssa_fold` |
| Identities | `x + 0`, `x * 1`, `x & -1`, `x << 0`, ... become copies; `x * 0`, `x & 0` become constants | `KIT_SSA=0` | `jit_ssa_fold` |
| Branch folding | a `br` on a constant becomes a `jmp`; the dead edge, its phi arguments and the blocks only it reached go | `KIT_SSA=0` | `jit_ssa_fold` |
| Null-check elimination | a reference allocated or already dereferenced on every dominating path needs no check (`kNonNull`); `call.iface` receivers count too | `KIT_SSA=0` | `jit_elide_checks` |
| Bounds-check elimination | repeated `(array, index)` accesses, smaller nonnegative constant indices, `i - 1` for proven positive in-range counters, `while (i < a.size)` loops, and the counted `for (i in 0..<a.size)` loops the front end emits (`kInBounds`) | `KIT_SSA=0` | `jit_elide_checks` |
| Loop-invariant code motion | nontrapping i32 / i64 arithmetic, array lengths and stable integer field loads move to an existing preheader; OSR rebuilds the results from the original frame | `KIT_SSA=0` | `jit_ssa_loop_invariants` |

`KIT_LOG=jit` shows, per compile, the loops kept in registers and the counts of reused expressions and
loads, hoisted instructions and elided checks. `KIT_JIT_DUMP=<fn|*>` prints the machine code.

[`tools/bench.py`](../../tools/bench.py) times the benchmarks as built executables, on a release build
(`make release`): tier 0 alone, `KIT_AOT_OPT=1`, and with the C++ JIT's tiers. It fails if the modes do not
print the same. `tools/bench.py licm ssa` runs those two.

To profile, run the program with `KIT_PERF_MAP=1`, which lets `perf` name compiled code:
`KIT_PERF_MAP=1 perf record -o /tmp/perf.data PROGRAM` and `perf report -i /tmp/perf.data`. It needs
`kernel.perf_event_paranoid` of 1 or less. Kit frames do not chain through `rbp`, so `perf record -g` gives no
call stacks in Kit code.

To run one by hand, `build/kit build --image-only FILE -o OUT.kimg` and `build/release/kitrt --image OUT.kimg -- N`.
Checksums of `tests/benchmarks/`, and what to look for:

- `ssa.kit`, N = 20000000: checksum `1263141715`.
- `licm.kit`, N = 50000000: checksum `1415964608`; expects an OSR entry into optimized code.
- `collections.kit`, N = 20000000: checksum `-1744967296`; look for `inline sum` in the JIT log.

## Planned

None of these is started unless marked. Each row's **Src** is the .NET performance article the
mechanism comes from (6 = .NET 6, 8 = .NET 8, and so on; articles at
[.NET 6](https://devblogs.microsoft.com/dotnet/performance-improvements-in-net-6/),
[.NET 8](https://devblogs.microsoft.com/dotnet/performance-improvements-in-net-8/),
[.NET 9](https://devblogs.microsoft.com/dotnet/performance-improvements-in-net-9/),
[.NET 10](https://devblogs.microsoft.com/dotnet/performance-improvements-in-net-10/),
[.NET 11](https://devblogs.microsoft.com/dotnet/performance-improvements-in-net-11/)).
"review" marks ideas from a review of this catalog, not from the articles.

### Cheap

| Optimization | Idea | Needs | Src |
|---|---|---|---|
| Wider range facts for checks and branches | `a[i + 1]`, `indices`, steps other than 1, reverse loops; unsigned guards imply non-negative ranges; `!=` tightens intervals; `len - k`; `a[0]` implies `len >= 1`; switch-case facts; narrow-type ranges; trap-derived facts (divisor non-zero, `len >= 0` after a successful allocation); propagation through phis and loops. Today this is pattern matching on i32, not a range lattice | `elide_checks` (more patterns); load CSE first, so repeated `data.len` loads share a value; wrapping arithmetic needs care | 6, 8, 9, 10, 11 |
| Check and length-load DCE | remove repeated null and length checks and dead `array.len` loads after a non-null proof. Only the safe subset: widening one guard can trap before intervening effects or report a different index | `elide_checks` | 8, 11 |
| Branch, bit and range peepholes | equality chains to unsigned range tests (`(uint)(c - '0') <= 9`); `(mask & (1 << x)) != 0` to `bt` (check shift semantics); compare reuse across phis and copies; redundant cast and negation cleanup | fused-compare emitter, SSA passes | 6, 8, 9, 10, 11 |
| CFG cleanup | unreachable-block sweep, jump threading, trivial-block bypass, tail merging, pruning of never-returning calls and traps. Keep error traces and deopt mappings | branch folding (done) | 10, 11 |
| Tier-0 folding and intrinsics | constant compares, branches and identities in T0, sharing fold rules with SSA; simple box elimination in cold code. Keep T0 compile time and size small | fold rules | 8, 9, 11 |
| Inliner policy | hotness-weighted cost model, constant-argument awareness, switch-containing callees, tiny stdlib wrappers, a second inlining pass after type refinement; harden the code-size budget | size-limited inliner and scope chain (both done) | 6, 8, 9, 10, 11 |
| Rejection counts and benchmark set | count why bodies are rejected from inlining or SSA; a benchmark set (self-compile, list and map loops, virtual and closure calls, `Int?`) to measure against | `JitStats` | review |

### Medium

| Optimization | Idea | Needs | Src |
|---|---|---|---|
| Cross-block common subexpressions and redundant loads | reuse dominating values across blocks | memory effects at joins; OSR live-in coverage | 6, 10, 11 |
| Loop canonicalization | preheaders, single latch, loop nests, induction variables, exit and entry edges; built from `find_regions`' natural-loop discovery on SSA and dominators. The foundation for most loop work below | SSA and dominators (both done) | 6, 9, 10, 11 |
| Extend loop-invariant code motion | loops with several back edges or no dedicated preheader; field reads across unrelated stores; invariant array lengths | loop canonicalization; edge splitting; alias analysis | 6, 8, 10 |
| Loop registers for more loops | `f64` in `xmm`; mutable references (reload after safepoints); loops with calls (callee-saved registers). Independent slices, in that order | emitter; GC maps | 6 |
| Wide registers in SSA and inlining | let SSA, the inliner and loop pinning carry wide registers (value optionals first) as opaque, unrenamed storage. Today `has_wide()` (value optionals included) disables all three for the whole body | review | review |
| Inline guarded calls | inline the bet target behind the receiver guard, with deopt inside the inlined code; closure calls (`closure.call`, including captures) the same way. A CFG diamond rather than deopt resume: an inlined call has nothing to resume at | inliner; deopt metadata for inlined frames; monomorphic first | 6, 8, 9, 11 |
| Nested inlining and callee bets | bets on a callee's own branches and receivers, and per-site profiles inside inlined and shared code. Nesting itself is done | inliner; profile per inlined site | 8, 9, 10, 11 |
| Profile resilience | instrument views and callee sites; handle partial or OSR-derived profiles; keep site identity across inlining and deopt | site identity with the callee-bets row | 10, 11 |
| Richer profiles | top-N receiver types (the `Profile` records four), `is.type` / `cast` input types, switch-case counts, later length and value profiles. Extends `plan_bets`; polymorphic bets only after measuring | `Profile` | 6, 8, 9, 10, 11 |
| Null profiles | record nulls seen at type tests, so tier 3 can bet on non-null | `Profile` | |
| Type-test elimination | `is.type` / `cast` on a value whose class is known: after `new`, after a dominating test; propagate exact class facts through phis, merges and spills; fold known-null casts | `elide_checks`-like walk | 6, 8, 9, 10, 11 |
| Interface and generic dispatch specialization | compact interface maps, exact array-interface checks, exhaustive dispatch for small interfaces, faster GVM target resolution. Defer until measured | `itables_fast`, `gvm_ids` | 6, 8, 9, 11 |
| Conditional select | small diamonds and boolean selects to `cmov`. Never speculate a trapping load, a call or an effect. No measured problem yet | measurement | 8, 11 |
| Profile-guided block layout | hot fallthrough, cold error and guard blocks out of line, loop-aware order, from T1 edge weights. Defer until measured; keep trace and deopt locations | T1 profile | 10, 11 |
| Wide zeroing and copy | SSE or AVX stores for inline allocation, array initialization and local zeroing; overlapping last store. Reference slots stay scalar and barrier-aware | inline allocation; selective zeroing (both done) | 8, 9, 11 |
| Cold-path outlining and static-init fast path | out-of-line messages for traps (error stubs are already out of line); drop the ready-flag test of a global once its initialization is proven | proven initialization | 6, 8, 10 |
| Constant string and array contents | fold `const.str` length, bytes, equality and switch dispatch after inlining; fold math and bit intrinsics | a constant-content representation; intrinsic table | 6, 8, 11 |
| Small-loop unrolling | unroll constant-trip loops, or drop loops that run at most once. Lower priority than versioning and induction variables | trip-count and range facts | 6, 10 |

### Large

| Optimization | Idea | Needs | Src |
|---|---|---|---|
| Register allocation across blocks | allocate over the SSA view with linear scan or coloring; spill at safepoints and guards so `RefMap` and deopt keep working | a backend that consumes SSA, not the template compiler | 6, 10, 11 |
| Bounds-check hoisting and loop versioning | check once before a loop what the loop can prove; a guarded unchecked loop plus a checked slow path for loops not tied to `array.len` (`count`-bounded list loops). The slow path must keep exact partial-write and error behavior | loop canonicalization; OSR coverage; inlining | 6, 8, 9, 10, 11 |
| Loop strength reduction | `base + i * scale` replaced by pointer or offset induction variables; widen IVs; downward counting where valid. Derived pointers would need byrefs, which mark a body wide. Low gain: array access already uses scaled addressing | loop canonicalization; byref rules | 6, 9, 10, 11 |
| Escape analysis and scalar replacement | objects, closures, boxes and enumerators that do not escape become registers, intraprocedurally first. Also stack allocation of non-escaping arrays, and the variant that does this only on a guarded fast path | inlining, SSA, GC and deopt roots | 9, 10, 11 |
| Struct SSA and SROA | enable structs and byrefs in SSA and inlining; promote fields to SSA values; remove whole-struct copies. Structs and byrefs are baseline-only today; do the roadmap's struct safety fixes first | byref alias rules; GC-aware frame handling | 6, 8, 11 |
| Write-barrier elision | skip barriers for frame, stack, non-GC and image destinations; bulk barrier for multi-reference struct copies. The barrier already exits early for non-old destinations, so the gain is small. Revisit after struct SSA | struct SSA | 8, 9, 10, 11 |
| Vectorization | vectorize simple counted loops over arrays | bounds-check elimination; alias and alignment facts; vector IR and emitter | 6, 8, 9, 10, 11 |
| Profile-guided builds | precompile T3 for hot bodies from a saved profile (`kit build --pgo`). Measured JIT startup savings are small, so this is for steady-state speed | profile format; the image's code section ([design.md](../design/design.md)) | 6, 8, 9, 10 |
| Build-time preinitialization | evaluate allowlisted global initializers at build time and bake initialized data and ready flags into the image; enables folding | image data and relocation support | 9, 10 |
| Readonly and initialized-global proofs | no read before initialization or escape for `readonly` fields; frozen initialized globals. Array lengths are already immutable and can be CSE'd across calls without this proof | the construction design ([construction.md](../design/construction.md)) | 6, 8, 9, 10 |

### Constraints

From the review of the catalog:

- OSR breaks CSE, LICM and versioning unless every hoisted or precomputed value is covered by
  `osr_in` or rematerialized. `ssa_view` fills the view's frame only from `osr_in`, and `hot()` zeroes the
  rest. No miscompile is known, but the planned loop work needs a coverage check and rematerialization
  stubs. Dropping the header loses the win for single-call hot loops.
- Branch bets do not help SSA: a view keeps both edges, so range facts and load CSE are still killed by
  cold paths. Guards that SSA can see are a separate missing capability.
- Load CSE must precede wider range facts: bounds checks match the same SSA value for the array, and a
  reloaded `this.data` is a new value each time.

## Decisions

- The stored IR stays non-SSA. SSA exists in memory only (decision of 2026-12-11).
- SSA is on by default (decision of 2026-12-12). `KIT_SSA=0` stays as the oracle the tests compare
  with. New optimizations are written for the SSA side only.
- Checks are removed only when a dominating instruction proves them. There is no speculation on nulls or
  bounds yet. A removal that needs a runtime guard goes through deopt ([jit.md](jit.md#deoptimization-and-tier-3)).
- Not applicable: array covariance checks (arrays are invariant); nullable boxing (optionals are unboxed,
  so only explicit `Any` boxes remain for escape analysis).
- Not for the JIT catalog: tree shaking and deduplication of unused bodies and stubs (roadmap M5,
  `compiler/image/TreeShake.kit`); BCL algorithm rewrites (stdlib work).
- Deferred until the language or runtime has the prerequisite:
  - SIMD and ISA-specific code (AVX2, AVX-512, Arm64, SVE, BMI2) needs a vector model and CPU feature
    dispatch; only narrow zero, copy and store-combining pieces are near-term.
  - Checked-arithmetic overflow elimination needs checked arithmetic (not started).
  - Moving hot runtime helpers into managed code waits on the ABI work. Raise, unwinding and the slow-call
    stub stay native.
  - Exception-handler cloning and `try`/`finally` improvements.
  - Continuation-based async lowering: not planned, since the concurrency plan is stackful green threads.
