# Equality, hashing and array `==`

**Status:** design draft (2026-12-20). Supersedes the `Equatable` spelling in
[object-model.md](object-model.md#1-identity). Depends on generic constraints
([constraints.md](constraints.md)) and unboxed struct traits ([structs.md](structs.md#5-reified-generics-and-constrained-calls)).

## Goals

- Remove `equals` and `hashCode` from `Any` so unrelated comparisons and unhashable map keys fail at
  compile time rather than returning `false` or trapping.
- Match Kit's existing `Comparable<T>` convention without requiring `Self` types.
- Keep `==` ergonomics strong for everyday code, generic containers, nullability, and arrays.
- Eliminate compiler-only equality helpers (`stringEquals` is already gone; `anyEquals` goes once
  `Any.equals` is removed).

## 1. Core traits

```kotlin
package kit.core

/// Structural equality against values of `T`.
///
/// The `==` operator handles identity (`===`) and `null` itself, so `equals`
/// is only called with two non-null, non-identical values.
trait Equals<T> {
    /// Whether this value equals `other`.
    operator fun equals(other: T): Boolean
}

/// A deterministic 64-bit hash consistent with `==`:
/// if `a == b`, then `a.hashCode() == b.hashCode()`.
trait Hashable {
    /// The hash code matching `==`.
    fun hashCode(): ULong
}

/// Natural order, refining `Equals<T>`.
///
/// The default `equals` matches `compareTo(other) == Ordering.Equal` as required by
/// the `Comparable` contract. Types with a cheaper equality check (such as `String`'s
/// length check) override `equals`.
trait Comparable<T> : Equals<T> {
    operator fun compareTo(other: T): Ordering
    override operator fun equals(other: T): Boolean = compareTo(other) == Ordering.Equal
}

// Named constraints (docs/design/constraints.md) keep generic bounds short:
constraint HashKey<T> = NonNull & Equals<T> & Hashable
// (Also consider `constraint OrderedHashKey<T> = NonNull & Comparable<T> & Hashable`.)
```

### Why `Equals<T>` instead of `Equatable`

- Kit already chose a parameterized nominal trait for ordering ([Ordering.kit](../../std/kit/core/Ordering.kit)):
  `trait Comparable<T> { operator fun compareTo(other: T): Ordering }`. `Equals<T>` is symmetric with it
  and needs no `Self` type.
- **Cross-type equality** works naturally when explicitly declared: `JsonValue : Equals<JsonValue>`,
  `Array<T> : Equals<ReadOnlyArray<T>>`, or a future `String : Equals<StringView>`.
- **Separate `Hashable`:** types that only need `==` do not have to write a dummy `hashCode()`, and
  hash collections require `HashKey<T>` (`NonNull & Equals<T> & Hashable`) so unhashable keys are
  rejected at compile time.
- **One equality trait (no `PartialEq` / `Eq` split):** simpler to learn and use than Rust's pair.
  See §6 for the open question on `Double` and `NaN`.
- **Nominal, not implicit:** matching [constraints.md](constraints.md), a class explicitly opts into
  value equality rather than accidentally changing `==` by declaring a method named `equals`.
- **`Comparable<T>` extends `Equals<T>`:** [constraints.md](constraints.md#natural-ordering) already
  requires `compareTo(other) == Ordering.Equal` iff `this == other`. Having `Comparable<T>` extend
  `Equals<T>` with a default `equals` enforces consistency by default, lets generic functions bound
  on `<T : Comparable<T>>` use both `<`/`>` and `==`/`!=` without an extra bound, and still lets
  types like `String` override `equals` for fast paths (length check). It depends on separating
  `Hashable` from `Equals<T>`, so `Comparable`-only types (like `FmtImport`) are not forced to
  implement `hashCode()`.
- **One `Comparable<T>` per type hierarchy:** implementing two different `Comparable<A>` /
  `Comparable<B>` instantiations on the same type is disallowed (it invites ambiguous operators,
  transitivity bugs, and duplicate `Equals` inheritance). If a type ever needs to compare against a
  borrowed view (like a future `StringView`), prefer a single common comparison target or explicit
  helper rather than multiple `Comparable` conformances.

## 2. Semantics of `==`, `!=`, `===` and `!==`

| Operator | Works on | Meaning |
|---|---|---|
| `===`, `!==` | All reference types (classes, traits, arrays, functions) | Pointer identity. Rejected on primitives, structs, and tuples. |
| `==`, `!=` | Types with `Equals<U>` (and `null` checks on any `T?`) | Null-safe, identity-short-circuited structural equality. |

Rules for `a == b`:

1. **`null` is handled automatically by `==`.**
   - `null == null` is `true`.
   - `x == null` and `null == x` compile for **any** nullable type `T?`, even when `T` does not
     implement `Equals<T>`.
   - `Equals<T>.equals` only ever receives non-null values, so implementations never write null guards.
2. **Identity short-circuit on references:** when comparing references with `Equals<T>`, lowering
   checks `a === b` first and returns `true` before calling `a.equals(b)`.
3. **Compile-time resolution:** `a == b` (with `a: A`, `b: B`, neither `null`) compiles iff `A`
   implements `Equals<U>` and `B` is assignable to `U`.
   - No implicit symmetry: if `A : Equals<B>`, `b == a` compiles only if `B : Equals<A>` or both
     share a common `Equals<Super>`.
   - Unrelated types (`user == order`) and `Any == Any` are compile errors.
   - A class without `Equals<T>` gives a direct diagnostic pointing to `===` or `Equals<Self>`.
4. **Optional lifting:** if `T : Equals<T>`, then `T?` supports `==` against `T?`, `T`, and `null`.
   If `T : Hashable`, then `T?` is `Hashable` (with `null` hashing to a fixed sentinel, e.g. `0uL`).
5. **`when` value arms** use the exact same `==` rule (`is` and `null` arms always work).
6. **Cross-type `Equals` and `Hashable`:** `HashKey<T>` requires same-type `Equals<T>` plus
   `Hashable`. Cross-type `Equals<B>` never makes `A` and `B` interchangeable as map keys.

## 3. Arrays

| Type | `===` / `!==` | `==` / `!=` | `Hashable` |
|---|---|---|---|
| `Array<T>` | Always | When `T : Equals<T>` | **No** (mutable) |
| `ImmutableArray<T>` | Always | When `T : Equals<T>` | When `T : Hashable` |
| `ReadOnlyArray<T>` | Always | When `T : Equals<T>` | **No** (may alias a mutable `Array<T>`) |

- All three array types conform to `Equals<ReadOnlyArray<T>>` when `T : Equals<T>`. Because
  `Array<T>` and `ImmutableArray<T>` are assignable to `ReadOnlyArray<T>`, both same-kind and
  cross-kind comparisons (`Array<Int> == ImmutableArray<Int>`, `Array<Int> == ReadOnlyArray<Int>`)
  compile in either operand order — matching Rust's `Vec<T> == &[T]` while avoiding the JVM `Array`
  reference-equality footgun.
- Equality checks `a === b` first, then `a.size == b.size`, then element-by-element `a[i] == b[i]`.
- Only `ImmutableArray<T>` is `Hashable`, matching [inline-fields.md](inline-fields.md), so mutable
  arrays cannot silently corrupt `HashMap` or `HashSet` entries after insertion.
- `String` is backed by an inline `ImmutableArray<UByte>` and implements `Equals<String>` and
  `Hashable`.

## 4. Ergonomics

1. **Named constraints (one bound name per concept):**
   Combine `NonNull`, `Equals<T>`, and `Hashable` into reusable constraints like
   `constraint HashKey<T> = NonNull & Equals<T> & Hashable` and
   `constraint OrderedHashKey<T> = NonNull & Comparable<T> & Hashable`, so library and application
   code never repeats multi-trait bounds.

2. **Implied bounds from type signatures (avoid Rust's bound repetition):**
   In Rust, functions that take `HashMap<K, V>` have to repeat `K: Eq + Hash`. In Kit, a generic
   type parameter bound on a class/trait (`class HashMap<K : HashKey<K>, V>`) is already guaranteed
   wherever `HashMap<K, V>` is valid, so methods inside `HashMap` — and functions taking
   `HashMap<K, V>` — should **infer** `K : HashKey<K>` instead of forcing callers and library
   authors to repeat it.

3. **Keep collection type parameters unbounded; constrain methods with `where`:**
   You must be able to store identity-only objects in `ArrayList<Node>` or `Array<Callback>`.
   Putting `Equals<T>` on `List<T>` itself would break that. Instead, support conditional bounds
   inside the existing class/trait body (keeping all members in one place, no separate `extension`
   blocks needed):

   ```kotlin
   // Illustrative syntax — `where` bounds are not implemented yet.
   trait List<T> {
       fun size(): Int
       operator fun get(index: Int): T

       // Single-method form when only one member needs the bound:
       //   fun indexOf(element: T): Int where T : Equals<T>
       // Grouped block when several members share the bound:
       where (T : Equals<T>) {
           fun indexOf(element: T): Int { ... }
           operator fun contains(element: T): Boolean = indexOf(element) >= 0
           operator fun equals(other: List<T>): Boolean { ... }
       }
   }

   class ArrayList<T> : MutableList<T>,
       Equals<List<T>> where T : Equals<T>,
       Hashable where T : Hashable { ... }
   ```

4. **Automatic derivation only for value aggregates (not plain classes):**
   - Primitives, numeric enums, enum classes, tuples, and structs (when all fields conform) get
     `Equals` and `Hashable` automatically.
   - Plain classes do **not** get automatic derivation — that belongs to `data class` / `value class`
     later ([object-model.md](object-model.md)).

5. **Simple hashing helpers:**
   - `hashOf<T : Hashable>(value: T): ULong` becomes a regular generic function (no special-case
     compiler builtin beyond primitive/array/tuple hashing).
   - Provide a small combining helper (or keep `Fnv1a64`) so user `hashCode()` implementations do
     not repeat ad-hoc `* 31uL` arithmetic.

6. **Clear diagnostics:**
   - `a == b` on a class without `Equals` suggests `===` or implementing `Equals<ClassName>`.
   - `HashMap<K, V>` with an unhashable `K` points directly to the missing `Equals<K>` / `Hashable`
     conformance at the type argument site.

## 5. Rollout plan

1. **Language prerequisites:**
   - Generic constraints and named `constraint`s ([constraints.md](constraints.md)).
   - `where` clauses for conditional methods and conditional trait conformance.
   - Trait conformance for primitives, arrays, tuples, and unboxed structs
     ([structs.md](structs.md#5-reified-generics-and-constrained-calls)).
2. **Core traits & compiler cleanup:**
   - Add `trait Equals<T>`, `trait Hashable`, and `constraint HashKey<T>` to `kit.core`.
   - Implement them for primitives, `String`, `Ordering` / enums, tuples, structs (derived), and
     arrays (`Equals<ReadOnlyArray<T>>` on all three; `Hashable` on `ImmutableArray<T>` only).
   - Lift `Equals<T>` and `Hashable` automatically over `T?`.
   - Replace `SemaOverrides.resolveEquality`'s forced `equals` + `hashCode` pair with normal trait
     checking, keeping the generated `===` and null short-circuit in lowering.
   - Update `Comparable<T>` to extend `Equals<T>` with the default `equals` implementation.
   - Remove `equals` and `hashCode` from `Any` and retire `anyEquals`.
3. **Apply to existing collections:**
   - `HashMap<K : HashKey<K>, V>`, `HashSet<T : HashKey<T>>`, `Counter<T : HashKey<T>>`.
   - `List<T>` / `ArrayList<T>`: keep `T` unbounded; bound `indexOf`, `contains`, `equals` on
     `T : Equals<T>` and `hashCode` on `T : Hashable`.
   - `Map<K, V>`, `Set<T>`: conditional `Equals` / `Hashable` (and `containsValue` on `V : Equals<V>`).
   - `Result<T, E>`: conditional `Equals<Result<T, E>>` / `Hashable` on `T` and `E`.
   - `JsonValue : Equals<JsonValue>, Hashable` and `Style : Equals<Style>, Hashable`.
   - Migrate compiler collections and promote a new bootstrap seed if needed.

## 6. Settled and open questions

- **Plain classes do not derive `Equals` / `Hashable`:** automatic derivation is deferred to
  `data class` / `value class`.
- **Single `Comparable<T>` per type hierarchy:** disallow multiple `Comparable<A>` / `Comparable<B>`
  implementations on one type.
- **Dispatch:** concrete classes are final and call `equals` directly (static call); only trait-typed
  receivers (`I : Equals<I>`) use `call.iface`, and generic `<T : Equals<T>>` dispatches through the
  generic dictionary / `call.t`, matching the rest of Kit.
- **Deferred — `Double` equality and `NaN`:** today `Double.equals` and `Double.compareTo` use
  same-value semantics (`NaN == NaN`, `-0.0 == +0.0`), while raw `Double == Double` uses IEEE-754
  (`NaN != NaN`). Decide later whether raw `Double == Double` stays separate from `Equals<Double>`.
- **Open — conditional syntax details:** finalize exact spelling for inline `where T : Bound` vs
  grouped `where (T : Bound) { ... }` blocks inside class/trait bodies (and whether multiple
  `Equals<T>` conformances are allowed on one type, e.g. `Equals<Self>` plus `Equals<StringView>`).
- **Open — `HashKey<T>` vs `Hashable` requiring `Equals`:** confirm whether `HashKey<T>` stays a
  named constraint combining `NonNull & Equals<T> & Hashable` (allowing `Hashable` alone) or whether
  a single bound name is preferred across stdlib.
- **Open — `Map<K, V>` non-null bound:** `HashKey<K>` makes `K` non-null; value nullability stays
  governed by [nullability.md](../language/nullability.md).
