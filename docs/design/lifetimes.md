# Scoped types and lexical lifetimes

Status: design, not implemented. Examples sketch future syntax. An implementation-oriented
research plan for S1/S2 is in [scoped-types-s1-s2-plan.md](scoped-types-s1-s2-plan.md). The next
step is [scoped types in stack frames](scoped-class-frame-plan.md).

This doc uses **scoped** for types whose values cannot outlive a lexical region. C# calls them
`ref struct`, and the [struct](structs.md) and [memory](../internals/memory.md#ref-structs)
notes use that name. Read with [references and spans](spans.md), [allocators](allocators.md) and
[context inference](context.md). The phases are in the [implementation plan](#implementation-plan).

## What assignment means

| Declaration | What gets copied | Where the result can live |
|---|---|---|
| `ref` local or parameter | A borrow of a storage location | Within the borrow |
| `scoped struct` | A value, including any borrowed views | Within every contained borrow |
| `scoped class` | A reference to one mutable object | Within the object's storage lifetime |

Declare `scoped` on the type. Ordinary classes keep their heap semantics. A scoped class never
lives on the managed heap. Its constructor may still call code that allocates managed objects.
Shared mutation and cycles within one region are legal. Lifetime checking does not imply thread
safety or uniqueness.

## Scoped class representation

Start with concrete, headerless scoped classes and static dispatch. Use a native pointer to stable
storage in a frame or arena. No object header, method table, boxing, inheritance or runtime type
tests are required. Reject uses that need dynamic dispatch in the first version. Preserve distinct
identity even for two live empty instances, reserving a byte if necessary. Scalar replacement must
preserve observable aliasing. Frame root maps still describe managed fields independently of the
object layout.

## Which values may escape?

Use lexical regions, with a fresh lifetime on each invocation of a scope. An outer region outlives
its children. Treat unrelated caller borrows as independent unless a signature establishes a
relationship. A result may depend on caller storage. Reject a result that depends on a local frame
or a region closed by the callee. Returning a newly constructed object can instead request caller
storage through [region inference](context.md).

```kotlin
fun tail(data: Span<Int>): Span<Int> = data.slice(1)

fun search(source: Span<Char>, pattern: Span<Char>): Span<Char> {
    contract { ensures(borrows(result, source)) }
    // Return a slice of source. A temporary pattern may die after the call.
}
```

Infer simple origins, including slices and copies. At control-flow joins keep all possible origins.
A selection of two inputs can be used only while both remain valid. For complex APIs, allow verified
relationships in [contracts](proofs.md). The example promises that the result needs no borrow from
`pattern`. Reject an implementation that returns a slice of it. No explicit lifetime parameters are
planned initially.

Reject escapes through globals, ordinary heap fields, boxes, unrestricted generic containers,
retained callbacks and detached tasks. Check hidden captures and implicit conversions too. Start
with inline callbacks whose bodies cannot escape. Machine-code inlining is never a safety
requirement.

## Mutating through aliases

```kotlin
scoped class Node(var next: Node? = null)

fun link(owner: Node, target: Node) {
    contract { requires(outlives(target, owner)) }
    owner.next = target
}
```

A stored borrow must outlive the **destination storage**. Borrowing an outer node for a short call
cannot shorten that storage lifetime. Otherwise a helper could install a temporary child through one
alias and leave a dangling link visible through another. Check this rule for constructors, setters,
indirect writes and byref parameters. Preserve destination identity across calls. Initially require
explicit contracts for ambiguous writes, or reject them.

| Store | Verdict |
|---|---|
| Two nodes in the same region link to each other | Accept |
| Inner temporary points to outer node | Accept |
| Outer node points to inner temporary, even through a helper | Reject |
| Managed object keeps a scoped node | Reject |

## Managed fields and moving GC

Both scoped forms can contain managed references. Such values require **GC-visible frame
storage**. An arena never holds managed references. Compute this property through nested fields
and closed generic substitutions. A type with a potentially managed base stays ineligible even when
a particular base is null. Separately check the lifetime of every scoped link.

```kotlin
scoped struct StringView(val source: String, val start: Int, val length: Int)
scoped class Parser(val source: String, var position: Int)
```

A local view retains the string and relative offsets. At a safepoint the frame reference map
identifies the string slot. If the collector moves the string, it updates that slot. Recompute the
byte address from the updated base. Never carry a raw interior pointer across a safepoint. Scalar
replacement must preserve the same roots. For a parser, all aliases still observe the same updated
field.

Constructing a scoped class with managed fields into an arena region is a compile error. It is never
silently moved to the frame. A parser that needs its source string is built outside the scope, or
is a scoped struct. Arena tokens can store byte ranges. For native calls, lifetime alone
cannot guarantee address stability or prevent C from retaining a pointer. Require stable backing and
a trusted non-retention contract at the [FFI boundary](c-interop.md).

## Enforcement

Use a dedicated region analysis over typed control flow. Share contract parsing, symbol resolution,
call graph traversal, summary storage and diagnostic witnesses with [proofs](proofs.md). Solve
outlives relationships by reachability and lexical containment. Lifetime checks apply even with
optional proofs disabled. An unproved lifetime contract is an error.

Export result dependencies, write constraints and required contexts in module interfaces. Check
implementations against declarations. Recheck safety at the IR verification boundary before erasing
region information (see [verification boundary](#verification-boundary)).

## Verification boundary

Today:

- The verifier checks memory safety, operand and pointee types, and byref definite assignment
  ([VerifyFunction](../../compiler/image/verify/VerifyFunction.kit)). It rejects every byref return.
  Readonly construction is enforced by sema, not the verifier. Nothing in the verifier reasons about
  regions.
- A byref in an image records only its element type, with no origin
  ([Tables](../../compiler/image/Tables.kit), [ImageReader](../../compiler/image/ImageReader.kit)).
  The [IR storage rules](../internals/ir.md#structs-and-byrefs) keep a callee from saving a byref in
  an ordinary object, but a helper can still write a caller's struct through a byref parameter.
- Fixtures in [tests/verify/Closures.kit](../../tests/verify/Closures.kit): `closures.aliasStore`
  (a scalar write through a copied address passed to a helper) is accepted. `closures.localEscape`
  and `closures.structByrefReturn` are rejected. Only the second can become legal, with a verified
  summary.

Proposed:

- A new image version adds a Regions section for scoped code, indexed by linked function ID. It
  holds the lexical scope tree, the active scope at each block entry (blocks split at scope changes),
  explicit enter and exit operations (including arena checkpoint and rewind), and a function summary.
  The summary lists borrowed result components, input origins, required outlives pairs, writes
  through parameter paths, and required region arguments. Inputs are identified by parameter number
  and fields by declared index. The existing byref encoding stays.
- The verifier re-derives origins from typed IR rather than trusting per-register proofs in the
  image. It checks each body against its declared summary, so a forged narrower result set fails
  the body check. Recursive components need explicit summaries at first.
- Scope entry and exit must match on every normal and exceptional edge. A jump into a scope, an
  unmatched exit, or a return with pending cleanup is rejected. Each iteration that reenters a scope
  starts a fresh lifetime, and values from earlier iterations are invalid on the backedge.
- Scoped code without this metadata is rejected. Embedded, already verified images keep their
  current trust boundary.

### Verifier fixtures (S2-S4)

These need future IR forms. Run each through the image round trip, and repeat the negative cases
after mutating a valid linked image.

| Fixture | Expected verification |
|---|---|
| `tail(data)` returns `data.slice(1)` with result origins {data} | Accept. The caller may use the slice while data lives. |
| `search(data, pattern)` returns either slice with only {data} declared | Reject the omitted origin. With both declared, reject use after pattern expires. |
| Return a field address derived from `ref.local` via a copy | Reject even if the summary claims an input origin. |
| Copy an outer node alias and call `link(alias, child)` inside a child scope | Reject the failed outlives pair. Accept the reverse link and same-region cycles. |
| Remove the child exit on a backedge or exceptional edge | Reject the inconsistent stack. With the exit restored, reject a stale borrow read on reentry. |

## Implementation plan

Sequencing only. Rules live in the design docs above, and priority lives in [roadmap](../roadmap.md).

| Phase | Exit criteria |
|---|---|
| S1 Verification boundary | Fixtures cover a legal returned slice, a local escape and a store through an alias. The verifier design says how a forged summary or dropped region boundary is caught before code generation. |
| S2 Scoped values and contracts | Positive cases in `tests/language/`, negatives in `tests/diagnostics/`, malformed IR in `tests/verify/`. Covers multiple origins, an unused short-lived pattern, hidden captures, boxing, separate compilation and a lying contract. |
| S3 Scoped identity and GC-visible frames | Shared mutation and cycles tested. A short-lived link through an alias is rejected. Relocation forced while a parser and a string view are live, and both see updated references across calls and tier changes. Frame cost measured before settling large-object policy. Full GC stress run for root or barrier changes. |
| S4 Reusable regions | Exact capacity, overflow, alignment, allocation-free exhaustion, repeated reuse, aliased close, nested rewind, early return and faults tested. Retained capacity and surviving outer data checked. Managed fields, escaping results and child-to-parent writes rejected. Cancellation tested once tasks exist. |
| S5 Inferred region arguments | Fresh factory, borrow and forwarding call compared across module boundaries. Missing providers, recursive diagnostics, field shadowing, reassignment, duplicate providers, context-free fallback, overload ranking and ties tested. No hidden task lookup or managed closure allocation on the encoder path. |
| S6 JIT workload | The [encoder workload](self-hosted-jit.md#1-design-the-language-against-a-small-workload) with output and scratch lifetimes matches the existing backend in bytes, relocations and execution. Throughput, peak frame and arena use, managed allocations and reuse measured over many methods, including a large graph and deep calls. Results set frame limits, scratch budgets and generic priorities. |

Keep unfinished features out of compiler sources until the bootstrap seed supports them
([AGENTS.md](../../AGENTS.md)).

## Open questions

- Predicate names (`borrows`, `outlives`) are provisional.
- Which trusted contract proves non-retention at a native boundary? See
  [C interop](c-interop.md).
- General scoped closures, scoped generic bounds and interface conversions are deferred until
  their escape guarantees can be stated.
- Large-object policy for frame and arena storage: see [allocators](allocators.md).
