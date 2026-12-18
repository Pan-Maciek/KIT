# Object model: headers and identity

**Status: compact header & identity decided (2026-12-14) and implemented (§5 steps 1 and 2). Value classes and weak references remain design drafts.** Design #1 in
[roadmap.md](../roadmap.md#design-track). Constructor functions and object literals are in
[object-construction.md](object-construction.md) (Design #2). Related: the header layout as
implemented is in [memory.md](../internals/memory.md) §2.

## 1. Identity

Identity has four separable parts:

| Part | Meaning | Cost with a moving GC |
|---|---|---|
| a. Sharing | one instance, many references; writes are visible through all of them | free |
| b. `===` | reference comparison | free (pointer compare; the GC updates every reference) |
| c. Identity hash | hashing "this object" | needs storage, because addresses change |
| d. Non-copyability | the compiler must keep one location | blocks copying, flattening and deduplication |

The GC needs an object's layout (`mt`), not its identity. Identity is observable only through
mutation combined with sharing, `===`, identity hashing, and weak references.

### Weak identity (proposed default for classes)

All objects get a + b (and therefore d), but **no identity hash**. This is Go's model, minus
Go's stable addresses (Go's heap doesn't move, so it hashes pointers directly).

Advantages:

- Familiar semantics: mutable shared graphs, cycles, `===`, observers and caches all work.
- Enables an 8-byte header with no hash machinery (§3).
- **Deterministic hashing.** No identity hashes means hash map iteration order is the same on
  every run. That stabilizes `self_host_bootstrap` and `tests/expected/vm` by construction.
- Hashing is always explicit, so `equals` and `hashCode` stay consistent. There's no
  accidental identity-hash key.
- Only code that needs identity hashing pays for it.
- Everything else (value classes, hash-on-move, identity maps) can be added later without
  breaking code. A universal identity hash, once shipped, can't be removed.

Issues and limitations:

1. **No layout freedom.** Since `===` works on every object, identity is still observable:
   the compiler can't copy, flatten or deduplicate. If a constructor function returns a cached
   instance, callers can see it through `===`, so caching versus allocating becomes part of
   the class's API contract. Layout freedom needs value classes (below).
2. **Objects you don't own can't be hashed by identity.** That affects generic serializers
   that preserve sharing and cycles, deep copy, visited sets, heap tools, and weak maps
   attached to foreign objects. Fallback, provided by the runtime rather than stored in each
   object: a **GC-aware `IdentityMap`** (hashes by address, rehashed after GCs that move its
   keys), or **hash-on-move** (Lilliput: hash by address until the object first moves, then
   the GC appends the old address as a hidden field; costs 2 flag bits).
3. **Remove `equals` and `hashCode` from `Any` (decided).** Move both to `Equatable` and
   `Hashable : Equatable` interfaces (the Rust/Swift model) once generic constraints land
   (Design #3). `===` / `!==` remains built-in on all classes. This avoids silent
   reference-equality bugs, prevents unrelated-type comparisons through `Any`, and avoids
   boxing struct arguments to `Any`. To unblock the compact header before Design #3, drop
   `identityHash` / `hash.ref` first and give object-keyed classes (e.g. `VarSym` in
   `compiler/lowering/Lower.kit`) explicit `id` / `hashCode()` implementations.
4. Default `toString()` no longer prints `Node@1b6d3586` (no identity hash).

### Value classes (identity-free)

| Kind | Identity | Mutable | Representation |
|---|---|---|---|
| `struct` (exists) | no | yes, copy semantics | always inline |
| value class (new) | no (no `===`) | no (`val` only) | compiler's choice |
| class | weak (a + b) | yes | heap |

Removing identity only *permits* copying, flattening, deduplication and scalarization. It
doesn't force a flat layout: by default a value-class instance can be an ordinary heap object
behind a reference. `==` is structural. With no `===`, constructor-function caching is
invisible. Mark value classes with an explicit keyword rather than inferring them from "no
`var` fields": inferring would make adding one `var` silently change `===` and the memory
layout.

Flattening and headers: a flattened element of a final type doesn't need its own header,
because the container's `mt` describes the layout (as for structs today). Example:
1M `Point(val x: Int, val y: Int)` costs 8 (reference) + 16 (8-byte header + 8 data) = 24
bytes per element as objects, or 8 bytes flattened. Interface-typed *slots* have a fixed
size, so a value of unknown size in such a slot is stored through a reference. That's
because of the slot size, not identity. The `mt` carries the size, and the object needs no
hash. (Swift's inline existential containers are an optional alternative.)

## 2. Weak references

These need no identity hash. A weak-reference object's `mt` marks it as weak, and the GC
doesn't trace through its referent slot. After a scavenge, the GC clears the slot if the
referent wasn't copied and updates it if it was; a full GC checks the mark bitmap. Weak
*maps* (ephemerons) keyed by objects need a hash, so they use the `IdentityMap` or
hash-on-move fallback. Go for comparison: `weak.Pointer[T]` (1.24) is an indirection cell
shared per object that the GC clears; `unique.Make` (1.23) builds interning on top of it;
`runtime.AddCleanup` replaced most finalizers.

## 3. Compact object headers (decided: 8-byte header, implemented)

The header used to be 16 bytes: `MethodTable* mt` (8), `u32 flags` (4), `u32 hash` (4). With
identity hash dropped (§1), no monitors, no finalizers, and external mark bitmaps, the header
shrank to **8 bytes** (keeping 8-byte object alignment and 8-byte minimum object size):

```
+0  u32 mt_off  byte offset of MethodTable from mt_base (8-byte aligned; bit 0 is always 0)
+4  u32 flags   GC v2 young-gen age (bits 8..11); spare bits (kObjectInImage removed — unused)
```

Together `+0..+7` form a single `uint64_t header_word` (on little-endian x86-64/ARM64,
`mt_off` is the low 32 bits and `flags` is the high 32 bits).

### MethodTable arena & decoding

- **Contiguous `MethodTable` arena:** `TypeTable` allocates all `MethodTable`s (8-byte aligned)
  from a single `Reservation` (e.g. 64–256 MB virtual, pages committed lazily). A 32-bit byte
  offset covers up to 4 GiB of metadata, addresses are stable for the lifetime of `TypeTable`,
  and prebaked `mmap`-able images ([image.md §3](../internals/image.md#3-future-an-mmap-able-image))
  can map their metadata section directly at `mt_base` with lazy generic instantiations
  bump-allocated after it.
- **POD `MethodTable` with arena offsets:** no `std::vector` / `std::string` fields, and no
  pointers into the arena: superclass, element, vtable-id and interface tables are 32-bit
  offsets from `mt_base`, and arrays and the name are `MetaSpan<T> { u32 off; u32 count; }`
  (offset `0` = null / empty). So `MethodTable` is standard-layout, trivially destructible and
  independent of where the arena is mapped. Only the lazily-grown `gvm_ids` cache remains
  dynamic on the side, and is the table's one raw pointer. (The arena's *contents* still hold
  outward pointers: `RefType*`s in `type_args` and the `FnBody*` dispatch caches. Prebaking
  has to deal with those.)
- **Always decode via `mt_base + mt_off`:** portable across ASAN, PIE/ASLR, and macOS ARM64
  (no `MAP_32BIT` / low-4GB assumptions). `Heap` and `JitContext` carry `mt_base`; `MethodTable`
  caches its own `mt_off`.
  - Exact type tests (`is Final`), guarded devirtualization, `new`, and `array.freeze` do not
    need `mt_base` at all: they operate directly on `dword [obj]` with a 32-bit immediate
    (`cmp/mov dword [obj], imm32`).
  - Virtual/interface/GVM dispatch and supertype walks decode `mt = mt_base + mt_off` (one
    `add`).
- **Reserved filler offsets:** drop the `.bss` globals `kFillerWordMt` / `kFillerMt`. Reserve
  constant offsets `0` (invalid), `kFillerWordOff = 8` (8-byte filler), and `kFillerOff = 16`
  (≥16-byte filler, byte size stored as `u64` at `+8`), and start real `MethodTable` allocations
  at offset `24`. `is_filler(o)` checks `o->mt_off() <= kFillerOff` without `mt_base`.

### GC & object layout impact

- **GC v2 Parallel Scavenge forwarding:** `scavenge.cpp` loads and CASes the full 64-bit
  `header_word` at `+0`. Because `mt_off` is 8-byte aligned, bit 0 is always `0` on live
  objects and `1` on forwarded objects (`to | kForwardedBit`), unchanged from today. `memcpy`
  copies only payload bytes (`+8 .. size`), and `dst->header_word` is written in one 64-bit
  store with the incremented age in the high 32 bits.
- **ZGC compatibility:** ZGC uses colored pointers, per-region live bitmaps, off-heap
  forwarding tables, and per-region age—it needs no header bits beyond `mt_off`.
- **Object sizes:**
  - `kObjectHeaderSize`: `16 → 8`
  - `kArrayDataOffset`: `24 → 16` (`+0 header(8), +8 u32 length, +12 u32 pad, +16 data[]`)
  - `kClosureDataOffset`: `24 → 16` (`+0 header(8), +8 u32 body_id, +12 u32 num_captures, +16 captures[]`)
  - A class with one reference field shrinks from 24 to 16 bytes. Lilliput (JEP 450) reported
    roughly 10–20% less live heap.

### Future option: 4-byte header

Staying at 8 bytes for now keeps object alignment simple and avoids adding a survivor-age
side-table in GC v2. If we want to shrink further later (e.g. once ZGC tracks age per region,
so `flags` becomes completely empty), a 4-byte pure-`mt_off` header with 8-byte object alignment
drops `Array` / inline `String` / `Closure` overhead to 8 bytes (`+0 mt_off, +4 length/body_id,
+8 data`) and packs ≤4B primitive fields into `+4..+7`, while GC v2 64-bit CAS forwarding over
`+0..+7` still works without a heap size limit.

This is independent of the other sections and has the biggest memory payoff.

## 4. Tearing: prevent by default

A value wider than the hardware's atomic width, stored inline in a location another thread
can read, can be observed half old and half new. That breaks invariants the constructor
checked (for example, `Range` with `start <= end`).

- Values behind references never tear: pointer stores are atomic and fields are immutable.
- Flatten into shared heap locations (fields, arrays) only within the atomic width: 8 bytes,
  or 16 with ARMv8.4 LSE2 or x86 `CMPXCHG16B`. Locals, stack slots and scalarized values
  are exempt. An explicit opt-out (for example `@NonAtomic`) covers numeric arrays.
- Safe publication: a store-store barrier after the literal's stores, before the reference
  escapes (needed on ARM). Constructor literals make the barrier's place obvious.
- It can't happen today: green threads run N:1 and are preempted only at safepoint polls. It
  starts to matter with the planned M:N scheduler.

## 5. Suggested order

1. Drop `identityHash` / `hash.ref` (migrate object-keyed maps in `compiler/` and update
   `std/kit/core/Any.kit`; move `equals`/`hashCode` to `Equatable`/`Hashable` with Design #3) (§1).
   *Done:* until then `Any.hashCode` traps unless overridden, and enum entries hash by `ordinal`.
2. 8-byte compact header: `MethodTable` arena + `MetaSpan`, reserved filler offsets,
   `mt_base + mt_off` decoding, 8B `Object` header (§3). *Done.*
3. Weak references (§2).
4. Value classes, initially heap-allocated, then flattened under the atomic-width rule (§4).
   Construction details live in [object-construction.md](object-construction.md).

## Review notes (2026-12-13)

Points that needed correction during the discussion:

- Cycles: the problem is the back-pointer, not nullable list elements
  ([object-construction.md](object-construction.md) §3).
- Weak identity: constructor-function caching *is* observable through `===`, so it's part of
  the API contract (§1, issue 1).
- Flattening is blocked by `===` (`arr[0] === arr[0]`), not by headers. Flattened elements of
  a final type don't need headers (§1).
- Serializers over arbitrary objects need a runtime `IdentityMap` or hash-on-move (§1,
  issue 2).
