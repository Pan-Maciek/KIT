# Constraints, implicit traits and generic math

Status: decided direction (2026-12-12, 2026-12-13). Syntax is illustrative and nothing here is implemented.
Generic invariance and dictionaries are in [design.md](design.md#3-generics-reified-always-specialized-when-it-pays);
the runtime side of dictionaries is in [jit.md](../internals/jit.md#shared-generic-code).

## Named constraints and generic math

Traits declare operations. Constraints combine requirements. Neither specifies a code shape.

- **`trait`** is nominal (the language keyword, see [reference.md](../language/reference.md#7-traits--delegation)).
  Conformance must be declared: matching member names and signatures alone do not suffice.
- **Implicit trait** is structural. A type satisfies it through accessible members with exact
  signatures. An explicit declaration is optional.
- **`constraint`** names a reusable, possibly generic combination of other constraints, trait
  requirements and class bounds. It declares no members, has no instances or dispatch slots, and cannot
  be implemented, cast to or used as a value type. No anonymous member lists in bounds.

### Structural matching

Initially use implicit traits only as generic bounds, directly or through named constraints. For each
required operation, find one unambiguous accessible member with the same name and exact parameter and
result types after substitution, including nested nullability. Do not apply argument conversions,
contravariant parameter matching or covariant return matching.

```kotlin
implicit trait Producer<T> { fun produce(): T }

class Kennel { fun produce(): Dog = Dog() }
class Shelter { fun produce(): Animal = Dog() }
```

`Kennel` satisfies `Producer<Dog>`, not `Producer<Animal>`. `Shelter` satisfies `Producer<Animal>`:
returning a dog from its body is legal because the declared result is `Animal`. Similarly, a method
accepting `Animal` does not match a requirement to accept `Dog`, and a result of `List<String>` does not
match `List<String?>`. Test these mismatches with both inferred and explicit conformance.

Use structural bounds when existing types should work without adapters. Prefer a nominal trait when
matching methods alone would accidentally opt a type into a contract its author never intended.

### Explicit conformance is a compile-time promise

```kotlin
implicit trait Printable { fun print() }

class Document { fun print() { ... } }
class Report : Printable { fun print() { ... } }

class Printer<T : Printable> {
    fun execute(value: T) { value.print() }
}
```

Both types work with `Printer`. Removing `Document.print` fails where a use requires
`Document : Printable`. Removing `Report.print` fails at the class declaration even if no caller uses it
as `Printable`. Use the same signature, accessibility and ambiguity checks in both cases. The spelling of
any `override` marker is still open.

**Adding or removing the explicit promise on an otherwise conforming type must not change runtime
semantics.** It must not make a final method virtual, pick a different overload, introduce boxing, or
change type identity or trait dispatch. Do not use the presence of the declaration as a runtime
conformance flag.

Static conformance does not imply static dispatch. In `Printer.execute`, kitc checks `print` against
`Printable`, and the generic dictionary supplies the resolved operation. A final member can use a direct
call, a virtual member must honor the receiver's override, and a struct can use an unboxed constrained
call ([structs.md](structs.md#5-reified-generics-and-constrained-calls)). No runtime
member-name search is needed.

For a constrained call, verify the member against the trait that declares it, not the name of the
composed constraint. For an implicit trait, check the exact substituted signature before binding the
operation in the dictionary. A shared code shape is not a signature match.

**Acceptance:** compile the same conforming type with and without the explicit promise. Check the same
selected member, derived override and unboxed struct behavior in both versions. Then remove the member
and verify the different diagnostic sites, including an explicitly conforming type with no uses.

### Composition

```kotlin
constraint PrintableEntity = Entity & Printable & NonNull
constraint OrderedKey<T> = NonNull & Comparable<T>
constraint Summable<T> = Addition<T> & AdditiveIdentity<T>
```

For `T : PrintableEntity`, require `T` to be `Entity`, satisfy the implicit `Printable` trait and meet
the non-null bound. For `K : OrderedKey<K>`, require the nominal `Comparable<K>` contract. Substitute
arguments, expand named requirements and reject cycles. Code using a constraint can call the members its
constituent contracts guarantee. The named constraint adds neither a dispatch layer nor a new overload
discriminator.

**Non-null bound.** `<T : NonNull>` would admit `String`, `Int` and an inline `Point` without boxing, and
reject `String?`. `T : Any` is a reference bound and cannot express this. The constraint needs no marker
trait on the admitted types. See [nullability.md](../language/nullability.md#generic-bounds-and-map-absence).

### Natural ordering

The nominal trait in `OrderedKey<T>` returns a three-way comparison result. The receiver is
the left operand, so `a.compareTo(b)` returns `Less` when `a < b`.

```kotlin
enum Ordering : Int8 {
    Less = -1,
    Equal = 0,
    Greater = 1;

    fun then(next: () -> Ordering): Ordering =
        if (this == Ordering.Equal) next() else this

    fun reversed(): Ordering = when (this) {
        Ordering.Less -> Ordering.Greater
        Ordering.Equal -> Ordering.Equal
        Ordering.Greater -> Ordering.Less
    }
}

trait Comparable<T> {
    operator fun compareTo(other: T): Ordering
}
```

For example, compare surnames first and read given names only on a tie. Reversing the
second result changes only the order within each surname.

```kotlin
a.surname.compareTo(b.surname)
    .then { a.givenName.compareTo(b.givenName).reversed() }
```

Natural ordering must be total and transitive, with `Equal` exactly when the values are
equal under `==`. Equality still calls `equals`. Relational operators can test the signed
result against zero. An adapter for an integer comparator can return `result.toInt()`.
In the other direction, map by sign since a comparator may return any negative or positive
integer. The existing Boolean `sortWith` predicate can use `a.compareTo(b) == Ordering.Less`.

**Implementation requirements.** [Numeric enums](numeric-types.md) need signed backing types
and instance methods. The exhaustive `when` in `reversed` also requires a guarantee that only
the three declared values can inhabit `Ordering`. Today all bit patterns are valid. How to
express that guarantee while preserving existing open enums remains undecided. Casts and
truncation must respect it before the checker can omit the fallback.

The compiler currently requires `Int` from operator `compareTo`. Migrating it requires updating
operator checking and lowering (including chains), `String.compareTo` and callers that inspect
its integer result. Bootstrap the compiler support before using the new syntax in the compiler.

### Generic math

Put C#-style static operations on the constituent traits. `Summable<T>` can require addition and an
additive identity. A sum over empty input needs `T.zero()` with no receiver, resolved through the
dictionary or a direct call.

```kotlin
static fun zero(): T     // illustrative; the spelling is open
```

Whether particular numeric traits should permit structural conformance remains open.

## Open

- Whether variables of type `Printable`, heterogeneous `List<Printable>` collections, and `is` / `as`
  checks against implicit traits are allowed.
- The spelling of `override` markers and of static trait members (`static fun zero()`).
- Whether numeric traits permit structural conformance.
- The `Map` key and value bound (non-null keys and values): see [nullability.md](../language/nullability.md#generic-bounds-and-map-absence).
