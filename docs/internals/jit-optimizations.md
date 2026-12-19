# JIT optimizations: what exists, what is planned

One page to see which optimizations the JIT has, where each lives, how to switch it off, and what
is next. Mechanisms (tiers, deopt, OSR, SSA construction) are described in [jit.md](jit.md); this
page is the catalog. Keep it current: when an optimization lands, move its row to "Done" with its
test; when a measurement changes the plan, edit the plan.

Where code comes from: **T0** templates, **T1** templates plus profiling, **T2** templates without
counters (baseline for deopt), **T3** the optimized tier (guards, inlining, SSA). "All tiers" means
the template compiler (`src/jit/cpu/x64/body_compiler.*`, `BodyCompiler`); "T2/T3 views" means code made from a view of
the body (`src/jit/inliner.cpp`, `src/jit/ssa.cpp`).

## Done

### Template compiler (all tiers)

| Optimization | What it does | Test |
|---|---|---|
| Inline allocation | `new` (<= 128 B) and `array.new.*` (<= 2048 B) bump-allocate inline, helper call only on overflow | `jit_*` heap tests, GC stress |
| Inline dispatch | `call.iface` reads the receiver's table of interface slots by the slot's color (selector coloring, `link_dispatch`) | `jit_*`, `trait_dispatch_*` |
| Uniform trait fields | a trait getter / setter that all implementors store at one offset is a field load / store, not a call (`JitOptions::uniform_fields`) | `trait_dispatch_uniform_*` |
| Inline type tests | `is.type` / `cast`: one MethodTable compare for leaf classes, parent walk, itable scan | `jit_*` |
| Frame elision | leaf bodies with no safepoint and no loops get no frame (`leaf_no_frame`) | `jit_*` |
| Selective zeroing | only registers that may be read before written (or refs, when a safepoint exists) are zeroed | `jit_*` |
| Block-local register cache | 6 GP registers cache IR registers inside a block; non-null tracking inside a block | `jit_*` |
| Fused branches | SSA moves compares past independent pure instructions to the branch. Integer guards can use the flags directly. Adjacent `is.type` and `not` also fuse | `jit_scheduled_compare_and_pinned_overwrite` |
| Constant div / rem | by an immediate: shifts for powers of two, magic-number multiply otherwise (no `idiv`); not for 0, 1, -1, min | `jit_const_arith` |
| Constant mul | by 2^k: `shl`; by 3, 5, 9: `lea` | `jit_const_arith` |
| `lea` three-operand add/sub | `a + b`, `a +/- imm` into a different register without a `mov` | `jit_const_arith` |
| Loop registers | the hottest integer registers of an innermost loop with no calls live in `r8`..`r10` for the whole loop (skip redundant stores before a straight-line overwrite); `KIT_PIN=0` turns it off | `jit_pinned_loops` |
| Compare with zero | `cmp r, 0` is emitted as `test r, r` (zero constants were already `xor`; `inc` is skipped: no gain on current cores) | `jit_*` |
| Loop header alignment | pinned-loop headers aligned to 16 bytes (a 20% swing on an identical loop body) | benchmarks |

### Tiering and speculation (T2/T3)

| Optimization | What it does | Switch | Test |
|---|---|---|---|
| OSR | a running T0/T1 activation enters newer code at a loop header, including SSA views (register map) | thresholds | `jit_tier_up`, `jit_inline`, `jit_ssa_fold` |
| Exact trait calls | final concrete receiver, known allocation or a sole concrete implementor allows a direct call with null checking | T2/T3 | `trait_dispatch_exact_receivers` |
| Guarded devirtualization | `call.iface` seen with one receiver class: compare MethodTable, direct call | `KIT_BET_SAMPLES` | `jit_deopt` |
| Branch pruning | a `br` that always went one way: the other edge is a deopt | `KIT_BET_SAMPLES` | `jit_deopt` |
| Inlining | small direct callees, including generic instantiations (<= 40 instructions, <= 200 per body) merged into a view | `KIT_INLINE=0` | `jit_inline`, `jit_generic_inlining`, `jit_inline_cold_generic_call` |
| Nested and exact-receiver inlining | in a body without loops, up to 3 more rounds of inline + SSA: the calls the merged code brings, and `call.iface`s whose receiver SSA proved to be a fresh or immortal object (`FnBody::exact_receiver`), with the target the class dispatches to. A trait's constructor, its field setters and getters on a `new C` then become `field.store` / `field.load` that SSA sees. Stack traces keep a frame per inlined call (`InlineScope::parent`) | `KIT_INLINE=0` | `trait_dispatch_exact_receivers`, `jit_tier_up` |

### SSA (T2/T3 views; on by default, `KIT_SSA=0` turns it off)

| Optimization | What it does | Test |
|---|---|---|
| Copy propagation, phi merging | `mov` and phis with one distinct argument disappear | `ssa_construction` |
| Local value numbering | reuse identical pure binary expressions and array lengths within a block. Field and array element loads also require no intervening memory barrier (including stores, calls and allocations) | `jit_ssa_local_value_numbering` |
| Store-to-load forwarding | a load of `o.f` after a store to `o.f` (same object, looking through copies that only change the static type) is the stored value. A store to a field invalidates only loads of that field, whatever the object; calls, allocations and array stores still invalidate all loads. The tables follow the dominator tree into blocks with one predecessor, so they survive the straight lines inlining leaves; constants forwarded this way fold | `jit_ssa_store_to_load_forwarding` |
| Dead code | unread pure instructions are removed (anything that can trap or has effects stays) | `ssa_construction` |
| Register sharing | registers assigned by interference and coloring, so views often need fewer registers than the original | `jit_inline` |
| Constant folding | i32 / i64 operations on constants evaluated (never one that traps) | `jit_ssa_fold` |
| Immediate operands | a constant second operand becomes an immediate, which feeds strength reduction and immediate compares; constant array indices too | `jit_ssa_fold` |
| Identities | `x + 0`, `x * 1`, `x & -1`, `x << 0`, ... become copies; `x * 0`, `x & 0` constants | `jit_ssa_fold` |
| Null-check elimination | a reference allocated or already dereferenced on every path (dominating) needs no check (`kNonNull`); `call.iface` receivers count too | `jit_elide_checks` |
| Branch folding | a `br` on a constant becomes a `jmp`; the dead edge, its phi arguments and the blocks only it reached go | `jit_ssa_fold` |
| Loop-invariant code motion | move nontrapping i32/i64 arithmetic, array lengths and stable integer field loads to an existing preheader. OSR reconstructs the results from the original frame | `jit_ssa_loop_invariants` |
| Bounds-check elimination | repeated `(array, index)` accesses, smaller nonnegative constant indices and `i - 1` for proven positive in-range counters; `while (i < a.size)` loops; the counted `for (i in 0..<a.size)` loops the front end emits (`kInBounds`) | `jit_elide_checks` |

`KIT_LOG=jit` shows, per compile, the loops kept in registers and counts of reused expressions, reused loads, hoisted instructions and elided checks;
`KIT_JIT_DUMP=<fn|*>` prints the machine code.

Measured so far (Release; see the commit messages and jit.md for the setups): constant division loop
2.41 s to 0.89 s; `collatz.kit 1000000` 2.22 s to 0.39 s; array loops with check elision 0.96 s to 0.56 s;
a program that calls its hot loop once gets SSA code through OSR (2.64 s to 0.91 s).

For a repeatable SSA microbenchmark, build a single image and compare Release runtimes on it.
Alternate the runtimes, discard a warm-up run and compare median elapsed time with logging off.
Check the checksum (`1263141715`) and compare generated sizes with logging on.

```sh
build/kit build --image-only tests/benchmarks/ssa.kit -o build/ssa.kimg
KIT_LOG=jit build/release/kitrt --image build/ssa.kimg -- 20000000
```

The loop-invariant benchmark exercises a chain of four hoists, including an array length
and a field read. Expect checksum `1415964608` and an OSR entry into optimized code.

```sh
build/kit build --image-only tests/benchmarks/licm.kit -o build/licm.kimg
KIT_LOG=jit build/release/kitrt --image build/licm.kimg -- 50000000
```

The collection benchmark repeatedly indexes an `ArrayList<Int>`. Look for `inline sum`
in the JIT log. The checksum for 20 million accesses is `-1744967296`.

```sh
build/kit build --image-only tests/benchmarks/collections.kit -o build/collections.kimg
KIT_LOG=jit build/release/kitrt --image build/collections.kimg -- 20000000
```

## Planned

Ordered by expected payoff for cost; none is started unless marked. "Needs" lists prerequisites.
The wider ranked backlog from the .NET 6/8/9/10/11 performance articles is in [jit-improvements.md](jit-improvements.md).

### Cheap

| Optimization | Idea | Needs |
|---|---|---|
| Wider range facts for bounds checks | `a[i + 1]`, `indices`, steps other than 1, reverse loops | `elide_checks` (more patterns, same walk) |

### Medium

| Optimization | Idea | Needs |
|---|---|---|
| Cross-block common subexpressions and redundant loads | reuse dominating values across blocks | memory effects at joins and OSR live-in coverage |
| Extend loop-invariant code motion | loops with multiple back edges or no dedicated preheader, and field reads across unrelated stores | edge splitting, alias analysis |
| Loop registers for more loops | `f64` in `xmm`, references (reload after safepoints), loops with calls (callee-saved registers) | emitter; GC maps |
| Inline guarded virtual calls | inline the bet target behind the receiver guard, with deopt inside inlined code | inliner, deopt metadata for inlined frames |
| Nested inlining and callee bets | inline calls of callees; bet on a callee's own branches and receivers | inliner, profile per inlined site |
| Type-test elimination | `is.type` / `cast` on a value whose class is known (after `new`, after a dominating test) | `elide_checks`-like walk |
| Null profiles | record nulls seen at type tests so T3 can bet on non-null | `Profile` |

### Large

| Optimization | Idea | Needs |
|---|---|---|
| Register allocation across blocks | allocate over the SSA view with a linear scan; spill at safepoints and guards so `RefMap` and deopt keep working | a backend that consumes SSA, not the template compiler |
| Bounds-check hoisting / loop versioning | check once before a loop what the loop can prove | loop analysis, deopt or a slow-path copy of the loop |
| Escape analysis, scalar replacement | objects that do not escape become registers | inlining, SSA |
| Vectorization | simple counted loops over arrays | bounds-check elimination, aliasing facts |
| Profile-guided builds | precompile T3 for hot methods from a saved profile | profile format and the image's code section ([design.md](../design/design.md)) |

### Decisions

- The stored IR stays non-SSA; SSA exists in memory only (decision 2026-12-11).
- SSA is on by default (decision 2026-12-12). `KIT_SSA=0` stays as the oracle the tests compare with;
  new optimizations are written for the SSA side only.
- Checks are removed only when a dominating instruction proves them; there is no speculation on
  nulls or bounds yet. A removal that needs a runtime guard goes through deopt (jit.md, "Deoptimization").
