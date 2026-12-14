# Object construction: constructor functions and object literals

**Status: design discussion (2026-12), nothing implemented.** Split out of
[object-model.md](object-model.md) (Design #2 in [roadmap.md](../roadmap.md#design-track)).
Related: the readonly-field TODO in [ir.md](../internals/ir.md#readonly-fields) and
initialization proofs in [nullability.md](../language/nullability.md#completed-milestones-n1n4).

## 1. Constructor functions instead of constructors

**Problem.** A classic constructor runs on an uninitialized object. It can call virtual methods
or let `this` escape before every field is stored, and that code sees zero fields. A null
non-null field traps when loaded (ir.md "Nullability"), but `val` and primitive fields can still
be seen before their value, which is the TODO "no reads before initialization" in ir.md.

**Idea** (Rust/Go-like). There are no constructors. An **object literal** `Person{name, age}`
supplies every field at once and is the only way to create an object. **Constructor
functions** are static factories with access to the literal:

```kotlin
class Person {
    val name: String
    val age: Int
    constructor fun new(name: String, age: Int): Person {
        require(age >= 0)
        return Person{name, age}
    }
}
```

What this gives:

- Nothing can observe a half-built object, so non-null and `val` fields hold by construction
  with no flow analysis. The verifier rule becomes "a readonly field is stored only by the
  literal", which could be a single IR op `new C(f1, f2, ...)`.
- No `this` escaping and no virtual calls during construction.
- Named constructors (`Color.fromRgb`, `Color.fromHex`), which removes the current
  "constructors cannot be overloaded" limit.
- Failable construction: return `T?` or an error return (`E!T`).
- Returning existing instances (interning, caches, singletons) or a subtype.
  *(Note: for classes with `===`, returning a cached instance is observable through `===`, so
  caching vs allocating becomes part of the API contract; see [object-model.md](object-model.md).)*

Rules this needs:

- **The literal is private to the class** (or the file or module), otherwise invariants can
  be bypassed. Plain records may opt into a public literal.
- The `constructor` keyword mainly exists to constrain the return type (`T`, a subtype, `T?`,
  `E!T`), to let `Person(...)` resolve to a default constructor function, and to
  serve as a generic `T : new()`-style constraint (a static interface member).
- A primary constructor `class P(val x: Int)` could become sugar for a generated
  `constructor fun new(x) = P{x}`.
- Deserialization and reflection need a policy: either go through a constructor function or
  use an explicitly unsafe allocation.

## 2. Open: inheritance

A subclass literal needs the base class's fields. Listing them breaks encapsulation (they may
be private) and skips the base class's checks. Calling `Person.new` doesn't help either: it
returns a *finished* `Person` whose runtime type is fixed (and which might be a cached,
shared instance), so it can't be extended into a `Student`. Candidate: the base class
exposes a **base part**, a field bundle with no identity that only a subclass literal can
consume:

```kotlin
class Student : Person {
    val school: String
    constructor fun new(name: String, school: String) =
        Student{ super = Person.part(name), school }
}
```

Unresolved. Start with closed classes only.

## 3. Open: cycles

If every field is set at once, two objects that point at each other through non-null `val`
fields can't be built. Example: a root and children with a back-pointer to `parent`. Making
the elements of `children` nullable doesn't help; the cycle runs through `parent`. Options,
in order of preference:

1. A mutable collection behind a `val` (`val children = ArrayList<TreeNode>()`). Build the
   root first, then each child with `parent = root`, then add the children.
2. A nullable or `lateinit` back-pointer.
3. Later, if needed: a recursive literal group (like OCaml's `let rec`). The compiler
   allocates all the objects and then fills their fields; inside the group the names can only
   be stored, never dereferenced.

## 4. Suggested order

1. Constructor functions and literals for closed classes (resolves the readonly-field TODO for
   most code).
2. Value classes (see [object-model.md](object-model.md#value-classes-identity-free)), initially
   heap-allocated, then flattened under the atomic-width rule.
3. Inheritance base parts and cycles.
