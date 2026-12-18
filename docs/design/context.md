# Context parameters and task context

**Design draft.** Prefer inferred allocation requirements. The rules below
propose how to make that inference predictable. Examples are illustrative.
See [lifetimes](lifetimes.md), [arenas](allocators.md) and the [implementation plan](scoped-plan.md).

## Inferring a caller region

```kotlin
fun createGraph(): Graph = Graph()
fun inspect(graph: Graph): Int = graph.size
fun passThrough(graph: Graph): Graph = graph

arena.scope {
    val graph = createGraph()
    inspect(graph)
}
```

Assume `Graph` is an arena-compatible scoped class. The compiler infers a
caller-provided region for `createGraph`. The library scope supplies it
automatically. Neither of the other functions needs an allocator.
`passThrough` returns a borrow of its input. Returning a scoped type alone
cannot tell us which signature to infer.

1. Begin with local frame storage for bounded local work. Resolve lexical
   providers introduced by `arena.scope`. Constructors inherit the chosen
   destination for dependent allocations.
2. Trace the origins of results and stores. If a fresh eligible construction
   must survive the function, infer a required caller region and tie the
   result to it. Propagate unsatisfied requirements through forwarding calls.
   A callee using only locals keeps its local allocation behavior regardless
   of its caller.
3. Respect explicit scope boundaries. Never lift a construction out of a
   closing arena, extend an input borrow or promote a frame-only object.
   If a new graph captures a borrowed input, require that input to outlive
   graph storage. Reject ambiguous mutable destinations until constrained.
4. Resolve the nearest compatible provider. For the prototype, require an
   actual provider at entry points that cannot propagate a requirement.
   Diagnose the call path and suggest opening a scope. Whether bounded caller
   frames can also supply a general region is open.

```kotlin
fun forward(): Graph = createGraph()       // propagates the requirement
fun invalid(): Graph = arena.scope {
    createGraph()                         // rejected at the rewind boundary
}
```

Expose inferred requirements in queries and public module signatures. A change
that adds an allocator dependency must invalidate affected clients. Lower
resolved parameters to ordinary arguments. Use a fixed point for recursive
calls or require an explicit signature where inference is ambiguous.
`context(region: Region)` is a possible explicit spelling. Whether to support
it, general dependency injection and same-type disambiguation is open.

## Task context

A lexical region travels as a checked argument. A future green-thread task
context may carry a reusable allocator owner, tracing values, cancellation and
deadlines. An inherited owner does not grant access to any active borrow.

Proposed semantics for green threads:

- Snapshot bindings at spawn. Overrides shadow parent bindings and restore
  previous values on all exits. Keep context with the task across suspension
  and migration. Propagate cancellation downward and cap child deadlines at
  the parent's deadline.
- Give concurrent children independent scratch or exclusive leases. Reject
  captures of active regions in detached tasks. Supporting joined borrowers
  requires both lifetime and synchronization guarantees.
- Decide key typing, allocator inheritance and lookup costs with the scheduler.
  Static region arguments must work without task-local lookup, including in
  a freestanding JIT.
