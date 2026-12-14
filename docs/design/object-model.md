# Object model: construction, identity, headers

**Status: design discussion (2026-12), nothing implemented.** This records ideas and trade-offs,
not decisions, except where it cites existing ones (no finalizers, weak references allowed:
[design.md](design.md) §6). Related: the readonly-field TODO in
[ir.md](../internals/ir.md#readonly-fields) and the header layout in
[memory.md](../internals/memory.md) §2.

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
- Failable construction: return `T?` or `Result<T, E>`.
- Returning existing instances (interning, caches, singletons) or a subtype.

Rules this needs:

- **The literal is private to the class** (or the file or module), otherwise invariants can
  be bypassed. Plain records may opt into a public literal.
- The `constructor` keyword mainly exists to constrain the return type (`T`, a subtype, `T?`,
  `Result<T, _>`), to let `Person(...)` resolve to a default constructor function, and to
  serve as a generic `T : new()`-style constraint (a static interface member).
- A primary constructor `class P(val x: Int)` could become sugar for a generated
  `constructor fun new(x) = P{x}`.
- Deserialization and reflection need a policy: either go through a constructor function or
  use an explicitly unsafe allocation.

### Open: inheritance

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

### Open: cycles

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

## 2. Identity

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
- Enables an 8-byte header with no hash machinery (§4).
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

## 3. Weak references

These need no identity hash. A weak-reference object's `mt` marks it as weak, and the GC
doesn't trace through its referent slot. After a scavenge, the GC clears the slot if the
referent wasn't copied and updates it if it was; a full GC checks the mark bitmap. Weak
*maps* (ephemerons) keyed by objects need a hash, so they use the `IdentityMap` or
hash-on-move fallback. Go for comparison: `weak.Pointer[T]` (1.24) is an indirection cell
shared per object that the GC clears; `unique.Make` (1.23) builds interning on top of it;
`runtime.AddCleanup` replaced most finalizers.

## 4. 8-byte header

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

## 5. Tearing: prevent by default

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

## 6. Suggested order

1. 8-byte header (§4).
2. Drop the identity hash; opt-in identity; decide `Any.hashCode` and `Hashable` (§2).
3. Weak references (§3).
4. Constructor functions and literals for closed classes (§1). This resolves the readonly
   TODO for most code.
5. Value classes, initially heap-allocated.
6. Flattening as an optimization, under the atomic-width rule (§5).
7. Inheritance base parts and cycles (§1, open).

## Review notes (2026-12-13)

Points that needed correction during the discussion:

- Cycles: the problem is the back-pointer, not nullable list elements (§1).
- Weak identity: constructor-function caching *is* observable through `===`, so it's part of
  the API contract (§2, issue 1).
- Flattening is blocked by `===` (`arr[0] === arr[0]`), not by headers. Flattened elements of
  a final type don't need headers (§2).
- Serializers over arbitrary objects need a runtime `IdentityMap` or hash-on-move (§2,
  issue 2).
