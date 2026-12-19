# Proofs: contracts the compiler checks for every input

**Status: P1a implemented (2026-12-18).** The Kit effect analysis (`compiler/effects/`, run after verification) infers effects and
checks the optional [Effects section](../internals/image.md#sections) on linked
images. The current JIT ignores the section. Contracts and optimization remain proposals.

Inspect a linked image with `kit ir inspect --effects app.kimg [NAME]`. For source,
use `kit query effects SYMBOL --path PROJECT [--explain] [--json]`. A
`FILE:LINE:COL` target selects a specific overload. Computed properties select
their getter. The JSON `effects` array is empty when all six bits are clear.
`--explain` gives one witness per effect, in JSON under `explanations` keyed
by effect name. Each path ends at an instruction, extern or cycle. It explains
a possibility, without claiming the path executes on a particular input.

The LSP shows these summaries on hover. It caches the results for the current
workspace snapshot, including unsaved edits. The LSP and `kit query diagnostics`
warn with `getter-writes` when a computed `val` getter can reach an explicit
store to potentially existing memory. Unknown calls alone do not trigger this
lint. The lint requires an error-free workspace.

Decided so far (user, 2026-12-18):

- Contract blocks (§3), with `result` in `ensures`.
- Purity is inferred for the optimizer and declared for contracts (§4).
- An unproven obligation is a compile error, never a fallback runtime check. Unchecked
  entry points have an explicit boundary rule (§3).
- Contracts and strict mode are opt-in, meant for performance-critical code and critical
  business logic. `std` is not strict by default.
- Inferred effects ship first, then contracts (§9).
- Proof certificates are kept in `.klib` bundles only, unless `--keep-proofs` is passed.
- A `pure fun` is proven trap-free under its own `requires` (§4).
- A contract goes first in a block body, and otherwise right after the signature, including
  before `= expr` (§3).

Decided (user, 2026-12-18, after review):

- Spec arithmetic is mathematical. Only code arithmetic wraps (§5).
- A struct invariant is assumed only for values read from storage that cannot tear (§3).
- `check` and `require` get their facts from a declared `ensures(condition)` in std, with no
  compiler special case (§3).
- Inside `ensures`, `result` is the return value and shadows any binding named `result` (§3).
- P1b keeps all six effect bits clear for every transformation. Relaxing reuse is an open
  question (§10).
- A loop invariant holds at the head, at the start of the body and on every back edge, but
  not necessarily in between (§3).

kit already proves a few things: nullability is a VM contract, the verifier checks byref
definite assignment (readonly construction is enforced by sema, not the verifier), and the tier 2/3 JIT removes
null and bounds checks it can show are redundant (`elide_checks`, [jit.md](../internals/jit.md)).
This design generalizes that into a **built-in proof checker**. Programmers state facts in
`contract { }` blocks: preconditions, postconditions, loop invariants and type invariants. The
compiler proves each one for **all** inputs, not just the ones a test happened to run. The JIT
then uses the proven facts at every tier, with no guard and no deopt.

## 1. Goals and non-goals

**Goals**

- **Static guarantees.** Given the boundary guarantees in §3, a stated fact must hold for
  every execution that reaches it, or the program does not compile. The checker never
  silently turns a failed proof into a runtime check.
- **Better code from proofs, not bets.** Proven facts remove bounds, null, division-by-zero,
  cast, `opt.unwrap` and negative-length checks. They give range facts for strength reduction
  and are the non-null contract that [design.md](design.md#generic-dictionaries-and-capabilities)
  asks for before specializing shared generics. This holds in T0, T2, T3 and precompiled code.
- **Cheaper calls.** Inferred purity lets the optimizer reuse, hoist and delete calls (§4).
- **Safety.** An opt-in strict mode makes every implicit trap in a module's own bodies either
  proven absent or an explicit, visible check (§7).
- **Predictable and fast.** The logic is decidable and the solver deterministic, with
  per-function, cacheable checks. The same input gives the same verdict on every machine.
- **Batteries included.** The solver is written in kit and lives in `compiler/`, like everything
  else. It has no Z3 dependency.

**Non-goals**

- A general theorem prover (Coq/Lean). There are no user tactics and no higher-order logic.
- Total correctness. Only `pure` functions require a termination proof (§4).
  Stack overflow and out-of-memory stay possible.
- Mandatory annotations. Code without contracts compiles and runs exactly as it does today,
  as long as it calls nothing with a `requires`. Opting in is per callee. Adding a `requires`
  to a function obliges every checked caller to prove it, so it is an API change (§6).

## 2. Principles

These follow kit's existing bets.

1. **Erasure.** Removing contracts must not change the behavior of checked code. The one
   production exception is the entry check for callers outside the proof system (§3).
   Debug assertions (`--check-facts`) are separate instrumentation.
2. **Unproven means an error, not a check.** If the checker cannot prove an obligation, it
   reports a compile error, with a model when available (§8). The programmer fixes it like a
   nullability error: add a test (`if`, `check`, early `return`), weaken the claim, or
   strengthen a precondition. A test establishes the fact afterwards, as a smart cast does.
3. **Facts are not bets.** Proven facts and profile speculation stay in separate lanes:

   | | Proven fact | Profile bet |
   |---|---|---|
   | Source | the proof checker, verified by the kernel | T1 profile |
   | Holds for | every execution | executions seen so far |
   | JIT cost | none: the check is deleted | guard + deopt entry |
   | Tiers | all (T0, precompiled, T2, T3) | T3 only |
   | Wrong means | a compiler bug or broken trusted promise | a deopt |

   A profile never becomes a fact, and a fact never needs a deopt.
4. **A small trusted kernel.** The solver and verification-condition generator are untrusted.
   The verifier checks each certificate against the linked IR, including the origin of
   every hypothesis (§5). The JIT trusts only facts the kernel accepted.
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

- `requires(P)` is proven at every checked call site and assumed in the body.
- `ensures(P)` is proven at every successful `return` and assumed only on the caller's
  success edge, never on an error or exception edge. Inside it, `result` is the return
  value and `old(e)` is `e` evaluated at entry. `result` shadows any parameter or local
  named `result`. `old(e)` only differs from `e` once specs can mention mutable state (P5).
- Several clauses of the same kind are a conjunction, and comparison chains (`0 <= i < n`)
  work as usual.

### Rules for the block

- **It is a declaration, not a statement.** It must be the first thing in a block body, at
  most one per body. Lowering records it as metadata (§5). `kit doc`, `kit query`, the LSP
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
  trait Buffer {
      fun size(): Int contract { ensures(result >= 0) }

      fun discard(limit: Int): Int
          contract {
              requires(limit >= 0)
              ensures(0 <= result <= limit)
          }
  }

  pure fun at(a: ImmutableArray<Int>, i: Int): Int {
      contract { requires(0 <= i < a.size) }
      return a[i]
  }

  pure fun half(n: Int): Int contract { requires(n >= 0) } = n / 2
  ```

| Where | Allowed clauses |
|---|---|
| `fun`, method, `constructor fun` | `requires`, `ensures`; `decreases` on recursive `pure fun` |
| trait method | `requires`, `ensures` |
| `while`, `do`, `for` body | `invariant` |
| immutable `struct` body | `invariant` (classes deferred; see below) |

### Call sites and flow facts

```kotlin
sum(a, 0, a.size)              // ok
sum(a, k, a.size)              // error[unproven]: requires 0 <= from
                               //   counterexample: k = -1, a.size = 0
if (0 <= k <= a.size) sum(a, k, a.size)   // ok: the test establishes the fact
check(0 <= k <= a.size)        // ok after this line (throws IllegalStateException otherwise)
sum(a, k, a.size)
```

`check` is not special. std declares it with a postcondition, proven from its body, and any
user-written guard can do the same:

```kotlin
fun check(condition: Boolean) {
    contract { ensures(condition) }
    if (!condition) throw IllegalStateException("check failed")
}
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

A loop invariant holds at three kinds of points:

- **The head**, before the test: proven on initial entry.
- **The start of the body**, after the test: holds together with the test. If the test can
  change state (`while (it.advance())`), prove the invariant here as well.
- **Every back edge**: the end of the body and every `continue`, after any loop update.

Between the start of the body and a back edge it may be temporarily false, which is what
allows updates such as `sum += a[i]; i++`.

- A false condition exits with the facts established on that edge. For `while`, this
  includes head facts preserved by the test. For `do`, the test follows the body.
- A `break` bypasses the head. It carries only facts proven at the break. After the loop,
  keep only facts established on every incoming exit, including zero iterations if possible.
- A `return` must meet the function's postcondition. Error and exception edges carry the
  state at the exit to their handlers, not an assumed loop invariant.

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
  a test first.
- **Every read assumes it.** Any `r: Range` (parameter, field, array element) carries
  `0 <= r.start <= r.end`, so `r.length >= 0` and `Array<Int>(r.length)` needs no
  negative-length check.
- **Nothing breaks it later.** Initially only immutable structs qualify. Clauses may depend
  only on stable values. A `val` reference does not make its referent immutable.
- **Reads never tear.** An immutable struct stored in a mutable slot (`var` field, mutable
  array element) can be torn by a concurrent write: `start` from one value and `end` from
  another. A read assumes the invariant only if it comes from immutable storage (parameter,
  local, `val` field, immutable array) or from a slot whose layout cannot tear (atomic-width
  flattened, or boxed). This is moot with today's single mutator, but it must hold before
  green threads ship. See [tearing prevention](object-model.md#4-tearing-prevent-by-default).

**Classes are deferred.** The [legacy constructor path](../internals/ir.md#readonly-fields)
can pass a half-built `this` to a method before an `init` block finishes. Proving the
invariant only at constructor return would let that method assume a false fact. Require
verified initialization and proof of the invariant before the first escape, including
virtual calls, on every construction path before admitting class invariants.

Without `0 <= start`, the checker cannot prove `length >= 0`: `start = Int.MIN_VALUE,
end = Int.MAX_VALUE` wraps. Wrapping itself is not a trap.

Some values are made without a constructor. Each needs a rule:

- **Zero/default values** (zeroed storage, the IR's `default`, registers read before being
  written): the compiler checks the invariant against the type's zero value. If it fails, the
  type has no default. It cannot be zero-initialized, and an array of it needs an init lambda.
  Generic code is the gap: `Array<T>(n)`, unused collection capacity and `defaultValue<T>()`
  ([ir.md](../internals/ir.md)) put zero values in `T` storage. This is open (§10).
- **`bytes.asRef<T>(i)`** reinterprets raw bytes, so it is rejected for types with invariants.
  A checked variant could test the invariant and return an error.
- **`@C` / FFI structs** are `@Trusted` boundaries, like externs.
- **Unboxing** (`boxed as Range`) is safe: the box was made from a real `Range`.

### Spec vocabulary

The following can appear in clauses:

- Integer and boolean expressions over parameters, locals in scope, `result`, and `old(e)`.
- `a.size` / `s.length` (immutable, so always stable) and stable `val` fields of immutable
  structs. Class fields require the construction guarantee above.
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

The checker distinguishes trusted promises, checked entry points and calls without contracts:

- **Externs** (`@Native`, `@C`, `@Intrinsic`): a contract on an extern is marked
  `@Trusted`. With `--check-facts` it is checked at runtime (§7).
- **Entry points** (`main`, `@Test`, `indy` targets, anything reachable without a checked
  call site): the compiler checks `requires` at runtime before entering the verified body
  from an unchecked caller. This is determined by the entry path, never by solver failure.
  Checked callers still have to prove the precondition. Reject an entry precondition that
  cannot be evaluated at that boundary. The check evaluates spec arithmetic mathematically,
  widened so that it cannot wrap (§5).
  A function with such a check has two entries: the verified body for checked callers, and
  an unchecked stub that runs the check and falls through. Direct calls from checked code
  target the body. Vtable and `call.iface` slots also use the body, because every caller
  through a trait proves the trait's precondition, which implies the implementation's.
  `indy` targets, function references and entry points use the stub. Inlining into an
  unchecked caller keeps the check.
- **Closures:** function types carry no pre- or postconditions. A lambda's body is checked
  without assumptions about its parameters beyond their types. A target with `requires`
  needs a wrapper that proves it before the call. `pure` can cross this boundary in P4 (§4).

## 4. Purity

### Inferred effects (for the optimizer)

The compiler computes six **may-effect** bits per function. A clear bit is a guarantee;
an unknown effect sets the bit.

- Writes existing memory, including through aliases, byrefs or captured variables.
- Reads mutable state, including globals, mutable array elements and fields that might
  still be under construction.
- Allocates an identity-visible object (`===` can distinguish repeated calls).
- Interacts with the outside world or scheduler, including I/O, time, randomness,
  synchronization and suspension.
- May trap or throw, including implicit checks and initialization triggered by the call.
- May not terminate. Set this for recursive cycles and every loop without a termination
  proof. Non-recursive functions can still loop forever.

Start with local effects and propagate by **union** to a fixed point over the linked call
graph. A virtual or trait call takes the union over all possible targets: one writer makes
the call a possible writer. Include effects of dispatch itself, such as a receiver check.
Unknown targets, unclassified operations and externs without a trusted summary get all
bits set. The verifier recomputes summaries from linked IR before accepting them in the
image, so adding an implementation cannot leave callers with stale guarantees.

The [implementation](../../compiler/effects/Effects.kit) visits reachable blocks
with an iterative depth-first traversal, including exception edges. A cycle
on the active path sets possible divergence. The call graph also propagates
divergence from recursive components. Explanations and store evidence stay in
the compiler. Only the six-bit mask is serialized.

- [Indirect calls](../../compiler/effects/EffectTargets.kit) include every linked
  concrete implementation of the trait slot, across generic instantiations and
  defaults. Closure calls follow local definitions through moves and null checks.
  Any unknown source, including a closure parameter, forces all bits. Generic
  `call.t` dispatch also keeps all bits.
- [Local effects](../../compiler/effects/LocalEffects.kit) distinguish immutable arrays
  from read-only views. Readonly fields retain a possible read of mutable memory
  for legacy primary constructors and immortal initialization. A store can be
  classified as initialization if the allocation is within the preceding 32
  instructions in the same block and intervening instructions preserve freshness.
  An alias, escape or uncertain case keeps the write bit.
- Native handlers are replaceable and C bodies are opaque. Both retain all
  effects. The compiler recognizes the exit intrinsic. Lazy initializers and
  unaudited operations remain conservative.

P1 starts conservatively: require **all six bits clear** for each transformation. Preserve
argument evaluation and any checks at the call site. Enable the transformations in order:

1. **Reuse (CSE):** the first successful call dominates the second, with the same target,
   type arguments, receiver and argument values.
2. **Delete:** the result is unused, including any error outcome. Do not remove control
   flow that distinguishes success from failure.
3. **Hoist (LICM):** the target and operands are loop-invariant and available at the
   destination. Never hoist a potentially trapping call in P1. A nonempty loop can skip
   the call, or perform an observable write before it throws.

For calls meeting these conditions:

```kotlin
v.length() + v.length()                   // one call
a * b + a * b                             // struct `operator fun times`: one call
for (i in 0..<n) s += xs[i] * scale(k)    // scale(k) hoisted
```

Inlining already covers tiny functions. Inferred purity also helps with bodies too big
to inline, and allows reuse across blocks.

Inferred effects are an implementation fact. Editing the body may lose them, which may make
code slower but never breaks another module.

### `pure fun` (declared, for contracts)

```kotlin
pure fun inBounds(a: Array<Int>, i: Int): Boolean = 0 <= i < a.size
```

`pure` is a checked promise:

- It writes no existing memory and has no external or scheduler effects.
- It reads no mutable state, so its result depends only on its arguments.
- It allocates nothing identity-visible.
- It terminates under its `requires`. Prove termination of every loop and every callee.
  Initially accept only loops with a proven finite trip count and reject recursion. In P4
  a recursive cycle needs a well-founded `decreases` measure proven to decrease on every
  recursive step, including mutual recursion. An annotation alone proves nothing.
- It cannot trap under its own `requires`. Its body is checked as in strict mode (§7): every
  index, division, `!!`, cast and unwrap is proven safe, and it has no `throw` and no failing
  `check`. It may still return error values (`E!T`).

Every spec expression must itself be well-defined. Prove each division safe and each
`pure fun` call's `requires` on the path where it is evaluated. The optimizer may use a
conditional guarantee only where its precondition holds, including at a proposed hoist
destination. `pure` is part of the exported contract, so removing it is an API change.
An erased build still calls `pure` functions as ordinary functions.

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
pure fun all(a: ImmutableArray<Int>, p: pure (Int) -> Boolean): Boolean
fun <K, V> memoize(f: pure (K) -> V): (K) -> V                    // caching is only correct if pure
fun <T> parallelMap(xs: List<T>, f: pure (T) -> T): List<T>       // reordering is only safe if pure
```

`map` keeps taking `(T) -> R`, so it still accepts a lambda that prints. A `map` that is pure
exactly when its lambda is would need effect polymorphism, modeled on error polymorphism
(`error E = {}`). It is deferred until there is a concrete need.

## 5. The checker

### Logic

The core logic is quantifier-free and decidable. Bounded array predicates are a separate
extension (§9), not an assumption of the core solver.

- **Linear integer arithmetic** over mathematical integers. Each `Int`/`Long`/`UInt`/`ULong`
  term carries its range as an axiom.
- **Equality with uninterpreted functions** for `size`, `val` fields and opaque calls.
  Congruence closure exchanges equalities with arithmetic (Nelson–Oppen).
- **Booleans, nullness and type tests** as propositional atoms.
- **`pure fun` calls** with a known, non-recursive body can be unfolded. Record every
  unfolded body as a proof dependency (§6). Otherwise use an uninterpreted function
  constrained by the declared `ensures`.

**Spec arithmetic is mathematical.** `+`, `-`, `*` and comparisons inside a contract clause
are over unbounded integers. `requires(from + len <= a.size)` means the true sum, so it cannot
pass because of a wrap. A clause has no wrapping semantics to get wrong, and the runtime entry
checks (§3) evaluate it widened.

**Code arithmetic wraps.** IR `add`/`sub`/`mul` wrap ([ir.md](../internals/ir.md)). When a fact
about code uses `x + y`, the checker emits a *no-wrap obligation*. If that obligation is
proven, the term is the mathematical sum. If not, the result is an unknown value in the
type's range. Ordinary code does not fail to compile because of this. The fact just isn't
available. Facts proven this way are also reusable by the JIT (`nowrap` below).

### Where it runs

The checker runs on **lowered IR**, after lowering and before verification, not on the AST.
No IR transformation may run between the proof pass and linking: certificates refer to
instruction indices, and the kernel checks them against the final linked IR. A future
compiler-side pass that rewrites IR must either run before the checker or carry the
certificates through its rewrite.

- Facts describe the instructions the JIT will run. Correctly translating the source
  contract to IR remains the responsibility of lowering.
- Facts attach to instruction indices, which is what the JIT and image need.
- Diagnostics map back through [source positions](../internals/ir.md#source-positions).

Lowering keeps clauses in a side table on functions and loop headers. Only boundary
checks and debug assertions generate instructions. The checker builds SSA in memory (as
`jit/ssa.cpp` does, but in kit under `compiler/proof/`) and generates verification
conditions over the control-flow graph. It merges incoming states at joins, including
error and exception paths, and cuts loops at their headers using invariants.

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
not "unproven". That way the verdict never depends on machine speed. It can still change
between compiler versions when the solver changes, so a corpus of pinned verdicts guards
against regressions.

### Certificates and the kernel

A certificate must prove a fact **at a particular instruction**, not just a formula supplied
by the solver. For example, a valid proof of `i < a.size` cannot justify a load from `b`,
or even a load from `a` after `i` has been reassigned.

The kernel (`compiler/verify/VerifyProof.kit`) checks two things without searching:

1. **IR to obligation.** Starting from verified linked IR and contract metadata, derive the
   required conclusion from the instruction and its operands. Check register definitions
   and SSA versions, branch conditions, all incoming edges at joins, and the state visible
   to error and exception handlers. Check loop initiation and preservation on every back
   edge. A call may contribute a postcondition only on success, with the actual arguments
   substituted and its precondition discharged. Check entry assumptions against callers
   or boundary checks, and validate any unfolding against the linked body. No hypothesis
   is valid merely because the producer listed it.
2. **Obligation to proof.** Replay the certificate using only those hypotheses. Reject
   missing cases, mismatched conclusions and unsupported steps. Use exact arithmetic so
   overflow in the verifier cannot validate an invalid certificate.

Certificate forms grow with the solver:

- **Difference logic (P2):** paths of justified inequalities whose weights imply the
  requested bound, or a negative cycle proving a path unreachable.
- **Branch and null facts (P2):** checked tests and case splits covering every predecessor.
- **Infeasibility over the rationals:** Farkas multipliers. A non-negative combination of
  inequalities yields a contradiction, e.g. `0 <= -1`.
- **Integer splits:** a tree of `x <= k ∨ x >= k+1` cases with a Farkas leaf at each end.
- **Equalities:** chains of congruence steps.

Both the IR rules and certificate replay are trusted. The producer's SSA builder,
invariant inference, verification-condition generator and solver are not. A rejected
certificate never authorizes a JIT optimization.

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
| `exact r C` | dynamic class of `r` is `C` (producer open, §10) | direct call, no `cast` check |

Beside it, each body has its effect summary (§4).

The `kNonNull`/`kInBounds` instruction flags stay forbidden in IR text and images, as today.
The verifier admits a fact to the image table only after the kernel checks it against the
final linked instruction (§5). The loader sets flags on the code it hands the JIT from
that verified table. The table is part of the implementation fingerprint
([build facts](design.md#build-facts-and-stable-identities)). Contract blocks and `pure` are
part of the exported-contract fingerprint, so changing a `requires` recompiles dependents.

The proof cache key also includes the implementation fingerprints of all bodies unfolded
by the proof, transitively. Changing a helper's body invalidates proofs that unfolded it
even when its signature and contract are unchanged. Callers using only its declared
contract need no new proof for that edit.

`.klib` bundles always carry certificates. The linker rechecks them against the linked
program, including proof dependencies, before stripping certificates from the final image
unless `kit build --keep-proofs` is set. A stripped image relies on the VM's existing
[verified-input assumption](../internals/ir.md#execution); its table alone is not a proof
that another linker can import.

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
  turns each *implicit* trap in the checked body into an obligation: array index, negative
  length, `!!`, null dereference, division, cast and unwrap. Prove it safe or handle it
  explicitly with `check`, `if` or an error return. Strictness alone does not guarantee
  that a non-strict callee cannot throw.
- **`--check-facts`** (debug): every fact becomes a runtime assertion that traps with
  `proof violated: <fact> at <pos>`. Run the suite with it to catch solver, kernel or lowering
  bugs.
- **`KIT_TRUST_FACTS=0`**: the JIT ignores the table and the effect summaries. This is the
  oracle, like `KIT_SSA=0`. VM tests compare outcomes with and without facts over the
  `jit_tier_up` threshold matrix.
- **P1 release gate:** compare return values, output, writes and exception order with each
  transformation enabled and disabled. Include mixed-effect trait targets, unknown closures,
  I/O, and a conditional throwing call in a nonempty loop. Check that a non-recursive
  infinite loop retains its may-not-terminate bit and its call survives dead-code removal
  by inspecting the optimized IR, not by waiting for a timeout.
- **Kernel rejection tests:** keep a valid arithmetic proof but change its array operand,
  redefine the index, omit a predecessor or `continue` edge, use a success fact in a
  handler, or change an unfolded dependency. Reject each stale or incomplete proof.
- **What is not covered:** `@Trusted` externs, `unsafeFreeze`, stack overflow and OOM. Data
  races on mutable state also break facts. P2 relies only on local values, immutable sizes
  and nullness, not on mutable memory remaining unchanged across calls.

## 8. Tooling

- Diagnostics `unproven`, `not-inductive`, `too-complex`, `not-pure` and `trusted-boundary`
  go through `kit query diagnostics` and the LSP. Label a model a **counterexample** only
  after validating that the input really violates the obligation under IR semantics.
  Unknown wrapping results and opaque calls can produce spurious models; label those
  **possible counterexamples**. A budget exhaustion is not evidence of a failing input.
- A `redundant-check` analysis warning flags a `check`/`require`/`if` that is already proven.
  `kit fmt --fix` can remove it.
- `kit query facts FILE:LINE:COL` lists the facts at a point, and `kit query effects SYMBOL`
  shows a function's inferred effect bits. The LSP shows both on hover, and can show the
  elided checks inline.
- Code actions: "add `requires`" (lift the obligation to the caller's contract block),
  "insert `check`", "add inferred invariant" and "declare `pure`" (when inference says it is).
- `kit fmt` keeps a contract block first in its body and one clause per line.
- The `getter-writes` lint uses explicit store evidence from the effect analysis (§4).

## 9. Phases

The planned Kit JIT is the first consumer of effect summaries for optimization.
Keep inference, image validation and inspection in Kit. Leave the current C++ JIT
unchanged. The handoff to the Kit JIT uses these rules:

- Index summaries by function index in the final linked image. Bits 0 through 5
  mean write, read, allocation, external interaction, trap and possible divergence,
  respectively. Store evidence used by the getter lint stays private to analysis.
- Recompute summaries after linking and validate any stored summaries against
  that result. Never reuse indices across relinking. Missing or unverified data
  must give the consumer all six effects, just like unknown targets.
- Test the producer independently by comparing recomputed summaries with image
  round trips and by rejecting stale summaries after changing callees. When the
  Kit JIT starts consuming them, add the §7 runtime switch and compare execution
  with and without each optimization.

| Phase | Scope | Payoff |
|---|---|---|
| **P1a** | Conservative effect summaries in the image, recomputed by the verifier; `kit query effects`, `getter-writes` and image validation tests | Inspect effects before changing generated code |
| **P1b** | In the Kit JIT, add `KIT_TRUST_FACTS=0` and differential tests. Enable call CSE, then dead-call removal, then nontrapping LICM under §4; pass the §7 gate for each | Cheaper calls in existing code |
| **P2** | `requires`/`ensures` over integers, immutable sizes and nullness; flow facts, difference logic, IR-checked certificates, `facts` table, `--check-facts` | Elide verified bounds/null checks in T0, precompiled code, T2 and T3 |
| **P3a** | Simplex, integer splits, Farkas certificates, loop invariants and model diagnostics | Prove arithmetic such as `lowerBound` |
| **P3b** | Non-recursive `pure fun` / `pure val`, unfolding dependencies, immutable struct invariants and trait contracts | Reusable specifications and valid-by-construction values |
| **P3c** | Strict mode for implicit traps | Opt-in checks for critical modules |
| **P3d** | Separate solver and certificate rules for bounded predicates over immutable arrays (`sorted(a)`) | Sortedness-dependent algorithms |
| **P4** | `pure (T) -> R`; recursive `pure fun` with `decreases`; `proof fun` lemmas (ghost, erased) | Facts through higher-order code |
| **P5** | Facts over `var` fields and mutable arrays, using the effect summaries; bit-precise reasoning for `xor`/`and`/shifts | Facts survive calls; hashing and bit tricks |

P1 needs no syntax. From P2 on, new syntax used in `compiler/` or `driver/` needs a promoted
seed first (AGENTS.md).

## 10. Open questions

- **Before P1b:** Which intrinsics and runtime calls get audited summaries? Until classified,
  they retain all effects. Which loop shapes, if any, merit an early termination proof?
- **After P1b:** Should reuse (CSE) ignore the may-trap and may-not-terminate bits? If the
  first call dominates and succeeded, a call with no writes, no mutable reads, no
  identity-visible allocation and no external effects succeeds again with the same
  arguments. Most functions carry may-trap from implicit checks, so this decides how much
  P1b's reuse actually covers. Decide once the §7 differential gate has data.
- **Before P3b (pure):** Which built-in types are identity-free (`String`, error values)? If
  `===` can distinguish them, a `pure fun` cannot build a string or allocate an error.
- **Before P3b (invariants):** How does generic code that puts zero values in `T` storage
  coexist with a struct whose invariant fails at zero? One candidate mirrors non-null refs:
  the zero value may sit in storage, and a load from storage that may hold it traps
  "uninitialized value". Banning such invariants would rule out `ArrayList<Range>`.
- **Before `exact` facts:** What produces them: allocation sites, final classes, or both?
- **Before P2:** Should certificates carry checked SSA mappings or should the verifier
  reconstruct them? How much replay work and certificate space do real `.klib`s need?
- **Before class invariants:** Which construction paths can prove initialization and the
  invariant before `this` escapes? See [object construction](object-construction.md).
- **Before P3d:** Which bounded predicates admit deterministic, checkable proofs without
  enumerating array elements? Keep unsupported predicates outside the spec vocabulary.
