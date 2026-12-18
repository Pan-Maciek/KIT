# Object construction: constructor functions and object literals

**Status: implemented — constructor functions, object literals, verifier structural readonly/definite-init proofs, and the Stage 1 foundations (classes, structs, inline `String`); only the deferred/edge items below remain open.**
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

1. **Mutual exclusion.** If a `class` or `struct` declares any `constructor fun`, it **cannot**
   declare primary constructor parameters `(...)` or `init { ... }` blocks. For a `struct` with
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
   - **Evaluation order:** All supplied field expressions are evaluated first in written order,
     followed by omitted default field initializers in declaration order. Only after every value is
     computed (and no validation/argument expression can fail) does allocation occur (`new` /
     `new.inline`), followed immediately by field stores, and finally any trait `init { ... }`
     epilogues on the fully initialized object.
4. **Traits interaction.**
   - Defaulted trait fields are initialized as direct stores during literal construction; trait
     `init { ... }` runs after the object is fully initialized.
   - Delegated traits (`: T by field`) work normally when `field` is initialized in the literal.
   - Trait constructor parameters (`: Resource(path)`) on a class with `constructor fun`s are
     deferred (rejected with a compile error for now).
5. **Inline arrays in object literals.**
   - A `private inline val data: Array<T>` or `ImmutableArray<T>` field may omit its initializer on
     the declaration and be supplied in the object literal via:
     - `Array<T>(n)` / `ImmutableArray<T>(n)`
     - `Array<T>(n) { i -> ... }` / `ImmutableArray<T>(n) { i -> ... }` (inlined loop when given a
       lambda literal — zero closure allocation)
     - `ImmutableArray<T>.copyOf(src, from, len)` and `ImmutableArray<T>.copyConcat(a, b)` for
       zero-closure, single-allocation bulk initialization (used by `std/kit/core/String.kit`).

## 2. Verifier: structural readonly & definite-initialization proof

In IR ([ir.md](../internals/ir.md#readonly-fields)), readonly-field initialization is verified
**structurally** without a new opcode, function flag, or image-format bump:

- A local register `%r` is **fresh** for class `C` if every write to `%r` is `new C` or
  `new.inline C`.
- A forward dataflow pass tracks, per fresh register `%r`, the set of `readonly` fields stored so
  far and whether `%r` has **escaped** (any use other than `field.store` of a field of `C` or
  `field.array.store` on `%r`: e.g. `mov`, call argument, field/array value store, `ret`, closure
  capture, `throw`, or exception edge).
- **Rules on a fresh register `%r`:**
  1. `field.store` to a `readonly` field of `C` on `%r` is legal iff `%r` has not escaped and that
     field has not already been stored (**single-write**).
  2. `field.array.store` to an inline `ImmutableArray` field of `C` on `%r` is legal iff `%r` has
     not escaped (allowing fill loops before escape, and forbidding mutation after escape).
  3. At every escape point (and before reading a field of `%r`), **every** `readonly` field of `C`
     must be definitely initialized along all paths (**definite-init**, **no reads before init**).
- **Transition:** The legacy `C::init`-by-name rule remains as a secondary path solely for primary
  constructors (which may run `init { ... }` blocks and trait `$fields` helpers); dead
  `::__init_body` rules are removed.

## 3. Resolved: no class inheritance

With classic class inheritance replaced by **traits + `private inline val`**
([traits-and-composition.md](traits-and-composition.md)), every `class` is closed (`final`) and
owns all its fields directly. There are no `open class`es and no `super(...)` constructor chains, so
no "base parts" mechanism is needed.

## 4. Open: cycles

If every field is set at once, two objects that point at each other through non-null `val` fields
cannot be built directly. Options, in order of preference:

1. A mutable collection behind a `val` (`val children = ArrayList<TreeNode>()`).
2. A nullable or `lateinit` back-pointer.
3. Later, if needed: a recursive literal group (like OCaml's `let rec`).

## 5. Delivery order

1. **[Done]** Verifier structural readonly/definite-init proof (`checkConstruction` in `compiler/verify/VerifyFunction.kit`; dead `__init_body` removal).
2. **[Done]** `constructor fun`s + object literals for classes and structs, plus zero-closure
   inline-array initializers (`copyOf`/`copyConcat` + inlined lambda fill) and bootstrap seed.
3. **[Done]** Migrate `std/kit/core/String.kit` to `private inline val data: ImmutableArray<UByte>` using
   `internal constructor fun`s (`copyOf`, `concat`, `slice`, `ofByte`, `ofDigits`; no `String(n)`
   constructor, so `String(...)` is rejected as having no `new` constructor) and tighten the
   `String` shape check in `VerifyModule.kit` to `ImmutableArray<u8>` only.
4. **[Next]** Value classes ([object-model.md](object-model.md#value-classes-identity-free)),
   initially heap-allocated, then flattened under the atomic-width rule.
5. **[Later]** Cycles (if needed) and migrating primary constructors onto the strict verifier path.
