# Inline fields: flat owned storage in classes

**Status: Phase 1 implemented (2026-12): dynamic trailing `private inline val` primitive arrays and the inline `String` (the legacy 2-field `String` is gone from the runtime and the verifier); the rest is design draft.** Relates to
[traits-and-composition.md](traits-and-composition.md) (replacing class inheritance with
traits + `private inline val`),
[object-model.md](object-model.md) (headers and identity),
[object-construction.md](object-construction.md) (constructor functions and object literals),
[memory.md](../internals/memory.md) (GC, layout, `byref`/`Span`), and
[roadmap.md](../roadmap.md#wave-2--toolchain--heap-hygiene) (Wave 2 #8: inline `String` bytes).

## 1. Motivation

Today `String` ([std/kit/core/String.kit](../../std/kit/core/String.kit)) is a 24-byte wrapper class holding a pointer to
a separate NUL-terminated `ImmutableArray<UByte>`:

- Every string is **two heap allocations** (at minimum `24 + 24 = 48` bytes for a 1–7 byte string).
- The GC traces `String -> bytes` on every collection, updates the pointer on moves, and runs a
  store barrier on construction.
- Every byte read chases `this->bytes->data[i]` with redundant bounds checks.
- The trailing NUL byte costs `+ 1` across `std/` and the runtime, yet no C interop path uses it
  zero-copy (natives copy into `std::string`, and with a moving GC and valid embedded `\0` in UTF-8,
  raw heap pointers cannot be passed directly to blocking C calls anyway).
- `StringObject::c_str()` is the last raw `load_ref` GC-barrier exception noted in
  [roadmap.md](../roadmap.md#wave-2--toolchain--heap-hygiene).

### Why `private inline val` instead of `class String : ImmutableArray<UByte>`

Making `String` inherit from `ImmutableArray<UByte>` shares `ArrayObject`'s layout (`+8 length`,
`+16 bytes[]`), which eliminates the indirection—but has three structural drawbacks:

1. **No extra fields.** Because `ArrayObject`'s elements start at fixed offset `+16`, subclasses
   cannot add fields (like a cached `hash: ULong` on `String`, or `rows`/`cols` on `Matrix`)
   without either breaking constant-offset `array.load` or forbidding fields permanently.
2. **API leakage.** Inheriting `ImmutableArray<UByte>` exposes `s[i]: UByte`, `s.size`, and
   `for (b in s)` on `String` directly, and creates a substitution mismatch if `String == String`
   checks content equality while `ImmutableArray` uses reference identity (or vice versa).
3. **Array subtype checks slow down.** Concrete `Array<T>` / `ImmutableArray<T>` would stop being
   leaf types for 1-instruction `is`/`as` checks.

**Composition via `inline val`** solves all three:

```kotlin
class String {
    private var cachedHash: ULong = 0uL          // optional normal field
    private inline val data: ImmutableArray<UByte>

    val length: Int get() = data.size
    fun byteAt(index: Int): UByte = data[index]
}
```

The class owns its flat payload directly in the same heap object, can freely declare normal fields
and extend `open` base classes, controls its public API, and requires zero special-casing of
`String` in the GC or JIT.

---

## 2. Scope: is `inline val` limited to arrays?

No. **`inline val` means *owned inline storage* (composition without heap indirection and without an
independent object header).** Looking across Kit's type system, there are four natural target
categories, split by whether their size is known at compile time:

| Target of `private inline val f: T` | Size known at compile time? | Count per class | Scope | Representative use cases |
|---|---|---|---|---|
| **1. Dynamic array** (`Array<T>`, `ImmutableArray<T>`) | No (variable tail) | At most **1** (at tail) | **Phase 1 (core)** | `String`, `Matrix`, `BitSet`, `Packet`, `FixedRingBuffer<T>`, `HashBucket<K, V>`, `RopeNode` |
| **2. Fixed-size array** (e.g. `InlineArray<N, T>` / `Array<T>(N)`) | Yes (`N * sizeof(T)`) | Any number | **Phase 3** | SSO / small-vector buffers, `Mat4` (`16 x Double`), `Sha256` (`32 x UByte`), `Ipv6` (`16 x UByte`) |
| **3. Fixed-size `final` class** (e.g. `ArrayList<T>`, `StringBuilder`, `HashMap<K, V>`) | Yes (fields only) | Any number | **Optional / deferred** (see `struct` note below) | Embedding owned mutable reference-semantic classes flat inside a parent |
| **4. Variable-sized `final` class** (a class with its own dynamic `inline` tail, e.g. `String`) | No (variable tail) | At most **1** (at tail) | **Optional / deferred** | Transitive tail-inlining, e.g. `class TaggedString(val tag: Int) { private inline val text: String }` |

### Focus: arrays vs `struct`s

With `struct` already providing flat fixed-size storage and `byref` methods—including zero-allocation
property delegates like `struct Lazy<T>`
([traits-and-composition.md §3](traits-and-composition.md#b-property-delegation-val-x-by-delegate))—**`private inline val`
in v1 stays focused on inline arrays** (Categories 1 and 2), where fixed-size `struct`s cannot
express variable-length tails like `String` or `Matrix`. Fixed-size `private inline val` classes
(Category 3) remain optional because `struct` (and eventually non-copyable `struct`) covers most
fixed-size owned helpers without needing dual `ref`/`byref` method compilation on `class`es.

- **Fixed-size `final` classes (Category 3) vs `struct`s:**
  Kit already stores `struct`s flat inside classes and arrays. Why would you ever write
  `private inline val items: ArrayList<Job>` or `private inline val stats: Stats` for a *class*?
  Because `struct` has **copy-by-value semantics**—making `ArrayList<T>`, `StringBuilder`, or
  `HashMap<K, V>` a `struct` is a classic footgun (`val b = a` shallow-copies `(buf, size)`, so
  appending to `b` desynchronizes `a.size`). Today a class that owns three `ArrayList`s allocates
  three extra 24-byte wrapper objects and chases a pointer into each one just to reach its backing
  array. Embedding a `final` class inline eliminates the wrapper allocation, its 8-byte header, the
  8-byte pointer field, and the GC edge—while keeping `ArrayList` a normal reference-semantic class
  everywhere else.
- **Fixed-size inline arrays (Category 2):**
  Unlike a dynamic trailing array, a compile-time-sized array has a fixed footprint, so a class or
  `struct` can have several of them (like Rust's `[T; N]` or C#'s `[InlineArray(N)]`). This enables
  flat numeric types (`Mat4`), cryptographic digests (`Sha256`), and small-buffer optimizations.
- **Nullable fixed-size inline class (`inline val x: Foo?`):**
  Naturally reuses `OptStructLayout` ([layout.h:41-44](../../src/runtime/layout.h#L41-L44))—embed
  `Foo`'s fields plus a 1-byte presence flag (in padding if available). Saves an allocation for
  optional owned sub-objects.
- **Value classes ([object-model.md §1](object-model.md#value-classes-identity-free)):**
  Value classes normally flatten only up to the hardware atomic width (8–16 bytes) to prevent
  tearing. An `inline val` field is immutable after construction, so it can safely flatten wider
  value classes without tearing.

### What cannot be `inline val`

- **`open` classes, `abstract` classes, interfaces, and closures (`fn<...>`):** their concrete
  instance size is unknown at the field's declaration site.
- **Self-referential / cyclic inline chains** (`A` inlines `B` inlines `A`): infinite size; rejected
  at layout time just like recursive structs ([layout.cpp:266](../../src/runtime/layout.cpp#L266)).
- **Mutable `inline var` bindings:** the embedded storage lives at a fixed offset and (for dynamic
  tails) fixed capacity inside the owner, so the binding cannot be pointed at a different object.
  (The *contents* of `inline val a: Array<T>` or `inline val c: MutableClass` remain mutable.)

---

## 3. Semantics and escape rules

Two rules govern every category of `inline val`:

> 1. **`inline val` is always `private` to the declaring class.** It is strictly private storage—it
>    never leaks to callers and never implicitly promotes fields or methods Go-style
>    ([traits-and-composition.md §4](traits-and-composition.md#4-private-inline-array-storage-private-inline-val)).
> 2. **An `inline val` field has no `Object` header of its own and no independent identity. It cannot
>    escape as a standalone `ref<T>` (or `Any`, or interface `ref<I>`).**

Kit's moving GC forbids interior pointers ([memory.md §3](../../docs/internals/memory.md#3-spans)):
every `ref<...>` must point to `+0` of a heap object. An inline field lives at a non-zero offset
inside its owner, so taking a `ref<T>` to it would corrupt GC marking, forwarding, and compaction.
Restricting `inline val` to `private` keeps these non-escaping rules completely encapsulated inside
the owning class: external callers never see a field they can read from but cannot pass around.

### Operations on an inline array (`inline val data: Array<T>` / `ImmutableArray<T>`)

All operations compile directly against `this` at compile-time offsets (`len_off`, `data_off`):

- `data.size` — 1 load (`[this + len_off]`)
- `data[i]` — bounds check against `[this + len_off]`, load `[this + data_off + i * stride]`
- `data[i] = v` (`Array<T>` only) — bounds check, store + card-table barrier on `this` if `T` has refs
- `for (x in data)` / `data.indices` — index loop over `0..<data.size`
- `data.asSpan()` / `data.asReadOnlySpan()` (with Design #4 `byref`/`Span`) — constructs
  `(base = this, offset = data_off, length = [this + len_off])`: **zero-copy and GC-safe**
- `data.toArray()` / `data.toImmutableArray()` — explicit copy when a standalone heap array is needed

Passing `data` directly where `Array<T>`, `ImmutableArray<T>`, `ReadOnlyArray<T>`, or `Any` is
expected is a compile error.

### Operations on an inline `final` class (`inline val stats: Stats`)

- **Field reads/writes** (`stats.count`, `stats.count = 0`) compile directly to offsets
  `stats_off + field_off` on `this` (with card-table barrier on `this` for ref stores).
- **Identity (`===` / `!==`)** is disallowed on `stats` (it has no independent heap object).
- **Method calls (`stats.increment()`)** require a `byref<Stats>` receiver—i.e., passing
  `(base = this, offset = stats_off)`—and **can only call methods that do not escape `this`** (no
  returning `this`, storing `this` in a heap field, upcasting `this` to `Any`/interface, or using
  `===` on `this`).
  - This is the exact same `scoped` escape rule already needed for `ref struct` / `byref` (Design #4
    in [roadmap.md](../roadmap.md#design-track)).
  - **Alternative to compare (see §8):** instead of calling methods on arbitrary `final` classes via
    dual `byref` receivers, Kit could introduce **non-copyable (move-only / unique) `struct`s** for
    owned inline helpers like `InlineArrayList` / `Stats`. A non-copyable `struct` already uses
    `byref` receivers everywhere and never has a `ref<T>` identity, avoiding dual-calling-convention
    complexity—at the cost of needing separate types rather than reusing `ArrayList<T>`.

---

## 4. Memory layout, MethodTable, and GC

### Object layout

```
Normal class (component_size == 0):
+0               u64 header_word (u32 mt_off, u32 flags)
+8 .. base_size  fixed fields (parent prefix, then own refs, then 8/4/2/1, aligned to 8)

Class with dynamic inline array (component_size > 0):
+0               u64 header_word (u32 mt_off, u32 flags)
+8 .. len_off-1  fixed fields (normal ClassLayout, including any fixed-size inline fields)
+len_off         u32 inline_length
+data_off        T elements[inline_length]   (data_off = align(len_off + 4, elem_align))
                 ... padded to align8(data_off + inline_length * component_size)
```

- **Fixed-size inline fields** (fixed-size inline arrays and fixed-size inline `final` classes) are
  purely layout-time flattening inside `compute_class_layout`: their fields (and `GcRun`s, shifted by
  `field_off`) merge into the owner's fixed prefix and `mt->ref_runs`. **The GC does not even know
  they exist.**
- **Dynamic trailing inline arrays** unify cleanly with `ArrayObject` in
  [object.h](../../src/runtime/object.h):
  - `MethodTable` already stores `base_size`, `component_size`, `element_kind`, and `ref_runs`.
  - Add `uint32_t inline_len_off = 0` (offset of `u32 inline_length`; `8` for `ArrayObject`,
    `len_off` for an inline-array class) and `MetaSpan<GcRun> inline_ref_runs` (per-element ref runs
    when `element_kind == TypeKind::Struct`; for plain `ArrayObject` this can reuse or unify with
    `ref_runs`).
  - **Unified object sizing** (`object_size` in [object.h:287](../../src/runtime/object.h#L287) and
    [scavenge.cpp:244](../../src/runtime/scavenge.cpp#L244)):
    ```cpp
    inline std::size_t object_size(const Object* o, const std::byte* mt_base) {
      const MethodTable* mt = o->mt(mt_base);
      if (mt->component_size == 0) return mt->base_size;
      const uint32_t len = o->load<uint32_t>(mt->inline_len_off);
      return align8(mt->base_size + std::size_t{mt->component_size} * len);
    }
    ```
    Notice that regular `Class` (`component_size == 0`), `Closure` (`component_size == 0`),
    `Array` (`base_size == 16`, `inline_len_off == 8`, `component_size == stride`), and inline-array
    `Class` (`base_size == data_off`, `inline_len_off == len_off`, `component_size == stride`) all
    share one sizing rule.
  - **GC scanning (`gc.h`):**
    1. Scan `mt->ref_runs` (fixed ref fields, if any).
    2. If `mt->component_size > 0`: scan `inline_length` elements starting at `o->bytes() + mt->base_size`
       when `element_kind == TypeKind::Ref` or `!mt->inline_ref_runs.empty()` (chunked by
       `kArrayChunk` in parallel work lists, identical to arrays today).
    3. `mt->has_refs()` is `!ref_runs.empty() || (component_size > 0 && (element_kind == Ref || !inline_ref_runs.empty()))`.
    4. For `String` (`UByte` elements, no ref fields), `has_refs() == false`: the GC never pushes
       `String` onto scan work lists and never runs card-table barriers on it.

### Example sizes for `String`

| Layout | Header + fixed fields | Empty string `""` | 4-byte `"test"` | 16-byte string |
|---|---|---|---|---|
| **Today** (`String` + `ImmutableArray<UByte>` + NUL) | 24 + 16 B (2 objects, 1 ref) | 48 B | 48 B | 64 B |
| **Inline `String`** (no extra fields: `len@8, data@12`) | 12 B (1 object, 0 refs) | 16 B | 16 B | 32 B |
| **Inline `String` + `cachedHash: ULong`** (`hash@8, len@16, data@20`) | 20 B (1 object, 0 refs) | 24 B | 24 B | 40 B |
| **Inline `String` + 32-bit flags/hash** (`len@8, flags@12, data@16`) | 16 B (1 object, 0 refs) | 16 B | 24 B | 32 B |

---

## 5. Construction

A dynamic trailing inline array's length must be known **before** allocating the object.

### With constructor functions + object literals ([object-construction.md](object-construction.md))

This is the cleanest fit—construction evaluates the length, allocates once, writes fixed fields, and
fills the inline array in place before the reference is ever exposed:

```kotlin
class String {
    private var cachedHash: ULong = 0uL
    private inline val data: ImmutableArray<UByte>

    internal constructor fun create(len: Int, init: (Int) -> UByte): String =
        String {
            cachedHash = 0uL,
            data = ImmutableArray(len, init)
        }
}
```

For bulk copies (`String.plus`, `String.substring`, `StringBuilder.toString`), a zero-closure
initializer avoids per-byte lambda overhead. The shipped `std/kit/core/String.kit` uses `copyOf`, `copyConcat`
and an inlined lambda fill, with no `Array<UByte>` working copy and no mutable `String` state:

```kotlin
internal constructor fun copyOf(src: ReadOnlyArray<UByte>, from: Int, len: Int): String =
    String { data = ImmutableArray<UByte>.copyOf(src, from, len) }   // one new.inline + bulk copy
```

### Interim path (before object literals land)

Under Kit's current constructors (`class C(args) { ... }`), if `C` has a dynamic `inline val` field:
- The inline field's initializer expression (e.g. `Array<Double>(rows * cols)` or
  `ImmutableArray<UByte>(n) { i -> ... }`) may reference only constructor parameters (not `this`).
- Lowering turns `C`'s constructor into a **factory function** `C::new(args): ref<C>` that evaluates
  the length, emits `new.inline C, len`, initializes fixed fields, runs the inline element
  initializer, all after every operand has been evaluated (there are no `init` bodies).
- Inside the constructor body (before `this` returns), writes to an `inline val data: ImmutableArray<T>`
  are permitted only via the initializer (preserving immutability after construction).

---

## 6. IR, JIT, and T2 optimizations

For dynamic inline arrays (Phase 1), only four IR operations are needed—modeled directly after
`field.load`/`field.store` and `array.*`:

```
%o = new.inline C, %len                  ; allocates align8(mt->base_size + stride * len), zeroed, stores len at inline_len_off
%n = field.array.len %o, C::data         ; loads u32 at [o + len_off]
%v = field.array.load.T %o, C::data, %i  ; bounds-checks %i < [o + len_off], loads [o + data_off + %i * stride]
     field.array.store.T %o, C::data, %i, %v ; bounds-checks, stores (+ write barrier on %o if ref/struct-with-refs)
```

And once `byref<T>` is exposed in `.kit` (Design #4):

```
%r = ref.field.elem %o, C::data, %i      ; bounds-checked byref<T>(base = %o, offset = data_off + %i * stride)
```

Why this is cheap in the JIT:
- `new.inline` reuses the exact inline eden bump-pointer sequence from `emit_array_new`
  ([src/jit/cpu/x64/heap.cpp:347](../../src/jit/cpu/x64/heap.cpp#L347)) with `mt->base_size` instead
  of `kArrayDataOffset` and `mt->inline_len_off` instead of `kOffArrayLength`.
- `field.array.len` / `field.array.load` / `field.array.store` reuse `array_elem` / `array_load` /
  `array_store` parameterized by `(len_off, data_off)` instead of hardcoded `(8, 16)`.
- T2's SSA passes ([ssa.cpp:520,871,937,1049](../../src/jit/ssa.cpp#L871)) treat `field.array.len`
  and `field.array.load` identically to `array.len` and `array.load`, giving loop-invariant length
  hoisting and bounds-check elimination on `String` and `Matrix` loops automatically.
- `Op::StringLen` (`string.len`) becomes redundant once `String` uses `field.array.len` (or can
  remain a short alias during transition).

---

## 7. `String` case study and bootstrap migration

With Phase 1 in place, [std/kit/core/String.kit](../../std/kit/core/String.kit) drops the trailing NUL and backing array:

```kotlin
class String {
    private inline val data: ImmutableArray<UByte>

    val length: Int get() = data.size

    fun byteAt(index: Int): UByte = data[index]

    fun contentEquals(other: String): Boolean {
        if (this === other) return true
        if (data.size != other.data.size) return false
        for (i in 0..<data.size) {
            if (data[i] != other.data[i]) return false
        }
        return true
    }
    // plus, substring, StringBuilder.toString, Conversions.stringOf, Any.shortName
    // allocate exact length (no `+ 1` NUL) directly into an inline String.
}
```

Runtime hooks that remain for `String`:
- `const.str` (`Heap::alloc_image_string`) and `Heap::alloc_string` allocate one inline `StringObject`
  using `string_mt->base_size` and `string_mt->inline_len_off` (no `HandleScope`, no inner
  `ArrayObject`, no store barrier, no trailing NUL).
- `kit.rt.stringFromBytes` validates UTF-8 and calls `Heap::alloc_string`.
- `std/kit/io/IO.kit` natives (`print`, `readFile`, `writeFile`, etc.) can later accept `ReadOnlySpan<UByte>`
  (or `String` directly) to drop the `s.toByteArray()` copy on every I/O call.

### Bootstrap rollout (zero broken builds)

**Done.** Because `cmake/build_kit.cmake` runs the newly built `kitrt` on the checked-in `bootstrap/kit.kimg`
(which had the old 2-field `String`), the migration took two clean commits:

1. **Commit 1 (add inline fields + migrate `std/kit/core/String.kit` + promote seed):**
   - Implement dynamic `inline val` array fields in `src/runtime/`, `src/ir/`, `src/jit/`,
     `compiler/`, and migrate `std/kit/core/String.kit` and `std/`.
   - Keep a small compatibility branch in `kitrt` keyed on `TypeTable`: if the loaded module's
     `class String` has 2 fields (`bytes`, `length`), `string_mt->component_size == 0` (legacy
     2-object layout); if it has an inline array field (`component_size == 1`), use the new inline
     layout.
   - Run `make kitc-next && make kitc-promote` so `bootstrap/kit.kimg` uses inline `String`.
2. **Commit 2 (cleanup, stage 1C):**
   - Removed the legacy 2-field `String` branch from `kitrt` (`string_is_inline`, the two-allocation paths in
     `Heap::alloc_string` / `alloc_image_string`, `StringObject::c_str()`), made the verifier accept only the
     inline `String`, and updated [memory.md](../internals/memory.md) and `tests/runtime/`.
     `Op::StringLen` stays as a one-load alias reading `string_mt->inline_len_off`.

---

## 8. Suggested phasing and open questions

### Phasing

1. **Phase 1 — Dynamic trailing `inline val` arrays (`Array<T>`, `ImmutableArray<T>`) + `String`:**
   Delivers the highest ROI immediately (eliminates `String` indirection and NUL termination, closes
   Roadmap Wave 2 #8, and gives `Matrix`, `BitSet`, `Packet`, `FixedRingBuffer` flat storage).
   Requires no `scoped` escape analysis or `byref` receiver specialization.
2. **Phase 2 — Zero-copy `asSpan()` / `asReadOnlySpan()` on inline arrays:**
   Lands alongside Design #4 (`byref` / `Span<T>` / `ReadOnlySpan<T>`), unlocking zero-copy I/O
   and slicing over `String` and user inline-array classes.
3. **Phase 3 — Fixed-size inline arrays (`T[N]` / `InlineArray<N, T>`) and owned inline helpers:**
   Settle fixed-size array syntax and decide between `inline val` on `final` classes (with
   `scoped byref` methods) vs non-copyable `struct`s.
4. **Phase 4 — Transitive variable-sized `inline val` classes** (e.g. `inline val text: String`):
   Small extension of Phase 1 once Phase 3's `byref` receiver rules exist.

### Open questions to settle before implementation

1. **Should `String` carry a cached hash field?**
   - **No extra fields** (`len@8, data@12`): 16 B for 0–4 byte strings, 24 B for 5–12 bytes. Smallest
     memory footprint, best when most strings are never hashed.
   - **32-bit hash/flags at `+12`** (`len@8, flags_or_hash@12, data@16`): 16 B for empty, 24 B for
     1–8 bytes, 8-byte aligned payload (nice for SWAR/SIMD), room for `isAscii` flag.
   - **`private var cachedHash: ULong = 0uL`** (`hash@8, len@16, data@20`): 24 B for 0–4 bytes,
     matches Kit's 64-bit `ULong` `hashCode()`, speeds up `HashMap<String, V>` lookups at the cost
     of +8 B on every string (note: safe-publication / racy 64-bit cache write is fine on x86-64
     since 64-bit aligned stores are atomic).
2. **Fixed-size owned components: `inline val x: FinalClass` vs non-copyable `struct`?**
   - `inline val x: FinalClass` lets you embed existing classes (`ArrayList`, `StringBuilder`,
     `HashMap`) without duplicating types, at the cost of compiling `byref` specializations and
     enforcing non-escaping `this` on called methods.
   - Non-copyable `struct`s keep `class` (always heap `ref`) and `struct` (always inline `byref`)
     cleanly separated, at the cost of having separate inline collection types.
3. **Syntax for fixed-size inline arrays (Phase 3):**
   e.g. `inline val buf: Array<UByte>(16)` vs a dedicated `InlineArray<UByte, 16>` / `UByte[16]`
   type (the latter also works naturally in `struct`s, function parameters, and locals).
4. **Array content equality (`Array<A> == Array<B>`):**
   Orthogonal to inline fields, worth settling with Design #3 (`Equatable`/`Hashable`): making `==`
   compare identity then elements (`===` for reference-only) is consistent across `String`,
   `ImmutableArray`, and `Array`, though `Hashable` should likely be implemented on `ImmutableArray`
   and `String` rather than mutable `Array` to avoid mutating map keys.
