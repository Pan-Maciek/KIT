# Single-object native pointers

**Design draft.** These types are proposed for native interfaces, including
the [JIT boundary](self-hosted-jit.md#5-projects-and-runtime-boundary).
Today's [opaque handles](c-interop.md#opaque-pointers) keep their existing
semantics. A resource tag does not describe a readable memory layout.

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

## Proposed GC ownership of C allocations

Let a trusted binding declare an owned result and its matching native
destructor. C transfers one cleanup obligation on success. The payload stays
at its native address. Kit creates one GC-traced `ManagedPtr<T>` owner shared
by all aliases. Map NULL to null without registering cleanup. If wrapping
fails after transfer, release the allocation exactly once. Do not expose
adoption of arbitrary copyable pointers, which would permit double ownership.

Start with read-only access. Keep the owner rooted through the last load and
the entire synchronous C call, including safepoints. Do not expose a detachable
raw pointer. A borrowed view must keep the owner alive until the borrow ends.
C must neither free nor retain a synchronous loan. Native references are
invisible to Kit's collector. Forbid managed references in the native payload
and keep the owner out of unscanned arenas.

Reuse the [NativeBuffer reclamation model](c-interop.md#wrapper-representation-and-reclamation)
with a registered destructor per allocation. Track the weak owner across GC
moves and drain unreachable entries after collection or at heap teardown.
Require a nonthrowing native cleanup routine valid on the draining thread,
without Kit callbacks or dependence on unloaded code. Account for native
memory pressure where sizes are known. Reclamation can be delayed until GC.
Keep deterministic cleanup and ownership transfer on `NativeHandle` initially.

Test multiple aliases, the last use during a collecting C call, failed owner
registration, null results, repeated collections and teardown. Verify exactly
one destructor call per successful transfer, including failure paths.
