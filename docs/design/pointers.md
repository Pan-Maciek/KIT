# Native pointers and managed ownership

Status: design proposal, not implemented. The [implementation plan](#implementation-plan) at the end has no phase started.

These types are proposed for native interfaces, including the
[JIT boundary](self-hosted-jit.md#5-projects-and-runtime-boundary). The shipped opaque
`NativePtr`, `NativeBuffer` and `NativeHandle` keep their current semantics; see
[C interop §6](c-interop.md#6-native-memory-and-ownership-stage-2). A resource tag does not
describe a readable memory layout.

## One object or a sequence

| Native input | Read access | Write access |
|---|---|---|
| One object with a known layout | `Ptr<T>` | `MutablePtr<T>` |
| Contiguous elements with a known count | `Span<T>` | `MutableSpan<T>` |

Use ordinary member access. A field read loads from the pointee. Assignment
requires a mutable pointer and a writable field. Copying a pointer copies
the address. Read-only access is shallow. Other aliases may mutate the object.
Propose an implicit conversion from mutable to read-only with the same T.

For example, the runtime could lend a method description and a separate
instruction sequence for one synchronous compilation.

```kotlin
fun inspect(method: Ptr<MethodInfo>, code: Span<Instruction>) {
    val locals = method.localCount
    if (code.size > 0) {
        val first = code[0].opcode
    }
}

fun finish(result: MutablePtr<CompilationResult>, size: Int) {
    result.codeSize = size
}
```

A pointer grants access to exactly one T. No pointer indexing, including
`p[0]`, arithmetic, byte offsets or pointer subtraction. No public operation
widens a pointer into a span by supplying a length. Use [span indexing and
slicing](spans.md) for sequences. Defer casts and integer conversions.
For scalar pointees, `val n = p.value` reads and `p.value = n` writes through
a mutable pointer. Reserve this synthetic property for scalars. On a struct,
`p.value` accesses the actual field named `value`, if present.

## Where addresses come from

Start with pointers supplied by a native interface. Propose a single untraced
address word, with zero reserved for `Ptr<T>?` or `MutablePtr<T>?`. Require
the usual null check before access. Neither type owns or frees the target.

Kit cannot take the address of a local, field, class instance, reference or
span element. This includes stack and arena storage. A stable address inside
the implementation does not give user code an address-taking operation.
Prohibit raw pointers into the managed heap even in unsafe code. Retain
owner-relative access for managed views. Require a known native layout with
no managed references for direct field access.

For a native array, the trusted binding receives the base and count together.
It must establish the allocation extent, alignment, initialized elements,
access rights and lifetime. Check count and byte-size overflow. A zero count
may yield an empty span without dereferencing a null base. No arithmetic
check proves that a foreign allocation actually exists. Limit the view to the
borrow agreed with the owner and reject escapes under the scoped rules.

## Native trust boundary

Start without `unsafe` blocks. Keep nullability, mutability and managed storage
restrictions in force. A copied address does not extend an allocation's life.
The binding must guarantee validity through the last access. For temporary
loans, require a compiler-enforced non-escape rule or expose a scoped view
instead. Reject unproven loans from safe interfaces. A declaration alone
cannot prevent C from freeing the target early.

Defer a lifetime-checked scoped pointer type. Revisit it if a concrete use
case cannot be expressed with a borrowed `ref T`, `ref mut T` or span.
Design function pointers and calling conventions separately after v1.

## Managed ownership of C allocations

**When `free()` returns normally, native destruction has finished.** Only
automatic reclamation may defer destruction. The guarantee covers the
resource owned by Kit. A native allocator may retain released pages for reuse.

A trusted binding declares an owned result and its matching native destructor.
C transfers one cleanup obligation on success. The payload stays at its native
address. Kit creates one GC-traced owner shared by all aliases. Map NULL to
null without registering cleanup. If wrapping fails after transfer, release
the resource exactly once. The binding syntax and destructor metadata encoding
are implementation choices.

```kotlin
val image = loadImage(path) ?: return
val alias = image
val width = image.width
image.free()             // Native destructor has returned
alias.isFreed            // true
alias.free()             // Already complete
alias.width              // IllegalStateException
```

Use `ManagedPtr<T>` for read access and provisionally `MutableManagedPtr<T>`
for writes. Both permit destruction. Read-only access limits payload mutation.
Converting to a read-only view preserves the same owner. Reserve owner members
such as `free` and `isFreed` for lifecycle operations. Diagnose collisions with
native fields until an explicit field access spelling is chosen.

Opaque resources without typed access stay with [NativeHandle](c-interop.md#owning-opaque-resources),
which covers Kit cleanup callbacks and explicit ownership transfer. The freestanding JIT
can use borrowed inputs without depending on managed owners.

## Synchronous destruction

All aliases observe one state. Expose `isFreeing` and `isFreed` as snapshots.
Checking a snapshot grants no protection against a subsequent free.

| State | New access or borrow | Explicit `free()` |
|---|---|---|
| Alive | Acquire protection for the operation | Reject active borrows, otherwise claim destruction |
| Freeing | Reject | Concurrent callers wait for completion |
| Freed | Reject | Return immediately |

1. Coordinate acquiring access and claiming destruction in one synchronization
   protocol. If a borrow is active, throw `IllegalStateException` and leave
   the owner alive. Waiting for one's own borrow could deadlock.
2. Exactly one caller transitions from Alive to Freeing. Disarm GC cleanup
   as part of the claim. Keep the owner rooted and run the native destructor
   synchronously on the caller outside runtime locks. Reject recursive free
   by the destroying caller. A concurrent waiter must allow GC progress.
3. After the destructor returns, finish accounting, publish Freed and wake
   waiters. No competing call may report success while destruction is pending.

Require a synchronous, nonthrowing native destructor that can run on either
the releasing thread or a cleanup worker. Exclude Kit callbacks, thread-affine
cleanup and destructors that only schedule release from this first API.

## Access and scoped borrows

A null check or an Alive test followed by an unprotected load races with
destruction. Protect each direct access through its last native load or store.
For a synchronous C loan, protect the entire call. Keep the owner rooted across
safepoints. Release protection on every exit. C may neither free nor retain a
loan. Prevent derived addresses from escaping, including through nested pointer
fields. Require separate synchronization for conflicting payload mutations.

For a proposed typed `NativeArray<T>`, acquire protection once around a
[scoped](lifetimes.md) span. This amortizes the check across a loop.

```kotlin
val alias = vertices
vertices.borrow { span ->
    process(span)
    alias.free()         // Throws and leaves the allocation alive
}
```

On exceptional exit the borrow ends. A later `free()` can succeed. Reject
escaping spans, slices and element references. Only the enclosing borrow
needs to root the owner. Native payloads cannot contain managed references,
and managed owners cannot be stored in unscanned arenas.

## Automatic cleanup outside the GC pause

The weak-owner discovery used by `NativeBuffer` is described in
[C interop §6](c-interop.md#wrapper-representation-and-reclamation). Arbitrary
native destructors cannot run inside the collector the same way: the current
[Heap::after_gc](../../src/runtime/heap.cpp) releases buffers inline.

- Identify unreachable live owners without keeping them alive. Before reclaiming
  their storage, transfer each outstanding obligation exactly once into pending
  native work. Skip owners already claimed or freed. Reserve queue capacity
  before collection. No allocation, destructor calls or waits for cleanup
  workers during the pause.
- Queue the native address and a stable destructor identifier, plus accounting
  information if known. The record must survive recycling of the wrapper.
  Leave the choice of weak tracking and metadata placement open.
- Hand work to a cleanup worker after the pause. Keep native code loaded and
  charge known native bytes until destruction finishes. At VM shutdown, stop
  new transfers, finish active uses, claim remaining owners and drain pending
  work before unloading libraries. No deadline is promised for GC cleanup.

## Open questions

- **Adoption of copyable pointers.** This design disallows adopting arbitrary copyable
  pointers. `NativeHandle.adopt` ([NativeHandle.kit](../../std/kit/native/NativeHandle.kit))
  accepts any `NativePtr<T>`, and other copies of a pointer cannot be revoked. Decide whether
  managed owners may come only from a binding-declared owned result, and whether `NativeHandle`
  keeps its caller-contract model beside them.

## Implementation plan

Status: not started. Each phase has an acceptance check. Scope and order are tracked in the
[roadmap](../roadmap.md) under C interop.

### P1. Establish typed borrowing

Add single-object pointer types to semantic checking, IR, verification and
host lowering. Check native layout, nullability and write permission. Lower
scalar `.value` and struct fields. Keep opaque `NativePtr` bindings compatible.
Start with stable native fixtures. Gate temporary loans on the non-escape
checks in the [scoped design](lifetimes.md).

**Acceptance.** Compare reads and writes with a C fixture, including a struct
field named `value`. Reject arithmetic, indexing, address-taking, managed
payloads, unproven escapes, writes through read-only pointers and forged IR.

### P2. Register owned results

Choose binding syntax and encode the destructor symbol and ABI in image
metadata. Resolve and validate it before calling the factory. Extend the
[native binding pipeline](../changes.md#project-builds-and-linking) and exercise the linked executable
in [native_project.sh](../../tests/native_project.sh). Define the owner layout,
weak discovery and queue reservation together. Ensure rollback even if
wrapper allocation fails after C has returned an owned result.

**Acceptance.** Use a native fixture with a destruction counter per allocation.
Check null results, missing or mismatched symbols, registration failure,
alias copies and mutable-to-read-only conversion. Verify image reload resolves
symbols afresh. No transfer may create two cleanup obligations.

### P3. Implement synchronous free and protected access

Implement the [state transitions](#synchronous-destruction) and
coordinate them with access acquisition. Root owners through protected loads,
stores, native calls and destruction. Release loans on error and exceptional
exits. Keep destruction outside collector and owner locks.

**Acceptance.** Block a test destructor on a latch. Check that the owner is
Freeing, new accesses fail and neither the initiating call nor a competing
free returns successfully until the latch opens. Verify Freed, one destructor
call and idempotent subsequent frees. Race a borrow against free in both
orders. A rejected free leaves the owner usable. Test recursive rejection and
GC progress while waiting. Use native test threads before Kit tasks exist.

### P4. Reclaim unreachable owners

Integrate weak discovery with both collectors. Transfer obligations to
pre-reserved native storage before dead wrappers disappear. Dispatch after
the pause, drain on shutdown and retain destructor code until completion.
Extend heap verification and byte accounting for pending work.

**Acceptance.** Force evacuation and compaction with live aliases and with
a last-use loan. Drop all aliases, then block the worker inside the destructor.
Verify the mutator resumes and another collection completes before unblocking
cleanup. Check repeated collections, explicit free followed by GC, a backlog
of dead owners and VM shutdown with queued and live resources. Count exactly
one completed destruction per transfer. Run full GC stress for collector and
root changes.

### P5. Expose bounded native sequences

Build typed `NativeArray<T>` and scoped span borrowing on the same access
protocol once [spans](spans.md) and scoped callbacks are available. Validate
element layout, initialization, alignment and allocation size. Keep the
existing `NativeBuffer` API compatible.

**Acceptance.** Reject escaping slices and element borrows. Test empty arrays,
overflow, alias free during iteration and successful free after exceptional
exit. Inspect generated loops for one lifetime acquisition per borrow, and
measure direct access against bulk access before tuning.
