# Inline fields: flat owned storage in classes

**Status:** Phase 1 shipped (dynamic trailing `private inline val` arrays, and the inline `String`); Phases 2-4 open.
Related: [traits-and-composition.md](traits-and-composition.md) (`private inline val` replaces class inheritance),
[object-model.md](object-model.md) (headers and identity), [construction.md](construction.md) (constructor functions
and object literals), [memory.md](../internals/memory.md) (layout, GC, `byref`/`Span`),
[ir.md](../internals/ir.md#inline-array-fields), and [roadmap.md](../roadmap.md#wave-4--blocked).

## 1. What shipped (Phase 1)

- A class may declare one trailing `private inline val data: Array<T>` or `ImmutableArray<T>` with a primitive
  element type. Its elements are stored in the object itself. The inline array has no header and no identity of
  its own.
- The length is fixed when the object is allocated. It is supplied by a constructor function or an object literal
  ([construction.md §1](construction.md#1-construction-rules), rule 5).
- The inline `String` ([std/kit/core/String.kit](../../std/kit/core/String.kit)) is the first user. It is one heap
  object with its bytes inline and no trailing NUL, so the GC has no edge to follow.
- Layout, sizing and GC scanning: [memory.md §2](../internals/memory.md#2-heap-object-layout).

---

## 2. Scope: what `inline val` can hold

`inline val` means **owned inline storage**: composition without heap indirection and without an independent
object header. Target categories, split by whether their size is known at compile time:

| Target of `private inline val f: T` | Size known at compile time? | Count per class | Phase | Representative uses |
|---|---|---|---|---|
| **1. Dynamic array** (`Array<T>`, `ImmutableArray<T>`) | No (variable tail) | At most **1** (at tail) | 1 (shipped) | `String`, `Matrix`, `BitSet`, `Packet`, `FixedRingBuffer<T>`, `HashBucket<K, V>`, `RopeNode` |
| **2. Fixed-size array** (`InlineArray<N, T>` / `Array<T>(N)`) | Yes (`N * sizeof(T)`) | Any number | 3 | SSO and small-vector buffers, `Mat4`, `Sha256`, `Ipv6` |
| **3. Fixed-size `final` class** (`ArrayList<T>`, `StringBuilder`, `HashMap<K, V>`) | Yes (fields only) | Any number | Optional / deferred | Embedding owned mutable reference-semantic classes flat in a parent |
| **4. Variable-sized `final` class** (a class with its own dynamic inline tail, such as `String`) | No (variable tail) | At most **1** (at tail) | 4 | `TaggedString(tag)` with `private inline val text: String` |

Notes:

- **Why a class, not a `struct`, for category 3.** `struct` has copy semantics. Making `ArrayList<T>` a struct
  would let `val b = a` share state wrongly (appending to `b` desynchronizes `a.size`). Embedding a `final` class
  inline removes the wrapper object, its header, its pointer field, and its GC edge, and the class stays a normal
  reference type everywhere else.
- **Nullable inline class** (`inline val x: Foo?`) would reuse the optional struct layout: `Foo`'s fields plus a
  presence flag.
- **Value classes** ([object-model.md §1](object-model.md#value-classes-identity-free)) normally flatten only up to
  the atomic width, to prevent tearing. An `inline val` is immutable after construction, so it can flatten a wider
  value class safely.

### What cannot be `inline val`

- **Traits, interfaces and closures (`fn<...>`):** the concrete instance size is unknown at the declaration site.
- **Cyclic inline chains** (`A` inlines `B` inlines `A`): infinite size, rejected at layout time as for recursive
  structs.
- **Mutable `inline var`:** the storage sits at a fixed offset, so the binding cannot point at a different object.
  The contents of `inline val a: Array<T>` remain mutable.

---

## 3. Semantics and escape rules

Two rules govern every category:

> 1. **`inline val` is always `private` to the declaring class.** It never leaks to callers and never promotes
>    fields or methods Go-style ([traits-and-composition.md §4](traits-and-composition.md#4-private-inline-array-storage-private-inline-val)).
> 2. **An `inline val` has no object header of its own and no independent identity. It cannot escape as a
>    standalone `ref<T>`, `Any`, or interface `ref<I>`.**

Kit's moving GC forbids interior pointers ([memory.md §3](../internals/memory.md#3-spans)): every `ref` points at
`+0` of a heap object, and an inline field sits at a non-zero offset inside its owner. Keeping inline storage
private confines these rules to the owning class.

### Operations on an inline array

All operations compile against `this` at compile-time offsets:

- `data.size`: one load of the fixed length field.
- `data[i]`: bounds check against the length, then a load at `data_off + i * stride`.
- `data[i] = v` (`Array<T>` only): bounds check, then a store.
- `for (x in data)` and `data.indices`: index loop over `0..<data.size`.
- `data.toArray()` / `data.toImmutableArray()`: explicit copy when a standalone heap array is needed.
- Passing `data` where `Array<T>`, `ImmutableArray<T>`, `ReadOnlyArray<T>` or `Any` is expected is a compile error.
- `data.asSpan()` / `data.asReadOnlySpan()`: zero-copy views, Phase 2.

### Operations on an inline `final` class (Phase 3)

- Field reads and writes compile to offsets from `this`.
- `===` is disallowed, because the value has no independent object.
- Method calls need a `byref<Stats>` receiver built from `(base = this, offset = stats_off)`. Such methods cannot
  let `this` escape (no returning `this`, no storing it, no upcasting, no `===`). This is the same `scoped` escape
  rule as `ref struct` and `byref` (Design #4 in [roadmap.md](../roadmap.md#design-track)). The alternative is a
  non-copyable `struct` (§6, question 2).

---

## 4. Phases 2-4

1. **Phase 2: zero-copy span views.** `asSpan()` and `asReadOnlySpan()` on inline arrays, landing with Design #4
   (`byref`, `Span<T>`, `ReadOnlySpan<T>`). This unlocks zero-copy I/O and slicing over `String` and user
   inline-array classes.
2. **Phase 3: fixed-size inline arrays and owned inline helpers.** Settle the fixed-size array syntax (§6,
   question 3) and choose between `inline val` on `final` classes (with `scoped byref` methods) and non-copyable
   `struct`s (§6, question 2). Fixed-size fields would be merged into the owner's fixed prefix at layout time, so
   the GC would not see them.
3. **Phase 4: transitive variable-sized `inline val` classes** (for example `inline val text: String`). A small
   extension of Phase 1 once Phase 3's `byref` receiver rules exist.

---

## 5. Open questions

1. **Should `String` carry a cached hash?** Three layouts were considered:
   - No extra field (`len@8, data@12`): 16 B for 0-4 byte strings and 24 B for 5-12. The smallest footprint; best
     when most strings are never hashed. This is the shipped layout.
   - A 32-bit flags or hash word (`len@8, flags@12, data@16`): 16 B when empty, 24 B for 1-8 bytes, an 8-byte-aligned
     payload (good for SWAR and SIMD), and room for an ASCII flag.
   - A `private var cachedHash: ULong` (`hash@8, len@16, data@20`): 24 B for 0-4 bytes. It matches the 64-bit
     `hashCode()` and speeds up `HashMap<String, V>`, at +8 B per string. A racy 64-bit cache write is safe on
     x86-64, where aligned 64-bit stores are atomic.
2. **Fixed-size owned components: `inline val x: FinalClass` or non-copyable `struct`?**
   - `inline val` on a class embeds existing classes (`ArrayList`, `StringBuilder`, `HashMap`) without duplicating
     types, at the cost of `byref` specializations and enforcing non-escaping `this`.
   - Non-copyable `struct`s keep `class` (always heap) and `struct` (always inline) cleanly separated, at the cost of
     separate inline collection types.
3. **Syntax for fixed-size arrays (Phase 3).** `inline val buf: Array<UByte>(16)`, or a dedicated `InlineArray<UByte, 16>`
   / `UByte[16]` type, which also works in structs, parameters and locals.
4. **Array content equality (`Array<A> == Array<B>`).** Orthogonal to inline fields, but to be settled with
   `Equatable` and `Hashable` ([object-model.md §1](object-model.md#1-identity), decided, not started). Comparing
   identity and then elements (`===` for reference-only) is consistent across `String`, `ImmutableArray` and `Array`.
   `Hashable` should likely go on `ImmutableArray` and `String` rather than on mutable `Array`, so that map keys
   cannot change.
