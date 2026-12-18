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
instruction sequence for one synchronous compilation. This sketch omits
any required unsafe marker pending the safety decision.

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
Whole-value reads and writes for scalar pointees still need a spelling.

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

## Safety decision still open

A native owner can free an object while Kit retains a copy of its pointer.
Non-nullability and the single-object rule cannot prevent that. The proposed
default is to require unsafe authorization for raw dereferences, including
implicit field loads and stores through dot syntax. Keep checks for nullability,
mutability and managed storage in force. Decide how to mark trusted code and
verify the boundary before enabling dereference in ordinary programs.

Defer a lifetime-checked scoped pointer type. Revisit it if a concrete use
case cannot be expressed with a borrowed `ref T`, `ref mut T` or span.
Design function pointers and calling conventions separately after v1.
