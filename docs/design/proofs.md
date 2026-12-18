# Proofs: contracts the compiler checks for every input

**Status: design proposal (2026-12-18). Not implemented; syntax is illustrative.**

kit already proves a few things: nullability is a VM contract, the verifier checks definite
initialization and readonly construction (`checkConstruction`), and the tier 2/3 JIT removes
null and bounds checks it can show are redundant (`elide_checks`, [jit.md](../internals/jit.md)).
This design generalizes that into a **built-in proof checker**. Programmers state facts
(`requires`, `ensures`, `where` refinements, invariants). The compiler proves each one for
**all** inputs, not just the ones a test happened to run. The JIT then uses the proven facts at
every tier, with no guard and no deopt.

## 1. Goals and non-goals

**Goals**

- **Static guarantees.** A stated fact is proven for every execution that reaches it, or the
  program does not compile. A fact is never "probably true" and never silently turned into a
  runtime check.
- **Better code from proofs, not bets.** Proven facts remove bounds, null, division-by-zero,
  cast, `opt.unwrap` and negative-length checks. They give range facts for strength reduction
  and are the non-null contract that [design.md](design.md#generic-dictionaries-and-capabilities)
  asks for before specializing shared generics. This holds in T0, T2, T3 and precompiled code.
- **Safety.** An opt-in strict mode makes every possible trap in a module either proven absent
  or an explicit, visible check.
- **Predictable and fast.** The logic is decidable and the solver deterministic, with
  per-function, cacheable checks. The same input gives the same verdict on every machine.
- **Batteries included.** The solver is written in kit and lives in `compiler/`, like everything
  else. It has no Z3 dependency.

**Non-goals**

- A general theorem prover (Coq/Lean). There are no user tactics and no higher-order logic.
- Total correctness. Termination is not proven, except for pure functions used inside specs.
  Stack overflow and out-of-memory stay possible.
- Mandatory annotations. Code without contracts compiles and runs exactly as it does today.

## 2. Principles

These follow kit's existing bets.

1. **Erasure.** Removing every contract from a program that checks must not change its
   behavior. Specs are pure, total and ghost. This is the same rule as "adding the explicit
   promise must not change runtime semantics" for conformance.
2. **Unproven means an error, not a check.** If the checker cannot prove an obligation, it
   reports a compile error with a counterexample. The programmer fixes it the way they fix a
   nullability error: add a test (`if`, `check`, early `return`), weaken the claim, or
   strengthen a precondition. A test establishes the fact afterwards, as a smart cast does.
3. **Facts are not bets.** Proven facts and profile speculation stay in separate lanes:

   | | Proven fact | Profile bet |
   |---|---|---|
   | Source | the proof checker, verified by the kernel | T1 profile |
   | Holds for | every execution | executions seen so far |
   | JIT cost | none: the check is deleted | guard + deopt entry |
   | Tiers | all (T0, precompiled, T2, T3) | T3 only |
   | Wrong means | a compiler bug (`--check-facts` catches it) | a deopt |

   A profile never becomes a fact, and a fact never needs a deopt.
4. **A small trusted kernel.** The solver searches for proofs and is untrusted. It emits a
   certificate per obligation, and a small kernel in the verifier checks that certificate
   without searching. The JIT trusts only facts the kernel accepted (de Bruijn criterion).
5. **Modular.** A function is checked against its own body and the *contracts* of what it
   calls, never their bodies. The only exception is transparent `pure` predicates. Checking is
   per function, parallel, and cached by fingerprint.

## 3. Language surface

### Preconditions, postconditions, refinements

```kotlin
fun sum(a: Array<Int>, from: Int, to: Int): Long
    requires 0 <= from <= to <= a.size
{
    var s = 0L
    for (i in from..<to) s += a[i].toLong()   // proven: 0 <= from <= i < to <= a.size
    return s
}

fun clamp(x: Int, lo: Int, hi: Int): Int where lo <= it <= hi
    requires lo <= hi
= if (x < lo) lo else if (x > hi) hi else x
```

- `requires P` is proven at every call site and assumed in the body.
- `ensures P` (with `it` = the result) is proven at every `return` and assumed by callers.
- A `where` on a parameter or result type is sugar for `requires` / `ensures` on that value:
  `fun get(a: Array<T>, i: Int where 0 <= i < a.size): T`.
- Comparison chains (`0 <= i < n`) are already in the language, and specs reuse them.

At a call site:

```kotlin
sum(a, 0, a.size)              // ok
sum(a, k, a.size)              // error[unproven]: requires 0 <= from
                               //   counterexample: k = -1, a.size = 0
if (0 <= k <= a.size) sum(a, k, a.size)   // ok: the test establishes the fact
check(0 <= k <= a.size)        // ok after this line (throws IllegalStateException otherwise)
sum(a, k, a.size)
```

For expected failures, the [error-value](errors.md) form keeps the happy path cheap:

```kotlin
fun slice(a: Array<Int>, from: Int, to: Int): BadRange!Span<Int> {
    if (!(0 <= from <= to <= a.size)) return BadRange
    return Span(a, from, to)   // the constructor's `requires` is proven by the test above
}
```

### Spec vocabulary

The following can appear in specs:

- Integer and boolean expressions over parameters, locals, `it`, and `old(x)` (in `ensures`,
  the value at entry).
- `a.size` / `s.length` (immutable, so always stable) and `val` fields of readonly
  objects and structs.
- `x != null`, `x is T`.
- `pure fun` predicates. These are non-recursive in phase 1 and are unfolded at use:

  ```kotlin
  pure fun inBounds(a: Array<Int>, i: Int): Boolean = 0 <= i < a.size
  ```

`pure fun` bodies may not allocate, call impure functions, read `var` fields or loop. The
checker verifies this, and an erased build can still call them as ordinary functions.

### Loops

Counted loops (`for (i in a.indices)`, `from..<to`, `downTo`, `step`) get their invariants
inferred. For a `while` loop, the checker tries inference first (§4). If that fails, the
programmer states the invariant:

```kotlin
fun lowerBound(a: Array<Int>, key: Int): Int where 0 <= it <= a.size {
    var lo = 0
    var hi = a.size
    while (lo < hi) invariant 0 <= lo <= hi <= a.size {
        val mid = lo + (hi - lo) / 2    // proven: lo <= mid < hi, no wrap
        if (a[mid] < key) lo = mid + 1 else hi = mid   // a[mid]: in bounds
    }
    return lo
}
```

Division and remainder by constants are linearized: `q = d / 2` with `d >= 0` becomes
`2q <= d < 2q + 2`. This is why `mid` needs no hint.

### Type invariants

```kotlin
struct Range(val start: Int, val end: Int) where 0 <= start <= end {
    val length: Int get() = end - start          // proven >= 0 and no wrap
}
```

Each constructor proves the invariant, and every read assumes it. In phase 1, invariants may
mention only `val` fields of `readonly` types or structs. A `var` field can change behind an
alias, so an invariant over it needs effect reasoning (phase 4). Without `0 <= start`, the
checker rejects `length`: `start = Int.MIN_VALUE, end = Int.MAX_VALUE` wraps.

### Traits and generics

- A trait method's contract binds every implementation. An override may weaken `requires` and
  strengthen `ensures`, and the checker proves both against the trait's contract. Calls through
  a trait (`call.iface`) use the trait's contract. This is the
  "guarantee only if every target provides it" rule from
  [function effects](design.md#function-effects-infer-first).
- Generic code is checked once against its bounds, as sema already does. Contracts do not
  depend on `T`, apart from nullness, which is already part of the type.

### Boundaries

These are the only places a fact is *assumed* without proof. Each is explicit:

- **Externs** (`@Native`, `@C`, `@Intrinsic`): a contract on an extern is marked
  `@Trusted`. With `--check-facts` it is checked at runtime (§6).
- **Entry points** (`main`, `@Test`, `indy` targets, anything reachable without a checked call
  site): their `requires` becomes a real check at entry, emitted by the compiler.
- **Closures:** phase 1 function types carry no refinements, so facts do not cross a
  closure call. A lambda's body is checked with no assumptions about its parameters.

## 4. The checker

### Logic

The logic is quantifier-free and decidable:

- **Linear integer arithmetic** over mathematical integers. Each `Int`/`Long`/`UInt`/`ULong`
  term carries its range as an axiom.
- **Equality with uninterpreted functions** for `size`, `val` fields and opaque calls.
  Congruence closure exchanges equalities with arithmetic (Nelson–Oppen).
- **Booleans, nullness and type tests** as propositional atoms.

**Wrapping arithmetic.** IR `add`/`sub`/`mul` wrap ([ir.md](../internals/ir.md)). When a spec or
fact uses `x + y`, the checker emits a *no-wrap obligation*. If that obligation is proven, the
term is the mathematical sum. If not, the result is an unknown value in the type's range.
Ordinary code does not fail to compile because of this. The fact just isn't available. Facts
proven this way are also reusable by the JIT (`nowrap` below).

### Where it runs

The checker runs on **lowered IR**, after lowering and before verification, not on the AST:

- Facts are about the instructions the JIT will run, so a lowering bug cannot create a false
  fact.
- Facts attach to instruction indices, which is what the JIT and image need.
- Diagnostics map back through [source positions](../internals/ir.md#source-positions).

The checker builds SSA in memory (as `jit/ssa.cpp` does, but in kit under `compiler/proof/`)
and generates verification conditions by strongest postcondition along the dominator tree. It
cuts loops at their headers, using invariants.

### Loop invariant inference

A Houdini-style search runs first:

1. Collect candidates: bounds from branch conditions, initial values, monotonic updates
   (`i = i + c`), and the relations `x <= y` / `x < y` between loop-carried values and
   `size`s in scope.
2. Drop each candidate that is not inductive, and repeat until a fixpoint.
3. Add the stated `invariant` clauses. These must be inductive, and are reported if not.

This covers what `elide_checks` recognizes today (`while (i < a.size)`, the front end's counted
loop) plus `i <= len`, negative starts with a guard, reverse loops, steps and two-array loops,
which [jit-optimizations.md](../internals/jit-optimizations.md) lists as missing.

### Solver

1. **Difference logic** (`x - y <= c`, solved with Bellman–Ford) is the fast path. Most bounds
   and null obligations stop here.
2. **Simplex** over rationals, plus branch-and-bound for integrality.
3. **Congruence closure** for uninterpreted functions.

Effort is measured in deterministic steps, not wall time, with a per-obligation budget. When
the budget runs out, the error says "too complex: add an intermediate `check` or `invariant`",
not "unproven". That way the verdict never depends on machine speed.

### Certificates and the kernel

For each obligation, the solver emits a certificate that the kernel
(`compiler/verify/VerifyProof.k`) checks in linear time:

- **Infeasibility over the rationals:** Farkas multipliers. A non-negative combination of the
  hypotheses sums to `0 < c` with `c <= 0`.
- **Integer splits:** a tree of `x <= k ∨ x >= k+1` cases with a Farkas leaf at each end.
- **Equalities:** chains of congruence steps.

The kernel does not search and has no heuristics. It is the only proof code that must be
correct, so it gets an exhaustive test suite of its own.

## 5. What the compiler and JIT get

### The `facts` side table

Each function body gets a verified table of facts, keyed by instruction index:

| Fact | Meaning | Use |
|---|---|---|
| `nonnull r` | register `r` is not null here | no null check (field, call, `opt.unwrap`) |
| `inbounds i` | `array.load/store` at `i` is in range | no bounds check |
| `range r lo hi` | `lo <= r <= hi` | shifts for `/`, `%` by powers of two without the sign fix-up; zero-extension instead of sign-extension; no negative-length check |
| `nonzero r` | divisor is not 0 | no division trap path |
| `nowrap i` | arithmetic does not overflow | reassociation, induction-variable widening |
| `exact r C` | dynamic class of `r` is `C` | direct call, no `cast` check |

The `kNonNull`/`kInBounds` instruction flags stay forbidden in IR text and images, as today.
The table is a separate image section the verifier checks: the kernel accepted the facts, and
the indices name instructions of the right kind. The loader then sets the flags on the code it
hands the JIT. The table is part of the implementation fingerprint
([build facts](design.md#build-facts-and-stable-identities)), and contracts are part of the
exported-contract fingerprint, so changing a `requires` recompiles dependents.

Certificates are dropped from images by default. `kit build --keep-proofs` keeps them, and
`.klib` bundles always carry them, so the linker re-checks facts from code it did not compile
instead of trusting the producer.

### Consumers

- **T0 template and precompiled code** read the table directly. The baseline gets check
  elision with no SSA and no profile, which matters for `kit build` startup.
- **`elide_checks`** seeds its dominator walk with the facts, and keeps its own analysis for
  code without contracts.
- **Inlining** maps a callee's facts through `Inlined::where`. Inside an inlined callee its
  `requires` holds, because the caller proved it at that site.
- **Loop versioning and vectorization** ([jit-improvements.md](../internals/jit-improvements.md)
  #9, #35) need no slow loop when the bounds are proven.
- **Generic specialization:** a proven `nonnull` contract on a shared body's `T` values is the
  proof that design.md requires before compiling a separate non-null implementation.

## 6. Safety and testing

- **Strict mode.** `[proofs] strict = true` in `kit.toml`, or `@Strict` on a declaration,
  turns every *implicit* trap into an obligation: array index, `!!`, null dereference, division,
  cast and unwrap. Each one must be proven, or written as an explicit `check` / `if` /
  error return. A strict module never raises an implicit `IndexOutOfBoundsException` or NPE.
- **`--check-facts`** (debug): every fact becomes a runtime assertion that traps with
  `proof violated: <fact> at <pos>`. Run the suite with it to catch solver, kernel or lowering
  bugs.
- **`KIT_TRUST_FACTS=0`**: the JIT ignores the table. This is the oracle, like `KIT_SSA=0`. VM
  tests compare outcomes with and without facts over the `jit_tier_up` threshold matrix.
- **What is not covered:** `@Trusted` externs, `unsafeFreeze`, stack overflow and OOM. Data
  races on `var` fields also break facts. This is why phase 1 facts are about locals,
  immutable sizes and `val` fields only. It stays sound when green threads gain parallel
  mutators.

## 7. Tooling

- Diagnostics `unproven` (with a counterexample model), `not-inductive`, `too-complex` and
  `trusted-boundary` go through `kit query diagnostics` and the LSP.
- A `redundant-check` analysis warning flags a `check`/`require`/`if` that is already proven.
  `kit fmt --fix` can remove it.
- `kit query facts FILE:LINE:COL` lists the facts at a point. The LSP shows them on hover, and
  can show the elided checks inline.
- Code actions: "add `requires`" (lift the obligation to the caller), "insert `check`" and
  "add inferred invariant".

## 8. Phases

| Phase | Scope | Payoff |
|---|---|---|
| **P1** | `requires`/`ensures`/`where` over ints, sizes and nullness; flow facts; difference-logic solver; `facts` table + kernel; T0/T2/T3 consumption; `--check-facts`, `KIT_TRUST_FACTS=0` | Bounds/null checks gone wherever stated; baseline benefits |
| **P2** | Simplex + branch-and-bound with Farkas certificates; loop-invariant inference; struct/readonly invariants; trait contracts; strict mode; counterexamples in the LSP | Safety-critical modules with no implicit traps |
| **P3** | Bounded quantifiers over immutable arrays (`forall i in 0..<a.size: a[i] >= 0`, `sorted(a)`); `proof fun` lemmas (ghost, erased); refined function types for closures | Facts through `map`/`filter`; sortedness-dependent algorithms |
| **P4** | Facts over `var` fields and mutable arrays, using the inferred effect summaries (no-mutate / no-retain); bit-precise reasoning for `xor`/`and`/shifts | Facts survive calls; hashing and bit tricks |

New syntax used in `compiler/` or `driver/` needs a promoted seed first (AGENTS.md).

## 9. Open questions

1. **Syntax.** Proposed: `requires`/`ensures` clauses after the signature, plus `where` on
   types. The alternative is `where` only. Both lower the same way.
2. **Default strictness.** Proposed: opt-in per module/declaration. Should std be strict from
   the start? That gives the largest JIT payoff, but it is a big up-front annotation cost.
3. **Spec functions.** Is non-recursive, unfolded `pure fun` enough for P1–P2, or are recursive
   specs with `decreases` needed earlier?
4. **Certificates in images.** Proposed: off by default, always on in `.klib`. Should
   `kit build` keep them so a loader can re-check a downloaded executable?
