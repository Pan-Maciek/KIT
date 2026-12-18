# References and spans

**Design draft.** Use `ref T` and `ref mut T` as type modifiers. The remaining
choices below are provisional. Revisit them with the language designer before
freezing the API or image format. See [lexical lifetimes](lifetimes.md) and
the [implementation plan](scoped-plan.md).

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

- Require explicit borrowing for new local references and returned references.
  Allow an implicit read-only borrow of an addressable argument when the
  parameter is unambiguous. Require `ref mut` at mutable call sites. Reject
  borrowing a computed temporary or a getter that returns a copy.
- A reference binding is fixed. Start with `val` bindings only. Assignment
  writes through a mutable reference. Reject rebinding and nested reference
  types. Borrowing an existing reference borrows its target.
- Allow a mutable borrow to become read-only while preserving its origin.
  Reject the reverse. Read-only access is shallow. Other aliases may write.
  Require a verified non-mutating receiver for struct methods called through
  a read-only borrow. Reject unknown receiver effects without a defensive copy.
- Allow `ref mut T` in a generic signature such as `swap<T>`. Reject references
  as type arguments, boxing, escaping captures and ordinary heap fields.
  Scoped fields must satisfy the destination lifetime and GC rules.

## Contiguous views

Propose two invariant scoped structs. Copies share storage. Neither view
owns or resizes it. Consumers use the same API for all backing stores.

| Operation | `Span<T>` | `MutableSpan<T>` |
|---|---|---|
| `size` | `Int` | `Int` |
| `get(index: Int)` | `ref T` | `ref mut T` |
| `slice(start)`, `slice(start, length)` | Read-only view | Mutable view |
| `copyTo(destination: MutableSpan<T>)` | Yes | Yes |
| `fill(value: T)` | No | Yes |

Allow implicit conversion from mutable to read-only views. Keep the mechanism
open. Indexing in a value context copies the element. A mutable element
reference supports direct field writes such as `instructions[i].destination = r`.
Check bounds before access. For slicing, check `0 <= start <= size` before
checking `0 <= length <= size - start`. Permit an empty suffix without forming
a dereferenceable reference. Validate destination capacity before copying and
support overlap. Start with named slicing. Defer range operators and open ends.

Arrays expose `asSpan()`. Writable arrays also expose `asMutableSpan()`.
Use `MutableSpan<Int>(32)` for fresh zeroed storage and `Span<Int>(32) { i -> i }`
for initialized read-only data. Require an initializer where no valid default
exists. Follow [allocation contexts](context.md) for bounded frames and arena
storage. Reject unsupported sizes or missing providers. Never silently fall
back to the managed heap.

## Representation and decisions to revisit

Keep a managed owner rooted with a relative offset across safepoints. Recompute
addresses after relocation. For stable native storage, aim for an address and
length. Until the verifier can prove a representation contains no managed
references, keep the view in GC-visible frame storage, even if its elements
are in an arena. Never scan native arenas or let a view outlive its backing.

Before S2, revisit implicit read-only arguments, fixed bindings and receiver
effect inference. Before S3, compare a shared representation with specialized
managed and native views using the [encoder workload](self-hosted-jit.md).
Check relocation, empty slices, overlapping copies and generated code for
native indexing. Decide how to express capability conversion, range indexing
and safe binary access separately. No raw reinterpretation by default.
