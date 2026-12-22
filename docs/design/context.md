# Context parameters and region inference

Status: lexical providers are implemented; region inference is a design draft. Examples are
illustrative.

Prefer inferred allocation requirements. The rules below propose how to make that inference
predictable. See [lifetimes](lifetimes.md), [allocators](allocators.md) and the
[implementation plan](lifetimes.md#implementation-plan).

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

Assume `Graph` is an arena-compatible scoped class. The compiler infers a caller-provided region for
`createGraph`. The library scope supplies it automatically. Neither of the other functions needs an
allocator. `passThrough` returns a borrow of its input. Returning a scoped type alone cannot tell us
which signature to infer.

1. Begin with local frame storage for bounded local work. Resolve lexical providers introduced by
   `arena.scope`. Dependent allocations, including a constructor's, use the chosen destination
   ([storage selection](allocators.md#storage-selection)).
2. Trace the origins of results and stores. If a fresh eligible construction must survive the
   function, infer a required caller region and tie the result to it. Propagate unsatisfied
   requirements through forwarding calls. A callee that uses only locals keeps its local allocation
   behavior, whatever its caller does.
3. Respect explicit scope boundaries. Never lift a construction out of a closing arena, extend an
   input borrow or promote a frame-only object. If a new graph captures a borrowed input, require
   that input to outlive the graph storage. Reject ambiguous mutable destinations until they are
   constrained.
4. Resolve the nearest compatible provider. For the prototype, require an actual provider at entry
   points that cannot propagate a requirement. Diagnose the call path and suggest opening a scope.

```kotlin
fun forward(): Graph = createGraph()       // propagates the requirement
fun invalid(): Graph = arena.scope {
    createGraph()                         // rejected at the rewind boundary
}
```

Expose inferred requirements in queries and public module signatures. A change that adds an
allocator dependency must invalidate affected clients. Lower resolved parameters to ordinary
arguments. Use a fixed point for recursive calls, or require an explicit signature where inference is
ambiguous.

## Lexical providers

Implemented: region inference for scoped classes (see the
[arena plan](arenas-plan.md)), and `context(name: Type)` parameters and `using val` providers. See the
[language reference](../language/reference.md#context-parameters) for the rules and the
[assembler](assembler.md) for a consumer. Region inference passes the arena as such a parameter.

Not supported yet: context in function types, constructors with context, context types that use the
function's type parameters, `using var`, and writing a context argument at a call.

A `private using val` field of one scoped class that holds another is subject to the
[arena link rules](../language/reference.md#arenas), so an `Emitter(using val asm: Assembler)` has to
be constructed in the same arena block as its assembler.

## Deferred

Task context is out of scope. A future green-thread context could carry a reusable allocator owner,
tracing values, cancellation and deadlines, but its snapshot, inheritance, override and detached-task
rules wait for the scheduler design (see [self-hosted JIT](self-hosted-jit.md#4-task-context-and-allocation-effects)).
Static region arguments must not depend on task-local lookup, including in a freestanding JIT.
