# Proofs: contracts the compiler checks for every input

Status: proposal. Inferred effects (P1a) ship; see [effects](../internals/effects.md). The
contracts, `pure`, the proof checker and the optimizer plans below are not implemented.
Names in this document that the compiler does not have yet are marked *(proposed)*.

Kit already proves a few things: nullability is a VM contract, the verifier checks byref
definite assignment (readonly construction is enforced by sema, not the verifier), and the
tier 2/3 JIT removes null and bounds checks it can show are redundant (`elide_checks`,
[jit.md](../internals/jit.md)). This design generalizes that into a **built-in proof checker**.
Programmers state facts in `contract { }` blocks: preconditions, postconditions, loop invariants
and type invariants. The compiler proves each one for **all** inputs, not just the ones a test
happened to run. The JIT then uses the proven facts at every tier, with no guard and no deopt.

## Key decisions

- Contract blocks carry `requires`, `ensures` (where `result` is the return value and shadows any
  local named `result`), `invariant` and `decreases`. A block comes first in a body.
- An unproven obligation is a compile error. A failed proof never becomes a runtime check, except
  for the entry check that unchecked callers need (§3).
- Contracts and strict mode are opt-in. `std` is not strict by default.
- Purity is inferred for the optimizer and declared for contracts. A `pure fun` is proven
  trap-free under its own `requires`.
- Spec arithmetic is mathematical. Only code arithmetic wraps (§5).
- A struct invariant is assumed only for values read from storage that cannot tear (§3).
- `check` and `require` get their facts from a declared `ensures` in std. The compiler has no
  special case for them.
- A loop invariant holds at the head, at the start of the body and on every back edge, but not
  necessarily in between (§3).
- Effects ship before contracts. P1b keeps all six effect bits clear for each transformation.
- Proof certificates are kept in `.klib` bundles. Linked images drop them unless a keep flag is
  passed *(proposed `kit build --keep-proofs`)*.

## 1. Goals and non-goals

**Goals**

- **Static guarantees.** Given the boundary rules in §3, a stated fact must hold for every
  execution that reaches it, or the program does not compile.
- **Better code from proofs, not bets.** Proven facts remove bounds, null, division-by-zero,
  cast, `opt.unwrap` and negative-length checks. They also give range facts for strength
  reduction. This holds in T0, T2, T3 and precompiled code. Proven `nonnull` facts on a shared
  generic body are the proof that [design.md](design.md#generic-dictionaries-and-capabilities)
  requires before compiling a separate non-null implementation.
- **Cheaper calls.** Inferred purity lets the optimizer reuse, hoist and delete calls (§4).
- **Safety.** An opt-in strict mode makes every implicit trap in a module's own bodies either
  proven absent or an explicit, visible check (§7).
- **Predictable.** The logic is decidable and the solver deterministic, with per-function,
  cacheable checks. The same input gives the same verdict on every machine.
- **No external solver.** The solver is written in kit and lives in `compiler/`, like everything
  else.

**Non-goals**

- A general theorem prover (Coq/Lean). No user tactics, no higher-order logic.
- Total correctness. Only `pure` functions require a termination proof (§4). Stack overflow and
  out-of-memory stay possible.
- Mandatory annotations. Code without contracts compiles and runs as it does today, as long as
  it calls nothing with a `requires`. Adding a `requires` to a function obliges every checked
  caller to prove it, so it is an API change (§6).

## 2. Principles

1. **Erasure.** Removing contracts must not change the behavior of checked code. The one
   production exception is the entry check for callers outside the proof system (§3). Debug
   assertions (`--check-facts`, §7) are separate instrumentation.
2. **Unproven means an error, not a check.** The programmer fixes it like a nullability error:
   add a test (`if`, `check`, early `return`), weaken the claim, or strengthen a precondition. A
   test establishes the fact afterwards, as a smart cast does.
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
   The verifier checks each certificate against the linked IR, including the origin of every
   hypothesis (§5). The JIT trusts only facts the kernel accepted.
5. **Modular.** A function is checked against its own body and the *contracts* of what it calls,
   never their bodies. The exception is `pure fun` bodies, which specs unfold. Checking is per
   function, parallel and cached by fingerprint.
6. **Infer for the optimizer, declare for contracts.** What the compiler infers (purity, ranges)
   may change when a body changes and only makes code faster. What other code relies on
   (contracts, `pure`) is declared, checked and part of the exported API.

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
- `ensures(P)` is proven at every successful `return` and assumed only on the caller's success
  edge, never on an error or exception edge. `old(e)` means `e` at entry. It differs from `e`
  only once specs can mention mutable state (P5).
- Several clauses of one kind are a conjunction. Comparison chains (`0 <= i < n`) work as usual.

### Rules for the block

- **A declaration, not a statement.** It is the first thing in a block body, at most one per
  body. Lowering records it as metadata (§5). `kit doc`, `kit query`, LSP hover and `.klib`
  signatures show it with the declaration.
- **Only clauses.** `requires`, `ensures`, `invariant` and `decreases`, each with one spec
  expression. These four names are keywords only inside `contract { }`.
- **Without a block body** (trait methods, expression bodies), the block goes right after the
  signature. An expression body whose contract no longer fits on the signature line becomes a
  block body.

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
check(0 <= k <= a.size)        // ok after this line (throws otherwise)
sum(a, k, a.size)
```

`check` is not special. std declares it with a postcondition, proven from its body:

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
inferred. For a `while` loop the checker tries inference first (§5). If that fails, the
programmer states the invariant at the top of the body:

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

A loop invariant holds at three points:

- **The head**, before the test: proven on initial entry.
- **The start of the body**, after the test. If the test can change state (`while (it.advance())`),
  prove the invariant here as well.
- **Every back edge**: the end of the body and every `continue`, after any loop update.

Between the start of the body and a back edge it may be temporarily false, which allows updates
such as `sum += a[i]; i++`.

- A false condition exits with the facts established on that edge.
- A `break` carries only facts proven at the break. After the loop, keep only facts established on
  every incoming exit.
- A `return` must meet the function's postcondition. Error and exception edges carry the state at
  the exit, not an assumed loop invariant.

### Type invariants

```kotlin
struct Range(val start: Int, val end: Int) {
    contract { invariant(0 <= start <= end) }
    pure val length: Int get() = end - start    // proven >= 0 and no wrap
}
```

An invariant costs nothing at runtime. It is proven statically (except under `--check-facts`):

- **Construction sites are obligations.** For a primary-constructor struct the invariant acts as
  a `requires` on the constructor: `Range(0, a.size)` is proven, `Range(s, e)` needs a test first.
- **Every read assumes it.** Any `r: Range` carries `0 <= r.start <= r.end`, so `r.length >= 0`
  and `Array<Int>(r.length)` needs no negative-length check.
- **Nothing breaks it later.** Only immutable structs qualify. Clauses may depend only on stable
  values. A `val` reference does not make its referent immutable.
- **Reads never tear.** An immutable struct stored in a mutable slot can be torn by a concurrent
  write. A read assumes the invariant only if it comes from immutable storage (parameter, local,
  `val` field, immutable array) or from a slot whose layout cannot tear (atomic-width flattened,
  or boxed). This is moot with today's single mutator, but must hold before green threads ship.
  See [object model](object-model.md#4-tearing-prevent-by-default).

**Classes are deferred.** Source cannot pass a half-built `this` (no `init` blocks, and every
constructor is an object literal that stores all fields right after allocation). The verifier does
not prove this, though. Class invariants need verified initialization and proof of the invariant
before the first escape on every construction path (see [construction](construction.md)).

Without `0 <= start`, the checker cannot prove `length >= 0`: `start = Int.MIN_VALUE,
end = Int.MAX_VALUE` wraps. Wrapping itself is not a trap.

Some values are made without a constructor:

- **Zero/default values** (zeroed storage, the IR's `default`, registers read before being
  written). The compiler checks the invariant against the type's zero value. If it fails, the type
  has no default and an array of it needs an init lambda. Generic code is the gap: `Array<T>(n)`
  and `defaultValue<T>()` ([ir.md](../internals/ir.md)) put zero values in `T` storage. Open (§10).
- **`bytes.asRef<T>(i)`** reinterprets raw bytes, so it is rejected for types with invariants.
- **`@C` / FFI structs** are `@Trusted` boundaries, like externs.
- **Unboxing** (`boxed as Range`) is safe: the box was made from a real `Range`.

### Spec vocabulary

- Integer and boolean expressions over parameters, locals in scope, `result` and `old(e)`.
- `a.size` / `s.length` and stable `val` fields of immutable structs. Class fields need the
  construction guarantee above.
- `x != null`, `x is T`.
- Calls to `pure fun`s and `pure val` getters (§4).

### Traits and generics

- A trait method's contract binds every implementation. An implementation's `requires` must follow
  from the trait's, and its `ensures` must imply the trait's. Calls through a trait use the
  trait's contract. This is the "guarantee only if every target provides it" rule from
  [design.md](design.md#function-effects-infer-first).
- Generic code is checked once against its bounds, as sema already does. Contracts do not depend
  on `T`, apart from nullness, which is already part of the type.

### Boundaries

- **Externs** (`@Native`, `@C`, `@Intrinsic`) carry a `@Trusted` contract. With `--check-facts`
  it is checked at run time (§7).
- **Entry points** (`main`, `@Test`, `indy` targets, anything reachable without a checked call
  site) check `requires` at run time before entering the verified body from an unchecked caller.
  This is decided by the entry path, never by solver failure. Checked callers still prove the
  precondition. The check evaluates spec arithmetic widened so it cannot wrap (§5).
  A function with such a check has two entries: the verified body for checked callers, and an
  unchecked stub that runs the check and falls through. Direct calls and trait slots use the body,
  because every trait caller already proves the trait's precondition. `indy` targets, function
  references and entry points use the stub. Inlining into an unchecked caller keeps the check.
- **Closures:** function types carry no pre- or postconditions. A lambda's body is checked without
  assumptions about its parameters beyond their types. A target with `requires` needs a wrapper
  that proves it before the call. `pure` can cross this boundary in P4 (§4).

## 4. Purity

### Inferred effects (shipped)

The six may-effect bits, the local rules, call handling and the tooling are in
[effects](../internals/effects.md). Inferred effects are an implementation fact. Editing a body
may lose them, which may make code slower but never breaks another module.

### Optimizer rules (P1b, proposed)

P1 starts conservatively: require **all six bits clear** for each transformation. Preserve argument
evaluation and any checks at the call site. Enable the transformations in order:

1. **Reuse (CSE):** the first successful call dominates the second, with the same target, type
   arguments, receiver and argument values.
2. **Delete:** the result is unused, including any error outcome. Do not remove control flow that
   distinguishes success from failure.
3. **Hoist (LICM):** the target and operands are loop-invariant and available at the destination.
   Never hoist a potentially trapping call in P1. A nonempty loop can skip the call, or perform an
   observable write before it throws.

```kotlin
v.length() + v.length()                   // one call
a * b + a * b                             // struct `operator fun times`: one call
for (i in 0..<n) s += xs[i] * scale(k)    // scale(k) hoisted
```

Inlining already covers tiny functions. Inferred purity also helps bodies too big to inline, and
allows reuse across blocks.

### `pure fun` (declared, for contracts; proposed)

```kotlin
pure fun inBounds(a: Array<Int>, i: Int): Boolean = 0 <= i < a.size
```

`pure` is a checked promise:

- It writes no existing memory and has no external or scheduler effects.
- It reads no mutable state, so its result depends only on its arguments.
- It allocates nothing identity-visible.
- It terminates under its `requires`. Initially accept only loops with a proven finite trip count
  and reject recursion. In P4 a recursive cycle needs a well-founded `decreases` measure, proven to
  decrease on every recursive step, including mutual recursion. An annotation alone proves nothing.
- It cannot trap under its own `requires`. Its body is checked in strict mode (§7). It may return
  error values (`E!T`).

Every spec expression must be well-defined: prove each division safe, and each `pure fun` call's
`requires` on the path where it is evaluated. The optimizer may use a conditional guarantee only
where its precondition holds, including at a proposed hoist destination. `pure` is part of the
exported contract, so removing it is an API change. An erased build still calls `pure` functions as
ordinary functions.

### Properties

A getter is a function, and its effects are inferred like any other. There is no special rule for
`val`: `val isEmpty get() = count == 0` reads a `var` and is not pure. To use a getter in specs,
declare it on the property:

```kotlin
pure val length: Int get() = end - start
```

### Pure function types (proposed)

`pure (T) -> R` is a function type whose values are pure. Function types are otherwise exact
([invariance](design.md#invariance)). The one allowed conversion is `pure (T) -> R` to `(T) -> R`.
Converting an impure function type to a pure one is a type error.

Write it only where the callee **relies** on purity. Inference already sees the lambda after
inlining, so the annotation does not help optimize:

```kotlin
pure fun all(a: ImmutableArray<Int>, p: pure (Int) -> Boolean): Boolean
fun <K, V> memoize(f: pure (K) -> V): (K) -> V                    // caching is only correct if pure
fun <T> parallelMap(xs: List<T>, f: pure (T) -> T): List<T>       // reordering is only safe if pure
```

`map` keeps taking `(T) -> R`, so it still accepts a lambda that prints. A `map` that is pure
exactly when its lambda is would need effect polymorphism. That is deferred until there is a
concrete need.

## 5. The checker (proposed)

### Logic

The core logic is quantifier-free and decidable. Bounded array predicates are a separate extension
(P3d), not an assumption of the core solver.

- **Linear integer arithmetic** over mathematical integers. Each `Int`/`Long`/`UInt`/`ULong` term
  carries its range as an axiom.
- **Equality with uninterpreted functions** for `size`, `val` fields and opaque calls. Congruence
  closure exchanges equalities with arithmetic (Nelson–Oppen).
- **Booleans, nullness and type tests** as propositional atoms.
- **`pure fun` calls** with a known, non-recursive body can be unfolded. Record every unfolded body
  as a proof dependency (§6). Otherwise use an uninterpreted function constrained by the declared
  `ensures`.

**Spec arithmetic is mathematical.** `+`, `-`, `*` and comparisons inside a contract clause are over
unbounded integers. `requires(from + len <= a.size)` means the true sum, so it cannot pass because
of a wrap. The entry checks (§3) evaluate it widened.

**Code arithmetic wraps.** IR `add`/`sub`/`mul` wrap ([ir.md](../internals/ir.md)). When a fact
about code uses `x + y`, the checker emits a *no-wrap obligation*. If it is proven, the term is the
mathematical sum. If not, the result is an unknown value in the type's range. Ordinary code does not
fail to compile because of this. The fact is just unavailable. Facts proven this way are reusable
by the JIT (`nowrap`, §6).

### Where it runs

The checker runs on **lowered IR**, after lowering and before verification, not on the AST. No IR
transformation may run between the proof pass and linking: certificates refer to instruction
indices, and the kernel checks them against the final linked IR. A later compiler-side IR rewrite
must either run before the checker or carry the certificates through.

- Facts describe the instructions the JIT will run. Translating the source contract to IR remains
  lowering's job.
- Facts attach to instruction indices.
- Diagnostics map back through [source positions](../internals/ir.md#source-positions).

Lowering keeps clauses in a side table on functions and loop headers. Only boundary checks and
debug assertions generate instructions. The checker builds SSA in memory (*proposed* location
`compiler/proof/`, modeled on `src/jit/ssa.cpp`), generates verification conditions over the
control-flow graph, merges incoming states at joins (including error and exception paths), and cuts
loops at their headers using invariants.

### Loop invariant inference

A Houdini-style search runs first:

1. Collect candidates: bounds from branch conditions, initial values, monotonic updates
   (`i = i + c`), and `x <= y` / `x < y` relations between loop-carried values and `size`s in scope.
2. Drop each candidate that is not inductive, and repeat until a fixpoint.
3. Add the stated `invariant` clauses. They must be inductive, and are reported if not.

This covers what `elide_checks` recognizes today (`while (i < a.size)`, the front end's counted
loop), plus `i <= len`, negative starts with a guard, reverse loops, steps and two-array loops that
[jit-optimizations.md](../internals/jit-optimizations.md) lists as missing.

### Solver

1. **Difference logic** (`x - y <= c`, solved with Bellman–Ford) is the fast path. Most bounds and
   null obligations stop here.
2. **Simplex** over rationals, plus branch-and-bound for integrality.
3. **Congruence closure** for uninterpreted functions.

Effort is measured in deterministic steps, not wall time, with a per-obligation budget. When the
budget runs out, the error says "too complex: add an intermediate `check` or `invariant`", not
"unproven". The verdict never depends on machine speed, but it can change when the solver changes,
so a corpus of pinned verdicts guards against regressions.

### Certificates and the kernel

A certificate must prove a fact **at a particular instruction**, not just a formula. For example, a
valid proof of `i < a.size` cannot justify a load from `b`, or a load from `a` after `i` has been
reassigned.

The kernel (*proposed* `compiler/verify/VerifyProof.kit`) checks two things without searching:

1. **IR to obligation.** From verified linked IR and contract metadata, derive the required
   conclusion from the instruction and its operands. Check register definitions and SSA versions,
   branch conditions, all incoming edges at joins, and the state visible to error and exception
   handlers. Check loop initiation and preservation on every back edge. A call contributes its
   postcondition only on success, with actual arguments substituted and its precondition
   discharged. Validate any unfolding against the linked body. No hypothesis is valid merely because
   the producer listed it.
2. **Obligation to proof.** Replay the certificate using only those hypotheses. Reject missing
   cases, mismatched conclusions and unsupported steps. Use exact arithmetic, so overflow in the
   verifier cannot validate an invalid certificate.

Certificate forms grow with the solver:

- **Difference logic (P2):** paths of justified inequalities whose weights imply the bound, or a
  negative cycle proving a path unreachable.
- **Branch and null facts (P2):** checked tests and case splits covering every predecessor.
- **Infeasibility over the rationals:** Farkas multipliers. A non-negative combination of
  inequalities yields a contradiction, e.g. `0 <= -1`.
- **Integer splits:** a tree of `x <= k ∨ x >= k+1` cases with a Farkas leaf at each end.
- **Equalities:** chains of congruence steps.

The IR rules and certificate replay are trusted. The producer's SSA builder, invariant inference,
verification-condition generator and solver are not. A rejected certificate never authorizes a JIT
optimization.

## 6. What the compiler and JIT get

### The `facts` side table (proposed)

Each function body gets a verified table of facts, keyed by instruction index:

| Fact | Meaning | Use |
|---|---|---|
| `nonnull r` | register `r` is not null here | no null check (field, call, `opt.unwrap`) |
| `inbounds i` | `array.load/store` at `i` is in range | no bounds check |
| `range r lo hi` | `lo <= r <= hi` | shifts for `/`, `%` by powers of two without the sign fix-up; zero-extension instead of sign-extension; no negative-length check |
| `nonzero r` | divisor is not 0 | no division trap path |
| `nowrap i` | arithmetic does not overflow | reassociation, induction-variable widening |
| `exact r C` | dynamic class of `r` is `C` (producer open, §10) | direct call, no `cast` check |

Beside it, each body has its effect summary ([effects](../internals/effects.md)). The
`kNonNull`/`kInBounds` instruction flags stay out of IR text and images, as today.

The verifier admits a fact to the image table only after the kernel checks it against the final
linked instruction (§5). The loader sets flags on the code it hands the JIT from that verified
table. The table is part of the implementation fingerprint ([design.md](design.md#build-facts-and-stable-identities)).
Contract blocks and `pure` are part of the exported-contract fingerprint, so changing a `requires`
recompiles dependents.

The proof cache key also includes the implementation fingerprints of all bodies unfolded by the
proof, transitively. Changing a helper's body invalidates proofs that unfolded it, even when its
signature and contract are unchanged. Callers using only its declared contract need no new proof.

`.klib` bundles always carry certificates. The linker rechecks them against the linked program,
including proof dependencies, before stripping them from the final image unless a keep flag is set
*(proposed)*. A stripped image relies on the VM's existing
[verified-input assumption](../internals/ir.md#execution). Its table alone is not a proof that
another linker can import.

### Consumers

- **T0 template and precompiled code** read the table directly. The baseline gets check elision
  with no SSA and no profile, which matters for `kit build` startup.
- **`elide_checks`** seeds its dominator walk with the facts, and keeps its own analysis for code
  without contracts.
- **Value numbering, LICM and dead-code removal** treat calls according to their effect summaries.
- **Inlining** maps a callee's facts through `Inlined::where`. Inside an inlined callee its
  `requires` holds, because the caller proved it at that site.
- **Loop versioning and vectorization** ([jit-optimizations.md](../internals/jit-optimizations.md))
  need no slow loop when the bounds are proven.
- **Generic specialization:** a proven `nonnull` contract on a shared body's `T` values is the
  proof that design.md requires before compiling a separate non-null implementation.

## 7. Safety and testing (proposed)

- **Strict mode.** `[proofs] strict = true` in `kit.toml`, or `@Strict` on a declaration, turns
  each *implicit* trap in the checked body into an obligation: array index, negative length, `!!`,
  null dereference, division, cast and unwrap. Prove it safe, or handle it with `check`, `if` or an
  error return. Strictness alone does not guarantee that a non-strict callee cannot throw.
- **`--check-facts`** (debug): every fact becomes a runtime assertion that traps with
  `proof violated: <fact> at <pos>`. Run the suite with it to catch solver, kernel or lowering bugs.
- **`KIT_TRUST_FACTS=0`**: the JIT ignores the fact table and the effect summaries. This is the
  oracle, like `KIT_SSA=0`. VM tests compare outcomes with and without facts over the `jit_tier_up`
  threshold matrix.
- **P1 release gate:** compare return values, output, writes and exception order with each
  transformation enabled and disabled. Include mixed-effect trait targets, unknown closures, I/O,
  and a conditional throwing call in a nonempty loop. Check that a non-recursive infinite loop keeps
  its may-diverge bit and that its call survives dead-code removal, by inspecting the optimized IR
  rather than waiting for a timeout.
- **Kernel rejection tests:** keep a valid arithmetic proof but change its array operand, redefine
  the index, omit a predecessor or `continue` edge, use a success fact in a handler, or change an
  unfolded dependency. Reject each stale or incomplete proof.
- **Not covered:** `@Trusted` externs, `unsafeFreeze`, stack overflow and OOM. Data races on
  mutable state also break facts. P2 relies only on local values, immutable sizes and nullness, not
  on mutable memory remaining unchanged across calls.

## 8. Tooling (proposed unless noted)

- Diagnostics `unproven`, `not-inductive`, `too-complex`, `not-pure` and `trusted-boundary` go
  through `kit query diagnostics` and the LSP. Label a model a **counterexample** only after
  validating that the input violates the obligation under IR semantics. Unknown wrapping results and
  opaque calls can produce spurious models; label those **possible counterexamples**. A budget
  exhaustion is not evidence of a failing input.
- A `redundant-check` warning flags a `check`/`require`/`if` that is already proven. `kit fmt --fix`
  could remove it.
- `kit query facts FILE:LINE:COL` would list the facts at a point. The LSP would show them on hover,
  with elided checks inline.
- `kit query effects SYMBOL` and the `getter-writes` lint are shipped; see
  [effects](../internals/effects.md).
- Code actions: "add `requires`" (lift the obligation to the caller's contract block), "insert
  `check`", "add inferred invariant", and "declare `pure`" when inference says it is.
- `kit fmt` keeps a contract block first in its body, one clause per line.

## 9. Phases

The planned Kit JIT is the first consumer of effect summaries for optimization. Keep inference, image
validation and inspection in Kit. Leave the current C++ JIT unchanged.

- Summaries are indexed by function index in the final linked image and recomputed after linking.
  Missing or unverified data gives the consumer all six effects, like unknown targets.
- Each consumer switch is gated by `KIT_TRUST_FACTS` (§7) and checked by differential tests.

| Phase | Scope | Payoff |
|---|---|---|
| **P1a** | Shipped: [effects](../internals/effects.md) | Inspect effects before changing generated code |
| **P1b** | In the Kit JIT, add `KIT_TRUST_FACTS=0` and differential tests. Enable call CSE, then dead-call removal, then nontrapping LICM (§4); pass the §7 gate for each | Cheaper calls in existing code |
| **P2** | `requires`/`ensures` over integers, immutable sizes and nullness; flow facts, difference logic, IR-checked certificates, `facts` table, `--check-facts` | Elide verified bounds/null checks in T0, precompiled code, T2 and T3 |
| **P3a** | Simplex, integer splits, Farkas certificates, loop invariants and model diagnostics | Prove arithmetic such as `lowerBound` |
| **P3b** | Non-recursive `pure fun` / `pure val`, unfolding dependencies, immutable struct invariants and trait contracts | Reusable specifications and valid-by-construction values |
| **P3c** | Strict mode for implicit traps | Opt-in checks for critical modules |
| **P3d** | Separate solver and certificate rules for bounded predicates over immutable arrays (`sorted(a)`) | Sortedness-dependent algorithms |
| **P4** | `pure (T) -> R`; recursive `pure fun` with `decreases`; `proof fun` lemmas (ghost, erased) | Facts through higher-order code |
| **P5** | Facts over `var` fields and mutable arrays, using the effect summaries; bit-precise reasoning for `xor`/`and`/shifts | Facts survive calls; hashing and bit tricks |

P1 needs no syntax. From P2 on, new syntax used in `compiler/` or `driver/` needs a promoted seed
first ([AGENTS.md](../../AGENTS.md)).

## 10. Open questions

- **Before P1b:** Which intrinsics and runtime calls get audited summaries? Until classified they
  keep all effects. Which loop shapes, if any, merit an early termination proof?
- **After P1b:** Should reuse (CSE) ignore the may-trap and may-diverge bits? If the first call
  dominates and succeeded, a call with no writes, no mutable reads, no identity-visible allocation
  and no external effects succeeds again with the same arguments. Most functions carry may-trap from
  implicit checks, so this decides how much P1b's reuse covers. Decide once the §7 gate has data.
- **Before P3b (pure):** Which built-in types are identity-free (`String`, error values)? If `===`
  can distinguish them, a `pure fun` cannot build a string or allocate an error.
- **Before P3b (invariants):** How does generic code that puts zero values in `T` storage coexist
  with a struct whose invariant fails at zero? One candidate mirrors non-null refs: the zero value
  may sit in storage, and a load from storage that may hold it traps "uninitialized value". Banning
  such invariants would rule out `ArrayList<Range>`.
- **Before `exact` facts:** What produces them: allocation sites, final classes, or both?
- **Before P2:** Should certificates carry checked SSA mappings, or should the verifier reconstruct
  them? How much replay work and certificate space do real `.klib`s need?
- **Before class invariants:** Which construction paths can prove initialization and the invariant
  before `this` escapes? See [construction](construction.md).
- **Before P3d:** Which bounded predicates admit deterministic, checkable proofs without enumerating
  array elements? Keep unsupported predicates outside the spec vocabulary.
