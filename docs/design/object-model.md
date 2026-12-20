# Object model: headers and identity

**Status:** weak identity and the 8-byte header are implemented. `Equals<T>`/`Hashable` is designed
in [equality.md](equality.md) (not implemented).
Value classes and weak references are design drafts ([roadmap.md](../roadmap.md#design-track)).
Related: [construction.md](construction.md) (constructor functions and object literals), and the header
and GC layout in [memory.md](../internals/memory.md).

## 1. Identity

Identity has four separable parts:

| Part | Meaning | Cost with a moving GC |
|---|---|---|
| a. Sharing | one instance, many references; writes are visible through all of them | free |
| b. `===` | reference comparison | free (pointer compare; the GC updates every reference) |
| c. Identity hash | hashing "this object" | needs storage, because addresses change |
| d. Non-copyability | the compiler must keep one location | blocks copying, flattening and deduplication |

The GC needs an object's layout (`mt`), not its identity. Identity is observable only through mutation combined
with sharing, `===`, identity hashing and weak references.

### Weak identity (the default for classes)

All objects have a and b (and therefore d), but **no identity hash**. This is Go's model, minus Go's stable
addresses: Go's heap does not move, so it can hash pointers directly.

Advantages:

- Familiar semantics: mutable shared graphs, cycles, `===`, observers and caches all work.
- An 8-byte header with no hash machinery (§3).
- **Deterministic hashing.** Hash map iteration order is the same on every run, which keeps
  `self_host_bootstrap` and `tests/expected/vm` stable by construction.
- Hashing is always explicit, so `equals` and `hashCode` stay consistent.
- Only code that needs identity hashing pays for it.
- Value classes, hash-on-move and identity maps can be added later without breaking code. A universal identity
  hash, once shipped, could not be removed.

Limits:

1. **No layout freedom.** Since `===` works on every object, the compiler cannot copy, flatten or deduplicate. A
   constructor function that returns a cached instance makes the caching visible through `===`, so caching is part
   of the class's API contract. Layout freedom needs value classes (below).
2. **Objects you do not own cannot be hashed by identity.** This affects generic serializers that preserve sharing
   and cycles, deep copy, visited sets, heap tools, and weak maps on foreign objects. The fallbacks are provided by the
   runtime, not stored in each object: a GC-aware `IdentityMap` (hashes by address, rehashed after moving GCs), or
   **hash-on-move** (Lilliput: hash by address until the object first moves, then the GC appends the old address as
   a hidden field; costs 2 flag bits).
3. **`equals` and `hashCode` move off `Any` (designed, not started).** They go to `Equals<T>` and
   `Hashable` (matching `Comparable<T>`; see [equality.md](equality.md)), once generic constraints
   and `where` bounds land ([constraints.md](constraints.md), not started).
   `===` and `!==` stay built into all classes. This avoids silent reference-equality bugs, unrelated-type
   comparisons through `Any`, and boxing struct arguments to `Any`. Until then `Any.hashCode` traps unless
   overridden, and object-keyed classes supply their own keys.
4. Default `toString()` has no identity-hash form.

### Value classes (identity-free)

| Kind | Identity | Mutable | Representation |
|---|---|---|---|
| `struct` (exists) | no | yes, copy semantics | always inline |
| value class (new) | no (no `===`) | no (`val` only) | compiler's choice |
| class | weak (a + b) | yes | heap |

Removing identity only *permits* copying, flattening, deduplication and scalarization. It does not force a flat
layout: by default a value-class instance can be an ordinary heap object behind a reference. `==` is structural.
With no `===`, constructor-function caching is invisible. Value classes are marked with an explicit keyword, not
inferred from "no `var` fields": inference would make adding one `var` silently change `===` and the memory layout.

A flattened element of a final type needs no header of its own, because the container's `mt` describes the layout
(as for structs). For example, 1M `Point(val x: Int, val y: Int)` costs 24 bytes per element as objects (an 8-byte
reference plus 16 bytes of header and data) and 8 bytes flattened. An interface-typed slot has a fixed size, so a
value of unknown size in such a slot is stored through a reference. That is because of the slot size, not identity.
Swift's inline existential containers are an optional alternative.

---

## 2. Weak references (design draft)

Weak references need no identity hash. A weak-reference object's `mt` marks it as weak, and the GC does not trace
through its referent slot. After a scavenge, the GC clears the slot if the referent was not copied, and updates it if
it was. A full GC checks the mark bitmap. Weak *maps* (ephemerons) keyed by objects need a hash, so they use the
`IdentityMap` or hash-on-move fallback. Go for comparison: `weak.Pointer[T]` (1.24) is an indirection cell per
object that the GC clears, `unique.Make` (1.23) builds interning on top of it, and `runtime.AddCleanup` replaced most
finalizers.

---

## 3. Compact object header

The header is 8 bytes: `u32 mt_off` (the offset of the `MethodTable` from the arena base) and `u32 flags` (the GC v2
young-generation age). It is 8 bytes because identity hashes, monitors and finalizers are gone, and mark bitmaps live
outside the object. The `MethodTable` arena, the `mt_base + mt_off` decoding rule, the filler offsets and the GC
forwarding use are in [memory.md](../internals/memory.md#2-heap-object-layout) and [object.h](../../src/runtime/object.h).

A 4-byte header (a pure `mt_off` with 8-byte object alignment) would cut the overhead of arrays, inline strings and
closures to 8 bytes. It needs ZGC to track age per region, so that `flags` is empty. It is independent of the rest of
this document and has the largest memory payoff. It is not planned.

---

## 4. Tearing: prevent by default

A value wider than the hardware's atomic width, stored inline in a location another thread can read, can be observed
half old and half new. That breaks invariants the constructor checked (for example, `Range` with `start <= end`).

- Values behind references never tear: pointer stores are atomic and fields are immutable.
- Flatten into shared heap locations (fields, arrays) only within the atomic width: 8 bytes, or 16 with ARMv8.4 LSE2
  or x86 `CMPXCHG16B`. Locals, stack slots and scalarized values are exempt. An explicit opt-out (for example
  `@NonAtomic`) covers numeric arrays.
- Safe publication: a store-store barrier after the literal's stores, before the reference escapes (needed on ARM).
  Constructor literals make the barrier's place obvious.
- No threads exist yet, so this cannot happen today. It starts to matter with the planned M:N scheduler.

---

## 5. Remaining order

1. Move `equals` and `hashCode` to `Equals<T>` and `Hashable` once generic constraints exist
   (§1, issue 3; [equality.md](equality.md)). Designed, not started.
2. Weak references (§2).
3. Value classes, initially heap-allocated, then flattened under the atomic-width rule (§4). Construction details are
   in [construction.md](construction.md).
