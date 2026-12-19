# Object construction: constructor functions and object literals

**Status: implemented — constructor functions, object literals (the verifier's readonly/definite-init proof was removed), and the Stage 1 foundations (classes, structs, inline `String`); only the deferred/edge items below remain open.**
Split out of [object-model.md](object-model.md) (Design #2 in [roadmap.md](../roadmap.md#design-track)).
Related: the readonly-field rules in [ir.md](../internals/ir.md#readonly-fields),
[inline-fields.md](inline-fields.md), and initialization proofs in
[nullability.md](../language/nullability.md#completed-milestones-n1n4).

## 1. Constructor functions and object literals

**Problem.** A classic constructor runs on an uninitialized object. It can call methods or let
`this` escape before every field is stored, exposing zero/null fields. A null non-null field traps
when loaded ([ir.md](../internals/ir.md#nullability)), but `val` and primitive fields can still be
observed before initialization, and constructors cannot be named or return `T?` / `E!T`.

**Design.** A `class` or `struct` uses **either**:
- **Compact primary constructor** (`class Point(val x: Int, val y: Int)`, `struct Vec2(var x: Double, var y: Double)`), kept as concise sugar when no custom construction logic is needed; **or**
- **Explicit body fields + `constructor fun`s**, using private **object literals** to allocate and initialize all fields at once:

```kotlin
class Person {
    val name: String
    val age: Int

    constructor fun new(name: String, age: Int): Person {
        require(age >= 0)
        return Person { name = name, age = age }
    }

    constructor fun of(name: String): Person = Person { name, age = 0 }
}
```

### Rules

0. **Nothing observes a partly built object.** Every declaration initializes from values computed
   before allocation, with no `this`. There are no `init` blocks anywhere (`init { }` is a compile
   error). A field initializer is checked in the scope of a `constructor fun` body: it sees the
   constructor/trait parameters and the *earlier* fields of the declaration (as plain values bound to
   the registers that computed them), and top-level declarations; it cannot name `this`, a member
   (method, computed property, even an abstract one) or a lambda capturing one. A **primary
   constructor is pure sugar** for `constructor fun new(params): C = C { field = <initializer>, ... }`,
   and is lowered through the object-literal path (`FunSym.ctorLit`, built by
   `ConstructorChecker.buildCtorLiteral`); there is no separate construction code. Code that needs
   `this` after construction runs in a `constructor fun` (`val c = C { ... }; register(c); return c`).
1. **Mutual exclusion.** If a `class` or `struct` declares any `constructor fun`, it **cannot**
   declare primary constructor parameters `(...)`. For a `struct` with
   `constructor fun`s, fields are declared as `val`/`var` in the struct body (supporting
   `@FieldOffset(n)` under `@StructLayout(LayoutKind.Explicit)`).
2. **Multiple & named constructor functions.**
   - A `class` or `struct` may declare any number of `constructor fun`s, with normal visibility
     (`public` default, `internal`, `private`) and standard overloading by name and parameter types.
   - `constructor fun new(...)` is the default constructor invoked by `Foo(...)` (and also callable
     as `Foo.new(...)`).
   - Named constructor functions (e.g., `constructor fun of(...)`, `constructor fun fromBytes(...)`)
     are called on the type name: `Value.of("")`, `Box.of(1)`, `Box<Int>.of(1)`.
   - `constructor fun`s have no `this` receiver.
   - Allowed return types for a `constructor fun` of `C` (with class type params `C<T...>`):
     `C`, `C?`, or `E!C` / `!C`.
3. **Object literals (`C { ... }`).**
   - Syntax: `Person { name = n, age = a }` with field-name shorthand `Person { name, age }` (and
     generic `Box<Int> { value = 1 }` or inferred `Box { value = 1 }`). Fields are separated by
     commas or newlines; `{}` is allowed when all fields are defaulted or the type has no fields.
   - **Privacy:** Object literals are allowed **only** inside a `constructor fun` of the same
     enclosing `class`/`struct`. Outside `constructor fun`s, callers must go through a constructor
     function so invariants cannot be bypassed.
   - **Trailing-lambda disambiguation:** Inside a `constructor fun` of `C`, `C { ... }` and
     `C<...> { ... }` always parse as an object literal (use `C({ ... })` to invoke a constructor
     taking a trailing lambda). Outside `C`'s `constructor fun`s, `Name { ... }` remains a normal
     trailing-lambda call.
   - **Field completeness:** Every stored field without a default initializer (including non-defaulted
     trait fields and `private inline val` array fields) must be supplied exactly once. Fields with
     default initializers or `lateinit var` may be omitted (defaulted fields may be overridden).
     Computed (`get()`/`set()`) properties cannot be listed.
   - **Evaluation order:** The trait arguments are evaluated first (in written order), then the
     supplied field expressions in written order, followed by the omitted default field initializers:
     the traits' fields first (the traits a trait extends first), then the class's own in declaration
     order. Only after every value is computed (and no validation/argument expression can fail) does
     allocation occur (`new` / `new.inline`), followed immediately by the field stores, each field
     once. The same order holds for a primary constructor (its parameters are the first locals) and for
     an immortal class (`object`, `enum class`), where the stores go into the preallocated instance.
4. **Traits interaction.**
   - A trait is initialized **only through its parameter list**: its parameters and field initializers
     are a pure function from the arguments to its fields, evaluated before allocation. A field
     initializer may validate by calling a top-level function that uses `require`. A trait has no
     `init` block and no `constructor fun`.
   - **Trait arguments in a literal.** A class with `constructor fun`s passes the arguments of its
     parameterized traits as an entry in the literal beside the fields:
     `Person { Named(raw), age = 3 }` (generic traits as in the supertype list, `Box<T>(x)`). Each
     parameterized, non-delegated trait of the class is given exactly once; the entry is checked
     against the trait's parameters. Listing the arguments in the supertype list of such a class is an
     error (`a class with constructor functions passes the parameters of trait 'T' in its object
     literals`). A primary-constructor class `class P(raw: String) : Named(raw)` desugars to exactly
     that literal.
   - The fields of a trait that takes parameters cannot be set directly in a literal (error: the
     field belongs to trait 'T', which takes parameters). A trait without parameters works as before:
     its stored fields with initializers are defaults, those without are set in the literal.
   - Field order: the traits' fields first (a trait's own supertypes first), then the class's fields.
   - Delegated traits (`: T by field`) work normally when `field` is initialized in the literal.
5. **Inline arrays in object literals.**
   - A `private inline val data: Array<T>` or `ImmutableArray<T>` field may omit its initializer on
     the declaration and be supplied in the object literal via:
     - `Array<T>(n)` / `ImmutableArray<T>(n)`
     - `Array<T>(n) { i -> ... }` / `ImmutableArray<T>(n) { i -> ... }` (inlined loop when given a
       lambda literal — zero closure allocation)
     - `ImmutableArray<T>.copyOf(src, from, len)` and `ImmutableArray<T>.copyConcat(a, b)` for
       zero-closure, single-allocation bulk initialization (used by `std/kit/core/String.kit`).

## 2. Verifier: no readonly proof (removed)

The verifier used to prove, by a forward dataflow over fresh registers (`checkConstruction`), that a
`readonly` field is stored once, before its object escapes. That proof was removed: nothing at run time
depends on it, and the verifier keeps only memory-safety checks ([ir.md](../internals/ir.md#readonly-fields)).
The verifier accepts a store to a `readonly` field anywhere. The rule is kept at the source level: sema
rejects assignment to a `val` property (`SemaAssign.kit`), so only constructor code that kitc lowers stores to
one. Sema guarantees that no code sees `this` before the object is complete (rule 0), and an object literal stores
each field once; a loaded non-null field is still checked at run time ([ir.md](../internals/ir.md#nullability)).
A smaller, local verifier rule that lets tiers drop that check is planned in
[initialization.md](initialization.md#3-verifier-construction-rule).

## 3. Resolved: no class inheritance

With classic class inheritance replaced by **traits + `private inline val`**
([traits-and-composition.md](traits-and-composition.md)), every `class` is closed (`final`) and
owns all its fields directly. There are no `open class`es and no `super(...)` constructor chains, so
no "base parts" mechanism is needed.

## 4. Open: cycles

If every field is set at once, two objects that point at each other through non-null `val` fields
cannot be built directly. Options, in order of preference:

1. A mutable collection behind a `val` (`val children = ArrayList<TreeNode>()`).
2. A nullable or `lateinit` back-pointer. The agreed next step is a write-once `lateinit val`
   and, later, phase-2 initializers that may use `this`
   ([initialization.md](initialization.md#4-lateinit-as-an-ir-field-kind)).
3. Later, if needed: a recursive literal group (like OCaml's `let rec`).

## 5. Delivery order

1. **[Done, later removed]** Verifier structural readonly/definite-init proof (`checkConstruction`; dead `__init_body` removal). The verifier no longer checks it (section 2).
2. **[Done]** `constructor fun`s + object literals for classes and structs, plus zero-closure
   inline-array initializers (`copyOf`/`copyConcat` + inlined lambda fill) and bootstrap seed.
3. **[Done]** Migrate `std/kit/core/String.kit` to `private inline val data: ImmutableArray<UByte>` using
   `internal constructor fun`s (`copyOf`, `concat`, `slice`, `ofByte`, `ofDigits`; no `String(n)`
   constructor, so `String(...)` is rejected as having no `new` constructor) and tighten the
   `String` shape check in `VerifyModule.kit` to `ImmutableArray<u8>` only.
4. **[Next]** Value classes ([object-model.md](object-model.md#value-classes-identity-free)),
   initially heap-allocated, then flattened under the atomic-width rule.
5. **[Later]** Cycles (if needed).
