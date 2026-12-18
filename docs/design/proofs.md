# Proofs: contracts the compiler checks for every input

**Status: design proposal (2026-12-18). Not implemented.** Decided so far (user, 2026-12-18):

- Contract blocks (§3), with `result` in `ensures`.
- Purity is inferred for the optimizer and declared for contracts (§4).
- An unproven fact is a compile error, never a runtime check.
- Contracts and strict mode are opt-in, meant for performance-critical code and critical
  business logic. `std` is not strict by default.
- Inferred effects ship first, then contracts (§9).
- Proof certificates are kept in `.klib` bundles only, unless `--keep-proofs` is passed.
- A `pure fun` is proven trap-free under its own `requires` (§4).
- A contract goes first in a block body, and otherwise right after the signature, including
  before `= expr` (§3).

kit already proves a few things: nullability is a VM contract, the verifier checks definite
initialization and readonly construction (`checkConstruction`), and the tier 2/3 JIT removes
null and bounds checks it can show are redundant (`elide_checks`, [jit.md](../internals/jit.md)).
This design generalizes that into a **built-in proof checker**. Programmers state facts in
`contract { }` blocks: preconditions, postconditions, loop invariants and type invariants. The
compiler proves each one for **all** inputs, not just the ones a test happened to run. The JIT
then uses the proven facts at every tier, with no guard and no deopt.

## 1. Goals and non-goals

**Goals**

- **Static guarantees.** A stated fact is proven for every execution that reaches it, or the
  program does not compile. A fact is never "probably true" and never silently turned into a
  runtime check.
- **Better code from proofs, not bets.** Proven facts remove bounds, null, division-by-zero,
  cast, `opt.unwrap` and negative-length checks. They give range facts for strength reduction
  and are the non-null contract that [design.md](design.md#generic-dictionaries-and-capabilities)
  asks for before specializing shared generics. This holds in T0, T2, T3 and precompiled code.
- **Cheaper calls.** Inferred purity lets the optimizer reuse, hoist and delete calls (§4).
- **Safety.** An opt-in strict mode makes every possible trap in a module either proven absent
  or an explicit, visible check.
- **Predictable and fast.** The logic is decidable and the solver deterministic, with
  per-function, cacheable checks. The same input gives the same verdict on every machine.
- **Batteries included.** The solver is written in kit and lives in `compiler/`, like everything
  else. It has no Z3 dependency.

**Non-goals**

- A general theorem prover (Coq/Lean). There are no user tactics and no higher-order logic.
- Total correctness. Termination is not proven, except for `pure` functions (§4).
  Stack overflow and out-of-memory stay possible.
- Mandatory annotations. Code without contracts compiles and runs exactly as it does today.

## 2. Principles

These follow kit's existing bets.

1. **Erasure.** Removing every contract from a program that checks must not change its
   behavior. A contract block never runs. This is the same rule as "adding the explicit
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
   calls, never their bodies. The only exception is `pure fun` bodies, which specs unfold.
   Checking is per function, parallel, and cached by fingerprint.
6. **Infer for the optimizer, declare for contracts.** What the compiler infers (purity,
   ranges) may change when a body changes and only makes code faster. What other code relies
   on (contracts, `pure`) is declared, checked, and part of the exported API.

## 3. Contract blocks

### Functions

```kotlin
fun sum(a: Array<Int>, from: Int, to: Int): Long {
    contract {
        requires(0 <= from <= to <= a.size)
    }
    var s = 0L
    for (i in from..<to) s += a[i].toLong()   // proven: 0 <= from <= i < to <= a.size
    return s
}

fun clamp(x: Int, lo: Int, hi: Int): Int {
    contract {
        requires(lo <= hi)
        ensures(lo <= result <= hi)
    }
    return if (x < lo) lo else if (x > hi) hi else x
}
```

- `requires(P)` is proven at every call site and assumed in the body.
- `ensures(P)` is proven at every `return` and assumed by callers. Inside it, `result` is the
  return value and `old(e)` is `e` evaluated at entry.
- Several clauses of the same kind are a conjunction, and comparison chains (`0 <= i < n`)
  work as usual.

### Rules for the block

- **It is a declaration, not a statement.** It must be the first thing in a block body, at
  most one per body. It never runs and is erased from the IR. `kit doc`, `kit query`, the LSP
  hover and `.klib` signatures show it as part of the declaration.
- **Only clauses.** The block may contain only `requires`, `ensures`, `invariant` and
  `decreases` clauses, each with a single spec expression (see "Spec vocabulary" below). These
  four names are keywords only inside `contract { }`.
- **Functions without a block body.** The rule is the same for every function: the block
  goes first in a block body, and otherwise right after the signature, where the body would
  start. This covers trait methods without a body and expression bodies (`= expr`).
  `kit fmt` keeps a single-clause block on the signature line when it fits. Otherwise it
  moves the block to its own continuation line, indented one level, with one clause per line,
  so a long block never reads as a body. An expression body whose contract no longer fits on
  the signature line is converted to a block body.

  ```kotlin
  trait Shape {
      fun area(): Double contract { ensures(result >= 0.0) }

      fun scale(k: Double): Shape
          contract {
              requires(k > 0.0)
              ensures(result.area() >= 0.0)
          }
  }

  pure fun at(a: Array<Int>, i: Int): Int contract { requires(0 <= i < a.size) } = a[i]
  ```

| Where | Allowed clauses |
|---|---|
| `fun`, method, `constructor fun` | `requires`, `ensures`; `decreases` on recursive `pure fun` |
| trait method | `requires`, `ensures` |
| `while`, `do`, `for` body | `invariant` |
| `class` / `struct` body | `invariant` |

### Call sites and flow facts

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

### Loops

Counted loops (`for (i in a.indices)`, `from..<to`, `downTo`, `step`) get their invariants
inferred. For a `while` loop, the checker tries inference first (§5). If that fails, the
programmer states the invariant at the top of the body, where it must hold on every iteration:

```kotlin
fun lowerBound(a: Array<Int>, key: Int): Int {
    contract { ensures(0 <= result <= a.size) }
    var lo = 0
    var hi = a.size
    while (lo < hi) {
        contract { invariant(0 <= lo <= hi <= a.size) }
        val mid = lo + (hi - lo) / 2    // proven: lo <= mid < hi, no wrap
        if (a[mid] < key) lo = mid + 1 else hi = mid   // a[mid]: in bounds
    }
    return lo
}
```

Division and remainder by constants are linearized: `q = d / 2` with `d >= 0` becomes
`2q <= d < 2q + 2`. This is why `mid` needs no hint.

A contract block constrains the **boundary** of its scope, not every point inside it. A loop
invariant holds at the loop head: before the first iteration, after every iteration (when
the condition is tested again), and so after the loop. Inside the body it may be broken
for a while. In `lowerBound`, nothing needs to hold between `lo = mid + 1` and the next
test. Likewise, `requires` holds at entry and `ensures` at each `return`.

### Type invariants

```kotlin
struct Range(val start: Int, val end: Int) {
    contract { invariant(0 <= start <= end) }
    pure val length: Int get() = end - start    // proven >= 0 and no wrap
}
```

An invariant costs nothing at runtime. It is proven statically, and no code is emitted for
it (except under `--check-facts`):

- **Construction sites are obligations.** For a primary-constructor struct the invariant acts
  as a `requires` on the constructor: `Range(0, a.size)` is proven, while `Range(s, e)` needs
  a test first. A class with `init` blocks proves it at the end of construction, and
  construction code may not assume it before then.
- **Every read assumes it.** Any `r: Range` (parameter, field, array element) carries
  `0 <= r.start <= r.end`, so `r.length >= 0` and `Array<Int>(r.length)` needs no
  negative-length check.
- **Nothing breaks it later.** In phase 1, invariants may mention only `val` fields of
  `readonly` types or structs, and copies preserve them. A `var` field can change behind an
  alias, so an invariant over it needs effect reasoning (phase 4).

Without `0 <= start`, the checker rejects `length`: `start = Int.MIN_VALUE,
end = Int.MAX_VALUE` wraps.

Some values are made without a constructor. Each needs a rule:

- **Zero/default values** (zeroed storage, the IR's `default`, registers read before being
  written): the compiler checks the invariant against the type's zero value. If it fails, the
  type has no default. It cannot be zero-initialized, and an array of it needs an init lambda.
- **`bytes.asRef<T>(i)`** reinterprets raw bytes, so it is rejected for types with invariants.
  A checked variant could test the invariant and return an error.
- **`@C` / FFI structs** are `@Trusted` boundaries, like externs.
- **Unboxing** (`boxed as Range`) is safe: the box was made from a real `Range`.

### Spec vocabulary

The following can appear in clauses:

- Integer and boolean expressions over parameters, locals in scope, `result`, and `old(e)`.
- `a.size` / `s.length` (immutable, so always stable) and `val` fields of readonly
  objects and structs.
- `x != null`, `x is T`.
- Calls to `pure fun`s and `pure val` getters (§4).

### Traits and generics

- A trait method's contract binds every implementation. An implementation may add its own
  block, but its `requires` must follow from the trait's and its `ensures` must imply the
  trait's. The checker proves both. Calls through a trait (`call.iface`) use the trait's
  contract. This is the "guarantee only if every target provides it" rule from
  [function effects](design.md#function-effects-infer-first).
- Generic code is checked once against its bounds, as sema already does. Contracts do not
  depend on `T`, apart from nullness, which is already part of the type.

### Boundaries

These are the only places a fact is *assumed* without proof. Each is explicit:

- **Externs** (`@Native`, `@C`, `@Intrinsic`): a contract on an extern is marked
  `@Trusted`. With `--check-facts` it is checked at runtime (§7).
- **Entry points** (`main`, `@Test`, `indy` targets, anything reachable without a checked call
  site): their `requires` becomes a real check at entry, emitted by the compiler.
- **Closures:** phase 1 function types carry no contracts, so facts do not cross a closure
  call. A lambda's body is checked with no assumptions about its parameters. (`pure` does
  cross; see §4.)

## 4. Purity

### Inferred effects (for the optimizer)

The compiler computes five bits for every function, bottom-up over the call graph:

| Effect bit | Reuse result (CSE) | Delete unused call | Hoist out of loop |
|---|---|---|---|
| writes existing memory | must be clear | must be clear | must be clear |
| reads mutable state (`var` fields, globals, array elements) | must be clear (or nothing written in between) | — | must be clear (or loop-invariant) |
| allocates an identity-visible object (`===` differs) | must be clear | — | must be clear |
| may trap | — | must be clear | must be clear, or the loop proven to run |
| may not terminate | — | must be clear | must be clear |

Recursive cycles get "may not terminate". Thanks to the closed world, a trait call gets the
intersection over every implementation it might reach, and an unknown closure gets "unknown".
The summaries go into the image beside the facts table. The verifier **recomputes** them
instead of trusting them, since that's a cheap pass over the IR.

The JIT then extends local value numbering, LICM and dead-code removal from instructions to
`call`. `Int` arithmetic like `x*y + x*y` is already numbered within a block, so the gain is
for calls:

```kotlin
v.length() + v.length()                   // one call
a * b + a * b                             // struct `operator fun times`: one call
for (i in 0..<n) s += xs[i] * scale(k)    // scale(k) hoisted when it cannot trap
```

Inlining already covers tiny functions. Inferred purity helps with bodies too big to inline,
recursive functions, T0 and precompiled code, and reuse across blocks.

Inferred effects are an implementation fact. Editing the body may lose them, which may make
code slower but never breaks another module.

### `pure fun` (declared, for contracts)

```kotlin
pure fun inBounds(a: Array<Int>, i: Int): Boolean = 0 <= i < a.size
```

`pure` is a checked promise:

- It writes no existing memory.
- It reads no mutable state, so its result depends only on its arguments.
- It allocates nothing identity-visible.
- It terminates: it is non-recursive, or recursive with a `decreases` clause.
- It cannot trap under its own `requires`. Its body is checked as in strict mode (§7): every
  index, division, `!!`, cast and unwrap is proven safe, and it has no `throw` and no failing
  `check`. It may still return error values (`E!T`).

So a spec never traps. Calling a `pure fun` inside a spec only means proving its `requires`,
the same obligation as any call. The optimizer may delete or hoist a pure call whose
`requires` is proven, not only reuse it. Only `pure` functions may appear in specs. `pure` is
part of the exported contract, so removing it is an API change. An erased build still calls
`pure` functions as ordinary functions.

### Properties

A getter is a function. Its effects are inferred like any other, and there is no special rule
for `val`: `val isEmpty get() = count == 0` reads a `var` and is not pure. To use a getter in
specs, declare it on the property:

```kotlin
pure val length: Int get() = end - start
```

### Pure function types

`pure (T) -> R` is a function type whose values are pure. Function types are otherwise
exact ([invariance](design.md#invariance)). The one allowed conversion is `pure (T) -> R` to
`(T) -> R`, like `String` to `String?`. Converting an impure function type to a pure one is a
type error.

Write it only where the callee **relies** on purity. It doesn't help optimize, because
inference already sees the lambda after inlining:

```kotlin
pure fun all(a: Array<Int>, p: pure (Int) -> Boolean): Boolean   // usable in specs
fun <K, V> memoize(f: pure (K) -> V): (K) -> V                    // caching is only correct if pure
fun <T> parallelMap(xs: List<T>, f: pure (T) -> T): List<T>       // reordering is only safe if pure
```

`map` keeps taking `(T) -> R`, so it still accepts a lambda that prints. A `map` that is pure
exactly when its lambda is would need effect polymorphism, modeled on error polymorphism
(`error E = {}`). It is deferred until there is a concrete need.

## 5. The checker

### Logic

The logic is quantifier-free and decidable:

- **Linear integer arithmetic** over mathematical integers. Each `Int`/`Long`/`UInt`/`ULong`
  term carries its range as an axiom.
- **Equality with uninterpreted functions** for `size`, `val` fields and opaque calls.
  Congruence closure exchanges equalities with arithmetic (Nelson–Oppen).
- **Booleans, nullness and type tests** as propositional atoms.
- **`pure fun` calls** are unfolded when non-recursive. Recursive ones are uninterpreted
  functions constrained by their `ensures`.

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

Lowering keeps contract clauses as side-table entries on the function and the loop headers,
not as instructions. The checker builds SSA in memory (as `jit/ssa.cpp` does, but in kit
under `compiler/proof/`) and generates verification conditions by strongest postcondition
along the dominator tree. It cuts loops at their headers, using invariants.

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

## 6. What the compiler and JIT get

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

Beside it, each body has its effect summary (§4).

The `kNonNull`/`kInBounds` instruction flags stay forbidden in IR text and images, as today.
The table is a separate image section the verifier checks: the kernel accepted the facts, and
the indices name instructions of the right kind. The loader then sets the flags on the code it
hands the JIT. The table is part of the implementation fingerprint
([build facts](design.md#build-facts-and-stable-identities)). Contract blocks and `pure` are
part of the exported-contract fingerprint, so changing a `requires` recompiles dependents.

Certificates are dropped from images by default. `kit build --keep-proofs` keeps them, and
`.klib` bundles always carry them, so the linker re-checks facts from code it did not compile
instead of trusting the producer.

### Consumers

- **T0 template and precompiled code** read the table directly. The baseline gets check
  elision with no SSA and no profile, which matters for `kit build` startup.
- **`elide_checks`** seeds its dominator walk with the facts, and keeps its own analysis for
  code without contracts.
- **Value numbering, LICM and dead-code removal** treat calls according to their effect
  summaries.
- **Inlining** maps a callee's facts through `Inlined::where`. Inside an inlined callee its
  `requires` holds, because the caller proved it at that site.
- **Loop versioning and vectorization** ([jit-improvements.md](../internals/jit-improvements.md)
  #9, #35) need no slow loop when the bounds are proven.
- **Generic specialization:** a proven `nonnull` contract on a shared body's `T` values is the
  proof that design.md requires before compiling a separate non-null implementation.

## 7. Safety and testing

- **Strict mode.** `[proofs] strict = true` in `kit.toml`, or `@Strict` on a declaration,
  turns every *implicit* trap into an obligation: array index, `!!`, null dereference, division,
  cast and unwrap. Each one must be proven, or written as an explicit `check` / `if` /
  error return. A strict module never raises an implicit `IndexOutOfBoundsException` or NPE.
- **`--check-facts`** (debug): every fact becomes a runtime assertion that traps with
  `proof violated: <fact> at <pos>`. Run the suite with it to catch solver, kernel or lowering
  bugs.
- **`KIT_TRUST_FACTS=0`**: the JIT ignores the table and the effect summaries. This is the
  oracle, like `KIT_SSA=0`. VM tests compare outcomes with and without facts over the
  `jit_tier_up` threshold matrix.
- **What is not covered:** `@Trusted` externs, `unsafeFreeze`, stack overflow and OOM. Data
  races on `var` fields also break facts. This is why phase 1 facts are about locals,
  immutable sizes and `val` fields only. It stays sound when green threads gain parallel
  mutators.

## 8. Tooling

- Diagnostics `unproven` (with a counterexample model), `not-inductive`, `too-complex`,
  `not-pure` and `trusted-boundary` go through `kit query diagnostics` and the LSP.
- A `redundant-check` analysis warning flags a `check`/`require`/`if` that is already proven.
  `kit fmt --fix` can remove it.
- `kit query facts FILE:LINE:COL` lists the facts at a point, and `kit query effects SYMBOL`
  shows a function's inferred effect bits. The LSP shows both on hover, and can show the
  elided checks inline.
- Code actions: "add `requires`" (lift the obligation to the caller's contract block),
  "insert `check`", "add inferred invariant" and "declare `pure`" (when inference says it is).
- `kit fmt` keeps a contract block first in its body and one clause per line.
- A `getter-writes` analysis warning flags a `val` getter whose inferred effects include a
  write. It is a lint, not a language rule (§4).

## 9. Phases

| Phase | Scope | Payoff |
|---|---|---|
| **P1** | Inferred effect summaries (§4) in the image, recomputed by the verifier; call value numbering, LICM and dead-call removal in the JIT; `kit query effects`; `getter-writes` lint; `KIT_TRUST_FACTS=0` | Cheaper calls in all existing code, with no new syntax and no seed promotion |
| **P2** | Contract blocks with `requires`/`ensures` over ints, sizes and nullness; flow facts; difference-logic solver; `facts` table + kernel; T0/T2/T3 consumption; `--check-facts` | Bounds/null checks gone wherever stated |
| **P3** | `pure fun` / `pure val` in specs; Simplex + branch-and-bound with Farkas certificates; `invariant` on loops and types; trait contracts; strict mode; bounded quantifiers over immutable arrays (`all(a) { it >= 0 }`, `sorted(a)`); counterexamples in the LSP | Critical modules with no implicit traps; sortedness-dependent algorithms |
| **P4** | `pure (T) -> R`; recursive `pure fun` with `decreases`; `proof fun` lemmas (ghost, erased) | Facts through higher-order code |
| **P5** | Facts over `var` fields and mutable arrays, using the effect summaries; bit-precise reasoning for `xor`/`and`/shifts | Facts survive calls; hashing and bit tricks |

P1 needs no syntax. From P2 on, new syntax used in `compiler/` or `driver/` needs a promoted
seed first (AGENTS.md).

## 10. Open questions

None at the moment. Detailed design questions belong to each phase, starting with P1's effect
summaries.
