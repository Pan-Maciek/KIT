# Useful arenas: what is needed

Status: proposed, for review · 21 December 2026

Follows [scoped types in stack frames](scoped-class-frame-plan.md). Design rules stay in
[allocators](allocators.md), [lifetimes](lifetimes.md) and [context](context.md).

**Useful** means this program compiles, is safe, and beats the same code on the GC heap:

```kotlin
scoped class Node(var left: Node?, var right: Node?)

fun build(depth: Int): Node =                      // allocates in the caller's region
    if (depth == 0) Node(null, null) else Node(build(depth - 1), build(depth - 1))

fun count(n: Node?): Int = if (n == null) 0 else 1 + count(n.left) + count(n.right)

fun main() {
    val arena = Arena(1 shl 20)
    for (i in 0..<1000) arena.scope { println(count(build(10))) }
}
```

## Speed comes first

Today a reference to a scoped class is a two-word `byref`, and any function holding one is
compiled by the baseline JIT only. Measured on a release build, 20 million short-lived objects
with eight method calls each:

| Object | Time |
|---|---|
| ordinary class (GC heap, optimized) | 1.3 s |
| scoped class (stack frame, baseline only) | 2.6 s |

This is the GC's best case, but arenas built on `byref` would likely have lost to it. So a scoped class
reference is now a **one-word untraced pointer**, `ptr<C>` in the IR (step A1, done). The second row
went from 2.6 s to 1.37 s, against 1.31 s for the GC in the same run. Functions that receive the object
are optimized. The function that creates it holds the storage in a struct register and stays on the
baseline JIT, which is the remaining gap; arena allocation has no such register. Links need `ptr` too,
since a field cannot hold a byref.

## Work

| Step | Adds | Can then write |
|---|---|---|
| A1 Pointer references (done) | `ptr<C>` in IR, image, verifier and both JIT tiers. Replaces `byref` for scoped class. Gate: the benchmark above is no slower than the GC; frame allocation is 5% short of it, to be met by A2. | Today's programs, fast |
| A2 Arena and scope (done) | `mmap`ed `Arena`, `scope` as a std method with a `scoped` lambda, construction inside the braces, rewind on every exit, exhaustion panics. The benchmark takes 1.09 s against 1.30 s for the GC. | Temporary objects in loops |
| A3 Links (done) | `Node?` fields, `var` references, `==`/`===` identity, and the rule that nothing may point to a shorter-lived object. For now a link joins only objects of one region. | Lists, traversal |
| A4 Caller regions (done) | Functions that return new objects, region inference including recursion, lifetime relations between parameters | Builders and trees: the program above |
| A5 Arena arrays (fixed size done) | `ScopedArray<T>` of numbers, scoped classes and `ScopedArray`s, then a growable list in std | Graphs, operand lists, worklists |
| A6 Adoption | Seed promotion, tooling shows inferred regions, one real user in the compiler or JIT | Production use |

A3's rule is stricter than the [lifetimes](lifetimes.md#mutating-through-aliases) table, which lets an
inner object point at an outer one. With links kept within a region, what is read through one is
exactly in that region, so it can be stored to again (appending at a list's tail). Allowing inward to
outward links later needs the checker to tell a known region from a lower bound.

A4 is inferred in `compiler/frontend/sema/SemaRegions.kit`: a function that needs the arena gets a hidden `$arena`
context parameter, and the IR verifier finds what each function returns and asks of its callers again.
Not covered yet: trait, generic and fallible functions, and telling apart the regions of one function's
temporaries from those of its result.

A5's arrays have `Array` semantics. Their type in the IR is `ptr<Array<E>>`, so the array instructions
work on them; the name leaves room for arrays in a stack frame. The growable list is open: it wants a
generic scoped class, which cannot be constructed in an arena yet.

A4 is where arenas become useful. A5 is needed for compiler and JIT data.

## Not needed yet

`ref` parameters, `Span` views, contract syntax, several live arenas with explicit selection,
custom allocators, scoped generics, growing an arena.

## Open decisions

1. C++ JIT work for `ptr<C>` (recommended), or baseline-only speed until a JIT written in Kit.
2. Decided: `arena.scope` is a std method taking a `scoped` lambda. Exhaustion is a panic until a
   constructor can fail.
3. The first real user: it decides how early A5 is needed.
