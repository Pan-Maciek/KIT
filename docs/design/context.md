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

## Lexical providers

Declare ordinary context requirements explicitly. Only allocation requirements
get the special inference above. A context parameter has a name inside the
callee and supplies calls in its body. It adds no implicit receiver or imports.

```kotlin
context(asm: Assembler)
inline fun ifZero(reg: Gp64, body: () -> Unit) {
    val done = label()
    test(reg, reg)
    jne(done)
    body()
    bind(done)
}

scoped class Emitter(private using val asm: Assembler) {
    fun emit() {
        ifZero(rax) { mov(rbx, rcx) }
    }
}
```

A local `using val asm = Assembler(output)` supplies the enclosing block from
its declaration onward. A `private using val` field on a class or struct
supplies instance methods through the receiver. Ordinary field lifetime rules
still apply. Provisionally allow `using var` with the same checks on every
assignment. Read its current value at each call. Reassignment cannot redirect
an argument already passed. Keep the region capability controlled by `scope`.

Resolve by exact static type initially. Reject duplicate providers of one type
in a single scope. The closest lexical provider wins, so a local shadows a
field. Check lifetime safety on the chosen binding without silently falling
back to an outer one.

1. Check ordinary arguments and discard candidates missing any context.
2. Keep the best candidates under ordinary overload specificity.
3. Among equally specific candidates prefer the most context parameters.
   Count distinct required types and reject duplicate requirements.
4. Diagnose a remaining tie with both signatures and provider locations.
   For example, overloads requiring only an assembler or only a logger tie
   if both are available. An equally specific overload requiring both wins
   over either, and a context-free overload works when neither is available.

Include context types in overload identity and module signatures. Show the
chosen arguments in queries and optional editor hints. See the [assembler
example](assembler.md) for a consumer.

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
