# Scoped types and lexical lifetimes

**Design, not implemented.** See [references and spans](spans.md). Examples sketch future syntax. See the
[implementation plan](scoped-plan.md), [allocators](allocators.md) and
[context inference](context.md). Earlier [struct](../language/structs.md) and
[memory](../internals/memory.md#ref-structs) plans call scoped structs `ref struct`.

## What assignment means

| Declaration | What gets copied | Where the result can live |
|---|---|---|
| `ref` local or parameter | A borrow of a storage location | Within the borrow |
| `scoped struct` | A value, including any borrowed views | Within every contained borrow |
| `scoped class` | A reference to one mutable object | Within the object's storage lifetime |

Declare `scoped` on the type. Ordinary classes keep their heap semantics. A
scoped class never lives on the managed heap. Its constructor may still call
code that allocates managed objects. Shared mutation and cycles within one
region are legal. Lifetime checking does not imply thread safety or uniqueness.

## Scoped class representation

Start with concrete, headerless scoped classes and static dispatch. Use a
native pointer to stable storage in a frame or arena. No object header,
method table, boxing, inheritance or runtime type tests are required. Reject
uses requiring dynamic dispatch in the first version. Preserve distinct
identity even for two live empty instances, reserving a byte if necessary.
Scalar replacement must preserve observable aliasing. Frame root maps still
describe managed fields independently of the object layout.

## Which values may escape?

Use lexical regions, with a fresh lifetime on each invocation of a scope.
An outer region outlives its children. Treat unrelated caller borrows as
independent unless a signature establishes a relationship. A result may
depend on caller storage. Reject a result that depends on a local frame or
a region closed by the callee. Returning a newly constructed object can instead
request caller storage through [region inference](context.md).

```kotlin
fun tail(data: Span<Int>): Span<Int> = data.slice(1)

fun search(source: Span<Char>, pattern: Span<Char>): Span<Char> {
    contract { ensures(borrows(result, source)) }
    // Return a slice of source. A temporary pattern may die after the call.
}
```

Infer simple origins, including slices and copies. At control-flow joins keep
all possible origins. A selection of two inputs can be used only while both
remain valid. For complex APIs allow verified relationships in
[contracts](proofs.md). The example promises that the result needs no borrow
from `pattern`. Reject an implementation that returns a slice of it. Predicate
names are provisional. No explicit lifetime parameters are planned initially.

Reject escapes through globals, ordinary heap fields, boxes, unrestricted
generic containers, retained callbacks and detached tasks. Check hidden captures
and implicit conversions too. Start with inline callbacks whose bodies cannot
escape. Machine-code inlining is never a safety requirement. Defer general
scoped closures, scoped generic bounds and interface conversions until their
escape guarantees can be expressed.

## Mutating through aliases

```kotlin
scoped class Node(var next: Node? = null)

fun link(owner: Node, target: Node) {
    contract { requires(outlives(target, owner)) }
    owner.next = target
}
```

A stored borrow must outlive the **destination storage**. Borrowing an outer
node for a short call cannot shorten that storage lifetime. Otherwise a helper
could install a temporary child through one alias and leave a dangling link
visible through another. Check this rule for constructors, setters, indirect
writes and byref parameters. Preserve destination identity across calls.
Initially require explicit contracts for ambiguous writes or reject them.

| Store | Verdict |
|---|---|
| Two nodes in the same region link to each other | Accept |
| Inner temporary points to outer node | Accept |
| Outer node points to inner temporary, even through a helper | Reject |
| Managed object keeps a scoped node | Reject |

## Managed fields and moving GC

Both scoped forms can contain managed references. Such values require
**GC-visible frame storage**. An arena never holds managed references. Compute
this property through nested fields and closed generic substitutions. A type
with a potentially managed base stays ineligible even when a particular base
is null. Separately check the lifetime of every scoped link.

```kotlin
scoped struct StringView(val source: String, val start: Int, val length: Int)
scoped class Parser(val source: String, var position: Int)
```

A local view retains the string and relative offsets. At a safepoint the frame
reference map identifies the string slot. If the collector moves the string,
it updates that slot. Recompute the byte address from the updated base. Never
carry a raw interior pointer across a safepoint. Scalar replacement must preserve
the same roots. For a parser, all aliases still observe the same updated field.

A local parser inside an arena scope still lives in a frame. Reject a request
to return that local parser in caller arena storage or embed the view in an
arena node. A parser can instead store byte ranges in arena tokens and keep
the source in its own frame. For native calls, lifetime alone cannot guarantee
address stability or prevent C from retaining a pointer. Require stable backing
and a trusted non-retention contract at the [FFI boundary](c-interop.md).

## Enforcement

Use a dedicated region analysis over typed control flow. Share contract parsing,
symbol resolution, call graph traversal, summary storage and diagnostic witnesses
with [proofs](proofs.md). Solve outlives relationships by reachability and
lexical containment. Lifetime checks apply even with optional proofs disabled.
An unproved lifetime contract is an error.

Export result dependencies, write constraints and required contexts in module
interfaces. Check implementations against declarations. Recheck safety at the
IR verification boundary before erasing region information. See the [verification boundary](#verification-boundary) for the S1 design.

## Verification boundary

### Today

For `var p = P(...)` followed by `ref var r = p`, the checker in
[SemaStmt](../../compiler/sema/SemaStmt.kit) requires a struct in a mutable
place and excludes an optional payload. [Lower](../../compiler/lowering/Lower.kit)
asks [LowerPlaces](../../compiler/lowering/LowerPlaces.kit) for the address.
For an unboxed local this gives `ref.local`, followed by a `mov` into the
byref register for `r`. Reading the value uses `ref.load.t`. Taking the
address of a field preserves the containing storage via `ref.field`.

[Tables](../../compiler/image/Tables.kit) writes type tag 24 and the element
type index. [ImageReader](../../compiler/image/ImageReader.kit) reconstructs
`IrByrefType`. There is no origin in this encoding.
[VerifyInstr](../../compiler/verify/VerifyInstr.kit) checks operand and
pointee types. [VerifyFunction](../../compiler/verify/VerifyFunction.kit)
checks initialization and rejects **all** byref returns. The
[IR storage rules](../internals/ir.md#structs-and-byrefs) prevent a callee
from saving a byref in an ordinary object. A direct helper can still mutate
a caller's struct through a byref parameter.

The [verifier fixtures](../../tests/verify/Closures.kit) round-trip images.
`closures.aliasStore` permits a scalar write through a copied address passed to
a helper. `closures.localEscape` rejects returning the address of a field
of a by-value parameter. `closures.structByrefReturn` also rejects forwarding
a caller borrow. Only the last case may become legal with a verified summary.

### Proposed image and control flow

Use a new [image version](../internals/image.md) when scoped instructions
land. Keep the existing byref element encoding. Require a Regions section
for scoped code, with these records indexed by the linked function ID.

- A parent-indexed tree of lexical scopes rooted at the invocation, with
  the declaring scope of each addressable local and each storage capability.
- The active scope at each block entry. Split blocks at scope changes.
  Explicit enter and exit instructions identify the scope and the storage
  operation, including checkpoint and rewind for an arena. Represent
  exceptional cleanup edges too.
- A function summary listing borrowed result components and their possible
  input origins, required outlives pairs, writes through parameter paths and
  required region arguments. Identify inputs by parameter number, including
  receivers and implicit arguments. Identify field paths by declared field
  indices. Whole-value summaries conservatively cover every borrowed field.

Validate indices, types, acyclic parents and paths before analysis. Require
each scoped allocation to name an active owner. A frame local cannot acquire
an input origin by changing a record. Only a parameter or an operation on
caller-provided storage can supply one. Tie storage reuse and release to the
scope operations themselves. Forbid independent raw reset or free of scoped
storage. The source checker enforces lexical boundaries even if a longer
physical storage lifetime would be safe.

Start entry at the root. Derive the active stack along each normal and
exceptional edge and compare it with the target. Reject jumps into a scope,
unmatched exits, returns with outstanding cleanup and a rewind without its
matching exit. Every iteration reentering a scope starts a fresh lifetime.
On exit invalidate all values depending on that activation, including copies
on loop backedges. A use requires validity on every incoming path. Dropping
an exit therefore fails at the next edge, cleanup or return. Deleting the
scope records as well cannot make an unowned allocation or independent
rewind legal.

### Proposed verifier analysis

Reconstruct facts from typed IR before code generation. Do not serialize
per-register proofs. Track a set of possible origins for each borrowed value
and a separate set of possible destination owners for each writable alias.

- Give incoming borrows independent symbolic origins. `ref.local` creates
  a local origin even for a by-value parameter. Managed interiors retain
  their tracked base. Neither managed storage nor a raw address grants a
  caller region capability.
- Copy facts on `mov`, preserve owners on field projections and slices, and
  propagate embedded borrows on aggregate copies. Union alternatives at joins
  and iterate loops to a fixed point. An uninitialized path remains invalid.
- For each store require **every** source origin to outlive **every** possible
  destination owner. A shorter borrow of the destination changes no owner.
  For aliased loads conservatively bound the stored borrow by the destination
  lifetime unless a stronger invariant is verified. Reject unsupported
  aliasing, opaque calls and any scoped escape into unrestricted storage.
- Substitute actual origins and owners at calls. Prove the required pairs
  by lexical containment and the caller's declared constraints. Check writes
  as stores and propagate the union of possible result origins. At return
  reject local origins and any dependency absent from the declared result.

Infer simple summaries bottom-up. For recursive call graph components require
explicit summaries for scoped signatures initially. Assume those contracts
at internal calls, check every body against them and accept the component
only as a unit. A concrete return or store must still satisfy the contract.
Reject a missing implementation unless it is a trusted primitive with a
verifier-defined transfer rule. Include normalized summaries in library
interface hashes and recheck all bodies and call sites after linking, as for
[effects](proofs.md). A forged narrower result set fails its body check.
A weakened caller obligation fails at the write or nested call that needs it.

Keep version 32 under its existing restrictions. Rebuild libraries and the
bootstrap seed for the new version following the [image change recipe](../changes.md#change-the-ir-or-image-layout).
Reject missing metadata on scoped code. Preserve the existing trust boundary
for embedded, already verified images.

### S2–S4 acceptance fixtures

These require future IR forms. Run each through the image round trip and
repeat negative cases after mutating a valid linked image.

| Fixture | Expected verification |
|---|---|
| `tail(data)` returns `data.slice(1)` with result origins {data} | Accept. The caller may use the slice while data lives. |
| `search(data, pattern)` returns either slice with only {data} declared | Reject the omitted origin. With both declared, reject use after pattern expires. |
| Return a field address derived from `ref.local` via a copy | Reject even if the summary claims an input origin. |
| Copy an outer node alias and call `link(alias, child)` inside a child scope | Reject the failed outlives pair. Accept the reverse link and same-region cycles. |
| Remove the child exit on a backedge or exceptional edge | Reject the inconsistent stack. With the exit restored, reject a stale borrow read on reentry. |
