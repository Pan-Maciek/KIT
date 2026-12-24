# References and spans

Status: design draft, not implemented.

The syntax below is **proposed**. The parser accepts only `ref var p = place` for locals
(`compiler/frontend/syntax/ParserStmt.kit`) and rejects `ref val`. The `ref T` type, `ref mut`, and `ref`
at call sites are new syntax, and so are the names `Span<T>` and `MutableSpan<T>`. The remaining
choices are provisional. Revisit them with the language designer before freezing the API or image
format. Lifetime rules are in [lifetimes](lifetimes.md); the phases are in its
[implementation plan](lifetimes.md#implementation-plan).

## Borrowing a location

```kotlin
fun inspect(value: ref Instruction) = value.opcode
fun increment(value: ref mut Int) { value++ }
fun first(data: MutableSpan<Int>): ref mut Int = ref mut data[0]

val counter = ref mut numbers[0]
val snapshot = counter        // Copy the current integer
val observed = ref counter    // Read through the same location
increment(ref mut counter)
counter = 42                  // Writes numbers[0]. observed now reads 42.
```

- Require explicit borrowing for new local references and returned references. Allow an implicit
  read-only borrow of an addressable argument when the parameter is unambiguous. Require `ref mut`
  at mutable call sites. Reject borrowing a computed temporary or a getter that returns a copy.
- A reference binding is fixed. Start with `val` bindings only. Assignment writes through a mutable
  reference. Reject rebinding and nested reference types. Borrowing an existing reference borrows
  its target.
- A mutable borrow may become read-only while keeping its origin. The reverse is rejected.
  Read-only access is shallow: other aliases may still write. A struct method called through a
  read-only borrow needs a verified non-mutating receiver. Unknown receiver effects are rejected
  without a defensive copy.
- `ref mut T` may appear in a generic signature such as `swap<T>`. References are rejected as type
  arguments, in boxes, in escaping captures and in ordinary heap fields. Scoped fields must satisfy
  the destination lifetime and GC rules.

## Contiguous views

Two invariant scoped structs. Copies share storage. Neither view owns or resizes it. Consumers use
the same API for every backing store.

| Operation | `Span<T>` | `MutableSpan<T>` |
|---|---|---|
| `size` | `Int` | `Int` |
| `get(index: Int)` | `ref T` | `ref mut T` |
| `slice(start)`, `slice(start, length)` | Read-only view | Mutable view |
| `copyTo(destination: MutableSpan<T>)` | Yes | Yes |
| `fill(value: T)` | No | Yes |

Allow implicit conversion from mutable to read-only views. Indexing in a value context copies the
element. A mutable element reference supports direct field writes such as
`instructions[i].destination = r`. Check bounds before access. For slicing, check
`0 <= start <= size` before checking `0 <= length <= size - start`. An empty suffix needs no
dereferenceable reference. Validate destination capacity before copying, and support overlap. Start
with named slicing, and defer range operators and open ends.

Arrays expose `asSpan()`, and writable arrays also expose `asMutableSpan()`. Use `MutableSpan<Int>(32)`
for fresh zeroed storage and `Span<Int>(32) { i -> i }` for initialized read-only data. Require an
initializer where no valid default exists. Storage comes from [allocation contexts](context.md):
bounded frames or arena regions. Reject unsupported sizes and missing providers. Never fall back
silently to the managed heap.

## Representation

A view is a scoped struct that holds either a managed owner with a relative offset, or a native
address and length. Relocation and safepoint rules are in
[lifetimes](lifetimes.md#managed-fields-and-moving-gc). Until the verifier can prove a representation
holds no managed references, a view stays in GC-visible frame storage, even when its elements live in
an arena. Native arenas are never scanned, and a view never outlives its backing. No raw
reinterpretation by default.

## Open questions

- **Name clash.** `struct Span` in [SourceText.kit](../../compiler/common/SourceText.kit) is a source
  location (file id, start, length). `ReadOnlySpan<T>` and `asReadOnlySpan()` appear in
  [inline fields](inline-fields.md) and [memory](../internals/memory.md#3-spans). This doc uses
  `Span<T>` and `MutableSpan<T>` for the views. Which names survive is open, and the other docs need
  the same choice.
- Before S2: implicit read-only arguments, fixed bindings, and receiver effect inference.
- Before S3: a shared representation against specialized managed and native views, measured on the
  [encoder workload](self-hosted-jit.md).
- Relocation, empty slices, overlapping copies and generated native indexing must be tested. Capability
  conversion, range indexing and safe binary access are separate decisions.
