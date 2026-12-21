# Scoped step 1: scoped types in stack frames

Status: implemented · 21 December 2026

A scoped class is declared like a struct (constructor fields only, no `init`), and its image
record is a `Scoped` struct. Its constructor returns the object by value into storage the caller
then refers to.

First step toward arenas, after the syntax. Read with [lifetimes](lifetimes.md). It replaces the
ordering of the [S1/S2 plan](scoped-types-s1-s2-plan.md), whose verifier and image work stays.

```kotlin
scoped class Counter(var count: Int, val name: String)

fun bump(c: Counter) { c.count++ }   // the caller sees the change

fun main() {
    val c = Counter(0, "hits")       // lives in main's frame, no GC allocation
    bump(c)
    println("${c.name}: ${c.count}")  // hits: 1
}
```

## Representation

**Superseded:** the reference is now a one-word `ptr<struct<C>>`
([ir.md](../internals/ir.md#structs-and-byrefs)), step A1 of the [arena plan](arenas-plan.md). The
rest of this section describes the first implementation.

The object is struct storage in the creating function's frame. A reference to it is a
`byref<struct<C>>`, which is how `this` of a struct method already works. Frame root maps already
cover managed fields, and the verifier already rejects storing or returning a byref. **No new
opcodes, image format, GC or JIT changes are expected.**

The cost: a function with a struct or byref register is compiled by the baseline JIT only. It is
not inlined or optimized by the SSA tier ([ir.md](../internals/ir.md#structs-and-byrefs)). So this
step saves allocations but can make the code around them slower. Measure before adopting it in the
compiler.

## Rules in this step

Allowed for a scoped class: construction into a local `val`, another `val` naming the same object,
passing it as an argument or receiver, reading and writing its fields, and methods.

A scoped struct stays a value: copies are independent, and it may be a `var`.

Rejected for both:

- fields of classes or structs (including other scoped types), arrays, globals, tuples
- returning one, including from a `constructor fun` or as `E!T`
- generic type arguments, `Any`, traits, boxing, casts, string templates of the whole value
- lambda capture, function types, `extern` and `@Native` boundaries
- `T?`, `==` and `===`, and for a scoped class a `var` or reassignment

Reassigning a class `var` would need each construction to have its own storage. Links, nullable
references and results come with later steps.

## Work, in order

1. **Scoped struct.** Sema restrictions; lower as an ordinary struct marked `Scoped` in the image.
2. **Verifier.** Reject a `Scoped` struct in every heap, global, capture and type-argument
   position, so a wrong lowering cannot get through. Add negative fixtures.
3. **Scoped class.** Sema keeps reference semantics and methods; layout and lowering use struct
   storage, and every use of the reference is the byref.
4. **Tests and docs.** Runtime behaviour (mutation through aliases and calls, loops, recursion,
   managed fields surviving a forced collection), one diagnostic per rejected use, reference page.

The compiler cannot use the syntax until the bootstrap seed is promoted.

## Later steps

The arena work is planned in [useful arenas](arenas-plan.md).

- **Links (`a.next = b`).** Fields that hold a `ptr`, with inferred lifetime requirements.
- **Arenas.** Arenas hold no managed references. Constructing a scoped class that has managed
  fields into an arena region is a compile error, not a silent move to the frame.
