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
IR verification boundary before erasing region information. The exact encoding
and treatment of recursive summaries belong to the [first implementation phase](scoped-plan.md).
