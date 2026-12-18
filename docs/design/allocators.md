# Reusable arenas and allocation regions

**Design, not implemented.** Read with [lifetimes](lifetimes.md),
[context inference](context.md) and the [implementation plan](scoped-plan.md).

## One owner, many lifetimes

An arena owns reusable backing memory. Each call to its library method
`scope` lends a fresh region and automatically supplies the allocation context.
There is no `in arena` syntax, separate `with` block or public `reset()`.
The following is illustrative.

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

The graph survives the inner rewind. The worklist expires there. The outer
rewind releases the graph and retains capacity for the next method. Output
belongs to the caller and must contain independent bytes and offsets. Returning
a computed integer or a borrow from an unaffected outer input is fine.

## Storage selection

| Case | Storage |
|---|---|
| Bounded local scoped object outside a region | Function frame, possibly optimized away |
| Arena-compatible scoped class constructed in a region | Innermost active lexical allocation region |
| Scoped value with managed fields | GC-visible frame, even inside a region |
| Local scoped struct | Ordinary value storage, subject to its embedded borrows |

A constructor inherits the destination allocation context for dependent
allocations. Ordinary classes keep their existing behavior. An optimizer may
eliminate storage only when identity, aliasing, roots and lifetime remain valid.

**Large objects remain open.** Measure frame size, recursion depth, loop
allocation counts and green-thread stack budgets before choosing a cutoff or
fallback. Reject unsupported cases in the prototype. Never silently allocate
scoped classes on the managed heap. Loop iterations may reuse a slot only when
no earlier object is still observable.

## Checkpoints and alias safety

The proposed first implementation uses a bump cursor over stationary chunks.
Save the chunk and cursor at entry. Rewind on normal completion, early return,
error, exception and cancellation. Keep the owner alive until cleanup. A managed
owner can wrap native memory. A freestanding host can supply the memory itself.

Only the innermost scope may allocate from a shared cursor. Suspend older
allocation capabilities during a child checkpoint. The parent may still be read
or mutated subject to the lifetime rules. For example, an inner call to
`graph.addNode()` cannot store a newly allocated child in the outer graph.
Reject it even when the allocation happens in a helper. Use separate backing
arenas for independent growth. API details for selecting multiple live regions
remain open.

Enforce nesting even through aliases. A proposed owner guard tracks the active
scope and task, rejecting concurrent reuse, stale allocation capabilities and
close while borrowed. Permit properly nested entry. A lexical scope must remain
active across suspension. No per-element generation check is required if the
compiler prevents escapes and the owner enforces these protocols.

## Native storage rules

- Native arena memory is never scanned by the collector. Reject managed fields
  transitively. Region-checked node links are allowed. A raw unmanaged array
  element has stricter requirements than a typed node with borrowed links.
- Check alignment, size multiplication, cursor addition and capacity before
  committing an allocation. Growth must preserve previous addresses. Define
  exhaustion reporting and initialization before exposing typed reads.
- Start with an inline library callback. A trusted primitive must establish
  fresh lifetimes and unwind-safe cleanup. Ordinary code cannot claim arbitrary
  storage is valid for a new lifetime. Decide the primitive and failure API
  before exposing custom allocators.
