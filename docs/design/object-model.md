# Object model: headers and identity

**Status: design discussion (2026-12), nothing implemented.** Design #1 in
[roadmap.md](../roadmap.md#design-track). Constructor functions and object literals are in
[object-construction.md](object-construction.md) (Design #2). This records ideas and
trade-offs, not decisions, except where it cites existing ones (no finalizers, weak references
allowed: [design.md](design.md) §6). Related: the header layout in
[memory.md](../internals/memory.md) §2.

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
3. **`Any.hashCode()` loses its default** (`std/Any.k`: `identityHash(this)`). Choose between:
   no `hashCode` on `Any` with maps requiring `K : Hashable` (Rust/Swift model), or a default
   that is a compile error or trap unless overridden. Existing object-keyed maps have to
   migrate, for example `HashMap<VarSym, String>` in `compiler/lowering/Lower.k`. Classes opt
   in with an explicit id, for example `class VarSym : Identity` or a `val id` field.
   `equals` can stay `===` by default.
4. Default `toString()` can no longer print `Node@1b6d3586`.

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

## 3. 8-byte header

Today the header is 16 bytes: `MethodTable* mt` (8), `u32 flags` (4), `u32 hash` (4).
Proposal:

```
+0  u32 mt      compressed MethodTable reference (closed world; << 3 gives 32 GB of metadata)
+4  u32 flags   in-image, age, mark, spare (hash-state bits only if hash-on-move is adopted)
```

- Decoding: reserve the metadata region at a fixed low address, so the value is the address
  (a zero-extending 32-bit load, which is free). Otherwise it costs one `add base`.
- GC forwarding: overwrite the whole 8-byte word with `new_address | 1`. A worker reads the
  header first, CASes the forwarding word in, then copies using the header it read, which
  keeps the age.
- Arrays keep a separate length field after the header.
- An object with one reference field shrinks from 24 to 16 bytes. Lilliput (JEP 450)
  reported roughly 10–20% less live heap.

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

1. 8-byte header (§3).
2. Drop the identity hash; opt-in identity; decide `Any.hashCode` and `Hashable` (§1).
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
