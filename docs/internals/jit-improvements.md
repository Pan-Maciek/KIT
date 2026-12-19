# KIT JIT improvement plan

Ranked candidate backlog inspired by the .NET performance articles:

- [Performance improvements in .NET 6](https://devblogs.microsoft.com/dotnet/performance-improvements-in-net-6/)
- [Performance improvements in .NET 8](https://devblogs.microsoft.com/dotnet/performance-improvements-in-net-8/)
- [Performance improvements in .NET 9](https://devblogs.microsoft.com/dotnet/performance-improvements-in-net-9/)
- [Performance improvements in .NET 10](https://devblogs.microsoft.com/dotnet/performance-improvements-in-net-10/)
- [Performance improvements in .NET 11](https://devblogs.microsoft.com/dotnet/performance-improvements-in-net-11/)

The list is filtered for KIT's architecture: a closed-world, self-contained image; typed,
register-based non-SSA IR; T0/T1 template JIT with profiling; T2/T3 with deoptimization,
guards, in-memory SSA, and small direct-call inlining; reified generics with shared generic
code; invariant arrays; structs/byrefs currently in baseline code only. It complements the
current implementation catalog in [jit-optimizations.md](jit-optimizations.md) and the tier
design in [jit.md](jit.md).

A review by Claude Sonnet 5.5 corrected several estimates and dependencies and proposed the
revised implementation order below. The overall order of work remains owned by
[roadmap.md](../roadmap.md); this file is the ranked candidate catalog.

**Already present in KIT (not ranked below):** tiering/T0-T3, OSR, deoptimization,
branch/receiver profiles, guarded monomorphic devirtualization, branch pruning, small
direct-call inlining, in-memory SSA, copy propagation, DCE, constant folding/immediates/
identities, basic null/bounds-check elimination, pinned integer loop registers, inline
allocation/dispatch/type tests, constant division/multiplication strength reduction, and
shared generic code.

## Ranking

Ordered by expected payoff for effort. Difficulty and gain assume KIT's existing
architecture. "Src" is the .NET article version(s) the mechanism comes from. Difficulty
ranges from Easy through Medium and Hard to Very Hard; gain from Low through Medium to High.

| # | Optimization | Src | Difficulty | Gain | KIT fit / prerequisites |
|---:|---|---|---|---|---|
| 1 | **Wider SSA range/assertion facts for checks and branches** — unsigned guards imply non-negative ranges, `!=` tightens intervals, `len - k`, `a[0]` implies `len >= 1`, switch-case facts, narrow-type ranges, trap-derived facts (`div/rem` divisor non-zero, successful allocation `len >= 0`), modulo/bit/shift ranges, propagation through phis and loops | 6,8,9,10,11 | Medium | Medium | Today this is pattern matching on i32, not a full range lattice; wrapping arithmetic needs care. Needs load CSE first so repeated `data.len` loads share a value. `count`-bounded loops need versioning (#9). |
| 2 | **Bounds-check coalescing and check/length-load DCE** — remove repeated length/null checks and dead `array.len` loads after non-null proof; repeated-check removal | 8,11 | Easy (safe subset) | Low-Medium | Keep only the safe subset: widening one guard to cover later accesses can trap before intervening side effects or report a different index. Preserve trap/error ordering. |
| 3 | **SSA value numbering/CSE + redundant load elimination** — pure expression reuse plus field/array/string-length loads across no intervening store/call/safepoint | 6,10,11 | Easy for pure ops; Medium for loads | Low for pure ops; **High** for loads | Needs effect summaries per opcode/call. Load CSE must come before #1; results still go to frame slots until #17. OSR needs live-in coverage. |
| 4 | **Inline guarded virtual/interface/closure calls** — inline the profiled target behind an exact-type guard, with the original call on the slow side | 6,8,9,11 | Medium-Hard | **High** | Use a CFG diamond instead of relying on deopt resume: failed bets resume in tier 2 built from the same view, so an inlined-away `call.virt` has nothing to resume at. One level needs no extra deopt metadata; nesting needs a scope chain for traces. Needs a view-only exact-type test; monomorphic first. |
| 5 | **Closed-world CHA devirtualization/sealing** — mark leaf/no-override/single-implementation types at build time; emit direct calls and fold impossible type tests in T0/precompiled code | 6,8,9 | Easy for no-override; Medium for full CHA | Medium | Split no-override devirtualization from full whole-program CHA: the hierarchy cannot gain subclasses and `has_subclass` exists, so no-override rewriting to `call` is immediately usable by the inliner. Full CHA and metadata roots wait on Design #5. `call.virt` is already inline; the value is enabling inlining. |
| 6 | **Generic inlining, shared-generic GDV, nested/callee bets** — inline generic and stdlib collection code through pools; preserve per-site profiles in shared code; allow inlining inside inlined callees | 8,9,10,11 | Hard | **High** | Direct generic inlining now uses quickened instructions and concrete register types. Nested views and callee profiles still need inline metadata. |
| 7 | **General SSA loop analysis/canonicalization** — preheaders, single latch, loop nests, induction variables, exit/entry edges | 6,9,10,11 | Medium | **High** enabling | Missing foundation for most loop work below; build from `find_regions`' natural-loop discovery on existing SSA/dominators. |
| 8 | **Loop strength reduction/IV optimization** — replace `base + i*scale` recomputation with pointer/offset induction variables; widen IVs; downward counting/inversion where valid | 6,9,10,11 | Hard | Low | Array access already uses scaled addressing (`[arr + rcx*8 + off]`). Derived pointers would need byrefs, which mark the body wide and disable SSA/pinning. Addressing modes and moving GC complicate this. |
| 9 | **Loop versioning/cloning for bounds checks** — guarded unchecked fast loop plus checked slow path for loops not tied directly to `array.len` | 6,8,10,11 | Hard | Medium; High for collections | A bounds check is cheap, and `count`-bounded list loops need versioning because no range fact on `data.len` proves them. Needs #1/#7, OSR, inlining, and a slow path preserving exact partial-write/error behavior. |
| 10 | **LICM** — hoist pure operations, invariant array/string lengths, and proven-invariant field/global loads | 6,8,10 | Medium | Low-Medium now | Hoisted values sit in frame slots until #17; needs loop preheader (#7), effect/alias summaries (#3), and OSR rematerialization. |
| 11 | **If-conversion to `cmov`/conditional select** — small diamonds/ternaries and simple boolean selects | 8,11 | Medium | Low | No measured branch problem yet; must not speculate trapping loads, calls, or side effects. |
| 12 | **Loop registers for more loops** — `f64`/XMM, references reloaded after safepoints, loops with calls using callee-saved registers | 6 | Medium per slice | Medium-High | Extends existing pinned-loop backend; may be superseded by #17. Deliver as independent slices: references, then `f64`, then loops with calls. |
| 13 | **Inliner policy and a second inlining pass** — hotness-weighted cost model, constant-argument awareness, switch-containing callees, tiny stdlib wrappers, optional inline hints; re-inline after devirtualization/type refinement | 6,8,9,10,11 | Easy-Medium | Medium-High | Builds on current size-limited direct inliner; harden code-size budget. Scope-chain support is needed for nested views. |
| 14 | **Richer PGO profile kinds** — top-N receiver types, `is.type`/`cast` input types and null outcomes, switch-case counts, later length/value profiles | 6,8,9,10,11 | Easy-Medium | Medium | `Profile` already records the first four receiver classes; only the planner is monomorphic. Extends `plan_bets`; defer polymorphic bets until measured. |
| 15 | **Readonly/immutability/initialized-global proofs** — sound no-read-before-init/escape proof for `readonly` fields, frozen initialized globals | 6,8,9,10 | Hard | Medium | Depends on the object-construction design; the agreed plan is [initialization.md](../design/initialization.md). Array lengths are already immutable and can be CSE'd across calls now without this proof. |
| 16 | **Profile-guided block layout / hot-cold splitting** — hot fallthrough, cold error/guard blocks out of line, loop-aware RPO | 10,11 | Medium | Medium | Uses T1 edge weights; defer until measurements show a layout problem. Must preserve stack-trace/deopt location semantics. |
| 17 | **Cross-block SSA register allocation** — linear scan/coloring across blocks, spilling at safepoints and guards | 6,10,11 | Very Hard | **High** | Needs a new SSA-consuming backend and spill protocol preserving `RefMap`/deopt. Roadmap gates this on the error-model/ABI design (#6) and green threads. |
| 18 | **Struct SSA + physical promotion/SROA + copy elimination** — enable structs/byrefs in SSA and inlining; promote fields to SSA values; remove whole-struct copies and useless writes | 6,8,11 | Very Hard | **High** | Structs/byrefs are baseline-only today; needs byref alias rules and GC-aware frame handling. Do the roadmap's struct safety fixes first. |
| 19 | **Escape analysis + scalar replacement/stack allocation** — objects, closures, boxes, enumerators; start intraprocedurally | 9,10,11 | Very Hard | **High** | Non-speculative escape analysis needs no deopt materialization because the resume code is the same transformed view; only speculative/conditional form (#34) does. Needs inlining (#4/#6), SSA, GC/deopt roots, and is gated on the ABI design. |
| 20 | **Interface/generic dispatch specialization** — compact interface maps/hash/sorted itables, exact array-interface checks, exhaustive small-interface dispatch, faster GVM target resolution | 6,8,9,11 | Medium | Medium | Uses closed-world hierarchy facts and current `itables_fast`/`gvm_ids` tables; defer until measured. |
| 21 | **Type-test/cast elimination and folding** — propagate exact class facts through phis/merges/spills; fold known-null casts, never-instantiated tests, and generic cast fast paths | 6,8,9,10,11 | Medium | Medium | Extends existing inline type tests and `kNonNull`/branch-fact machinery; defer until measured. |
| 22 | **Branch/bit/range peepholes + compare fusion across SSA** — equality chains to unsigned range/bitmask, `(uint)(c - '0') <= 9`, `(mask & (1<<x)) != 0` to `bt`, compare reuse across phis/copies, redundant cast/negation cleanup | 6,8,9,10,11 | Easy-Medium | Medium | Fits existing fused-compare emitter and SSA passes; verify shift semantics for `bt`. Compare fusion and redundant write-through are immediate cheap wins. |
| 23 | **Write-barrier elision and struct-copy barrier lowering** — skip barriers for frame/stack/non-GC/image destinations; specialize heap vs stack; bulk barrier for multi-ref struct copies; avoid redundant probes | 8,9,10,11 | Medium | Low | The barrier already exits after a short range check for non-old destinations, so the gain is smaller than expected. Revisit after struct SSA (#18). |
| 24 | **Wide zeroing/copy and tail overlap** — SSE/AVX2 stores for inline allocation/array init/local zeroing, tuned `memset`/`memcpy` thresholds, overlapping last full-width store | 8,9,11 | Medium | Low-Medium | Pairs with inline bump allocation and selective zeroing; keep GC reference-slot handling scalar/barrier-aware. Long-term until profiling shows a cost. |
| 25 | **CFG cleanup** — iterative unreachable-block sweep, jump threading, trivial-block bypass, tail merging, never-returning call/trap pruning | 10,11 | Easy-Medium | Low | Cheap win after branch folding/inlining; must preserve error traces and deopt mappings. |
| 26 | **Cold-path outlining and static-init fast path** — out-of-line trap/error helpers, deferred message materialization, eliminate ready-flag tests once initialization is proven | 6,8,10 | Easy-Medium | Medium | KIT already has zero-cost happy-path error stubs; exploit proven initialized globals. Defer until measured. |
| 27 | **Constant string/array contents and intrinsic folding** — fold `const.str` length/byte contents/equality/switch dispatch after inlining; immutable image table reads; math/bit intrinsic folds | 6,8,11 | Medium | Medium | Strings already live in non-moving image data; needs safe constant-content representation and intrinsic table. Defer until measured. |
| 28 | **Embedded PGO / precompiled T3 / profile persistence** — training profile in image, precompile hot methods, share optimized blocks | 6,8,9,10 | Medium-Hard | Low | Measured JIT startup savings are very small. Aligns with planned `kit build --pgo`; roadmap gates this on the ABI design and green threads. |
| 29 | **Profile resilience and instrumentation of inlined code** — instrument views/callee sites, handle partial/OSR-derived profiles, keep site identity across inlining/deopt | 10,11 | Medium | Medium | Site identity for inlined code belongs with #6; depends on #14/#28. |
| 30 | **Tier-0 cheap folding/intrinsics/simple boxing peepholes** — constant compares/branches/identities, hot native recognition, simple box elimination in cold code | 8,9,11 | Easy-Medium | Low-Medium | Keep T0 compile time and code size small; share fold rules with SSA where practical. |
| 31 | **Build-time preinitialization of safe static initializers** — evaluate allowlisted `__kit_init`/global initializers and bake initialized data/ready flags into the image | 9,10 | Medium-Hard | Low | Startup savings measured elsewhere are small; enables some constant folding and tree shaking. Needs image data/relocation support. |
| 32 | **Image tree shaking/code dedup/precompile pruning** — precompile only worthwhile bodies, drop unused methods/slots/stubs, deduplicate identical code/stub templates | 8,9,10 | Medium | Medium | Belongs to roadmap Wave 2 link-time dead-code elimination (M5) rather than the JIT backlog; KIT already has reachable-body walking and generic code sharing. |
| 33 | **Array escape analysis/stack allocation** — stack-allocate non-escaping arrays | 10 | Very Hard | **High** | Needs robust escape analysis, precise GC scanning of stack arrays, and byref/escape interactions; high payoff for temporary buffers/builders. Long-term. |
| 34 | **Conditional escape analysis on guarded fast paths** — stack-allocate/scalar-replace enumerators/closures only on the successful GDV path | 10,11 | Very Hard | **High** | Requires #4, #19, and cloning/deopt-aware escape analysis; big for higher-order/collection code. Long-term. |
| 35 | **Auto-vectorization of simple counted loops** — vectorize array loops after bounds/alias proofs | 6,8,9,10,11 | Very Hard | **High** long-term | Needs #1, #7, #9, alias/alignment facts, and vector IR/emitter; roadmap gates on the ABI design and green threads. |
| 36 | **SIMD/ISA-specific extensions** — AVX2/AVX-512/AVX10/Arm64/SVE/BMI2 instruction selection, wide stores, feature dispatch, store merging | 6,8,9,10,11 | Very Hard (small pieces Medium) | Low now, Medium later | KIT is x86-64 baseline with no SIMD types or CPUID dispatch; only narrow zero/copy/store-combining pieces are near-term worth considering. |
| 37 | **Runtime async/continuation lowering and fused async calls** | 11 | Very Hard | Low now | KIT has stackful task/green-thread plans, not continuation-based async; revisit only if async is added. |
| 38 | **Move hot runtime helpers into compiled/managed code** — unboxing/type/boxing slow paths become optimizable IR instead of C++ helper calls | 9,10 | Hard | Medium | Wait for the ABI/error-model work; keep raise/unwinding/slow-call runtime code native. |
| 39 | **Checked arithmetic/narrowing overflow-check elimination** — remove overflow traps proven unnecessary by ranges | 11 | Medium | Low now | Checked arithmetic is scheduled in roadmap Wave 2; relevant once that language feature exists. |
| 40 | **Small-loop unrolling / single-iteration specialization** — unroll small constant-trip loops or eliminate at-most-once loops | 6,10 | Medium | Low-Medium | Needs trip-count/range facts; lower priority than versioning and induction-variable work. |

## Dependencies and gaps found in review

- **OSR breaks CSE, LICM, and versioning** unless every hoisted/precomputed value is covered by
  `osr_in` or rematerialized. `ssa_view` fills the view frame only from `osr_in`, and `hot()`
  zeroes everything else. No current miscompile was found, but #3, #8, #9, #10, and #19 need a
  coverage check plus rematerialization stubs. Dropping the header loses the win for
  single-call hot loops.
- **Wide registers disable inlining, SSA, and loop pinning for the whole body.** `has_wide()`
  includes value optionals such as `Int?`, not only structs and byrefs. This is a missing
  coverage item: start by letting SSA and the inliner carry wide registers as opaque,
  unrenamed storage, beginning with value optionals.
- **Branch bets do not help SSA:** the view keeps both edges, so range facts and load CSE are
  still killed by cold paths. Guards visible to SSA are a separate missing capability.
- **Load CSE must precede wider range facts:** bounds checks match the same SSA value for the
  array. A reloaded `this.data` is a new value each time, so `i < data.size` loops over fields
  elide nothing until loads are forwarded.
- **Array length is already immutable:** CSE `array.len` across calls now; it does not await
  the readonly/object-construction proof (#15).
- **Redundant write-through** from [jit-optimizations.md](jit-optimizations.md) was omitted from
  the original candidate table and belongs among the immediate cheap wins.

## Revised implementation order

### Phase 0: measure and make safe

1. Add a small benchmark set: self-compile, list/map loops, virtual and closure calls, `Int?`.
   Count why bodies are rejected from inlining or SSA.
2. Add the OSR live-in coverage check and rematerialization safety test.

### Phase 1: cheap wins on existing code

3. `array.len` CSE and dead-length removal.
4. **Implemented** compare scheduling, fused integer guards and redundant write-through elimination within straight-line arithmetic.
5. No-override devirtualization in views: keep the null check, rewrite to `call`, and let the
   current inliner take it.

### Phase 2: widen coverage

6. Let SSA and the inliner carry wide registers as opaque, unrenamed storage. Start with
   value optionals.
7. **Implemented** direct generic inlining into concrete, generic and shared callers for single-slot values.
8. Add one level of inlining nesting with a scope chain, plus a modest budget policy (#13).

### Phase 3: speculation and memory

9. Guarded virtual and interface inlining as a CFG diamond (#4), monomorphic first.
10. Profile and inline `closure.call`, including captures.
11. Dominator-based field and array load elimination with coarse kills on stores and calls (#3).
12. Range facts (#1), with tests driven by loops in real code.

### Phase 4: loops

13. OSR rematerialization stubs.
14. Loop analysis (#7), built from `find_regions`' natural-loop discovery.
15. Loop versioning (#9) by cloning the CFG.
16. LICM for loads and lengths.
17. Pinning slices: references, then `f64`, then loops with calls.

### Defer

- **After measurement:** #14 polymorphic bets, #16, #20, #21, #22, #26, #27.
- **After design gates:** #17, then #18 SROA (after the roadmap's struct safety fixes), #19, and
  #23. #28 and metadata-root CHA also wait. Roadmap gates whole-program CHA and metadata roots
  on Design #5, and cross-block register allocation, escape analysis, vectorization, and
  `--pgo` on Design #6 and green threads.
- **Long term:** #8, #11, #15 (until object construction is designed), #24, #30, #31,
  #33-#37, #40. #38 and #39 wait on their ABI and language work. #32 belongs to roadmap M5.

## Immediate next five

1. OSR safety check plus benchmarks.
2. No-override devirtualization into the inliner.
3. Wide-register tolerance for SSA/inlining/pinning.
4. Generic inlining (direct calls implemented).
5. Guarded diamond inlining, with load elimination right after.

## Deferred / not applicable

- **Array covariance-check elimination** is largely N/A because KIT arrays are invariant.
- **Nullable boxing elimination** is mostly N/A because KIT's optionals are unboxed; only
  explicit `Any` box objects remain for escape analysis.
- **Exception-handler cloning/inlining and `try/finally` improvements** are deferred until
  KIT has a catchable exception model.
- **Arm64/SVE-specific and AVX-512/AVX10 intrinsic work** is deferred until KIT has a
  vector/intrinsic model and CPU feature dispatch.
- **BCL algorithm rewrites** from the articles (LINQ, JSON, regex, networking, collections)
  are stdlib work, not JIT optimizations.
