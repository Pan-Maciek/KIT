# Reusable arenas and allocation regions

Status: design, not implemented. Read with [lifetimes](lifetimes.md), [context inference](context.md)
and the [implementation plan](lifetimes.md#implementation-plan).

## One owner, many lifetimes

An arena owns reusable backing memory. Each call to its library method `scope` lends a fresh region
and automatically supplies the allocation context. There is no `in arena` syntax, separate `with`
block or public `reset()`. The following is illustrative.

```kotlin
val arena = Arena(capacity)
for (method in methods) {
    arena.scope {
        val graph = buildGraph(method)
        arena.scope {
            val work = Worklist()
            analyze(graph, work)
        }
        emit(graph, output)
    }
}
```

The graph survives the inner rewind. The worklist expires there. The outer rewind releases the graph
and keeps the capacity for the next method. Output belongs to the caller and must contain independent
bytes and offsets. Returning a computed integer, or a borrow from an unaffected outer input, is fine.

## Storage selection

| Case | Storage |
|---|---|
| Bounded local scoped object outside a region | Function frame, possibly optimized away |
| Arena-compatible scoped class constructed in a region | Innermost active lexical allocation region |
| Scoped class with managed fields constructed in a region | Compile error |
| Local scoped struct | Ordinary value storage, subject to its embedded borrows |

A scoped class with managed fields lives in GC-visible frame storage outside a region. Constructing
it inside one is a compile error ([lifetimes](lifetimes.md#managed-fields-and-moving-gc)). A scoped
struct is a value and is unaffected.

A constructor inherits the destination allocation context for its dependent allocations. Ordinary
classes keep their existing behavior. An optimizer may eliminate storage only when identity,
aliasing, roots and lifetime remain valid.

**Large objects remain open.** Measure frame size, recursion depth, loop allocation counts and
green-thread stack budgets before choosing a cutoff or fallback. Reject unsupported cases in the
prototype. Never silently allocate scoped classes on the managed heap. Loop iterations may reuse a
slot only when no earlier object is still observable.

## Checkpoints and alias safety

Start with one fixed-capacity buffer per owner. Keep the physical buffer separate from lexical
regions. Nested scopes on one owner share a base and save only the bump cursor at entry. Live
addresses never move. Rewind on normal completion, early return, error, exception and cancellation.
Keep the owner alive until cleanup. A managed owner can wrap native memory. A freestanding host can
supply the memory itself.

Only the innermost scope may allocate from a shared cursor. Suspend older allocation capabilities
during a child checkpoint. The parent may still be read or mutated, subject to the lifetime rules.
For example, an inner call to `graph.addNode()` cannot store a newly allocated child in the outer
graph, even when the allocation happens in a helper. Use separate backing arenas for independent
capacity. API details for selecting multiple live regions remain open.

Enforce nesting even through aliases. A proposed owner guard tracks the active scope and task, and
rejects concurrent reuse, stale allocation capabilities and close while borrowed. Permit properly
nested entry. A lexical scope must remain active across suspension. No per-element generation check
is required if the compiler prevents escapes and the owner enforces these protocols.

## Native storage rules

- Native arena memory is never scanned by the collector. Reject managed fields transitively. Region-
  checked node links are allowed. A raw unmanaged array element has stricter requirements than a
  typed node with borrowed links.
- Check alignment, size multiplication, cursor addition and capacity before committing an allocation.
  Leave the cursor unchanged on failure. Require initialization before exposing typed reads.
- Start with an inline library callback. A trusted primitive must establish fresh lifetimes and
  unwind-safe cleanup. Ordinary code cannot claim that arbitrary storage is valid for a new lifetime.
  Decide the primitive and failure API before exposing custom allocators.

## Exhaustion and recovery

Do not grow a live arena. Report exhaustion as a recoverable, allocation-free failure. The proposed
hosted spelling is `error object ArenaExhausted`. Kit [singleton errors](errors.md) are managed
references. Propagate the error outside arena data, and define a native status at the freestanding
boundary.

For a JIT compilation, checkpoint output bytes, relocations and other pending metadata before entry.
On failure rewind scratch and discard all partial output. Publish only after success. A caller may
retry the whole compilation with a larger buffer under a retry and memory budget, or report failure.
Never replay arbitrary user scopes automatically.

## Possible later representations

A typed index into a table works today as a design option for dense graphs. Compressed links with an
implicit arena base are deferred. A byte offset needs a known owner, a representable range and a null
convention. Two nested regions can share a base while having different lifetimes, and two independent
arenas can have the same offset for unrelated objects. Neither case permits relaxing the escape
checks. A relocatable dump would also need a versioned layout, initialized padding, and validation of
lengths, alignment and links. Raw pointer graphs cannot be restored by copying their bytes.

## Open questions

- **Name clash.** `src/runtime/layout.h` already calls the MethodTable store an "arena"
  ([memory](../internals/memory.md#4-method-tables-type-metadata)). The library term here is also
  "arena". Decide whether to rename one of them before the name reaches public API.
- How implicit construction exposes fallibility in signatures, and how to lower it without managed
  services.
- The primitive and failure API that custom allocators need.
- The large-object cutoff, once frame costs are measured in S3 and S6.
