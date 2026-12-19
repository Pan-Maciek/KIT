# Initialization: always-set non-null storage, lateinit in the IR, array constructors

**Status: agreed design, not implemented.** Follows the no-`this` construction model of
[object-construction.md](object-construction.md). Related: the load checks in
[ir.md](../internals/ir.md#nullability), immortal classes in [objects.md](objects.md#43-lazy-initialization-protocol),
and the readonly proof item (#15) in [jit-improvements.md](../internals/jit-improvements.md).

## 1. Goal

Make every non-null reference slot (a field, an array element) **set from the moment anyone can
reach it**, and keep the "may be unset" state in exactly two declared places: `lateinit` fields and
`T?`. Then a tier can drop the null check on a load of a plain non-null field or element and treat it
as a fact, and a `val` loaded once is the same value forever.

Today every load into a non-null destination is checked (`uninitialized non-null value in '...'`),
for two reasons the IR spec gives: a new object's fields and a new array's elements start out null,
and a constructor could let `this` escape before every field was stored. The second reason is gone at
the source level: an object literal computes every value, allocates, then stores every field before
anyone holds the reference, and there are no `init` blocks (the parser recognizes `init {` only to
report it). What remains is listed below.

## 2. What already holds

- **Objects and enums.** Field initializers run once, lazily; the ready flag
  (uninitialized / running / ready) traps re-entry with `cyclic initialization of 'C'`, also when the
  initializer reaches the singleton through a top-level function. Once ready, an object's `val`s are
  fixed.
- **Top-level globals.** Lazy, with the same trap (`'g' is used before its initializer ... has set it`).
- **Class instances built by kitc.** Every non-null, non-lateinit field is stored by the literal before
  the reference is used.

"Const after initialization" is shallow (a `val` can point at a mutable object) and is a sema rule
today: the verifier does not check readonly stores, so hand-written `.kir` can break it.

## 3. Verifier construction rule

To let a tier rely on it, the IR itself must guarantee that plain fields are set. Rule: after
`%o = new C`, `%o` may only be the target of `field.store`s until every non-null reference field of
`C` that is not `lateinit` has been stored; only then may `%o` be read, passed, stored or returned,
and no safepoint may come between the `new` and the last of those stores. kitc's literal lowering
already has this shape (all values are computed before `new`), so the check is local and linear. It
is a much smaller form of the removed `checkConstruction` proof.

With it, a load of a plain non-null field needs no check. `default` must not be stored into a
non-null field (see §5), and immortal classes are covered by the ready flag.

## 4. `lateinit` as an IR field kind

Today `lateinit var x: T` lowers to a nullable field and a check on every read (`Types.kit`,
`isLateinit`), which a tier cannot tell apart from any other `T?`. It becomes a field kind with
verifier-enforced rules:

- **Monotonic (`lateinit var`).** The field goes from unset to set and never back: no null or
  `default` store. Once a load has seen it set, later checks of the same field on the same object
  can be dropped, across calls and loops; the value may still change.
- **Write-once (`lateinit val`).** Written only by an init store that traps if the field is already
  set; reading it before that traps as today. A read either traps or returns the field's one value,
  so a tier may CSE the load and keep it across calls, which it cannot do for any `var`. The store
  is allowed wherever the setter is visible (`internal`, `private set` limit who can write), so it
  covers fields wired after construction: `Expr.type` set by the checker, a bottom-up tree's
  `parent` set by the parent's constructor fun (a second parent traps).

Usage, by shape of back-reference:

| Shape | Declaration |
|---|---|
| Parent pointer, tree built top-down | plain `val parent: Node?` (the parent exists first) |
| Wired once after construction | `lateinit val` |
| Genuinely mutable link (doubly linked list) | `var next: Node? = null` |
| Owner creates a part that points back | `lateinit val` set in the constructor fun, later the phase-2 form |

**Later: phase 2.** `lateinit val wallet = Wallet(this)`: initializers that run right after the
literal's stores, in declaration order, with `this` in scope; only other `lateinit` fields can be
seen unset. This is sugar for a write-once store after the literal and needs nothing more from the
IR, only sema rules for where `this` is allowed. It is deliberately left for after the field kind; it
would replace the `lateinit var` + `b.x = X(b)` collaborator pattern in the compiler
(`BodyChecker`, `Lower`, `Sema`, `Parser`).

## 5. Arrays

Arrays are the remaining source of unset non-null slots: `Array<T>(n)` of a non-null reference
type starts null-filled, and std collections clear slots with `defaultValue<T>()` (`List`, `Deque`,
`Set`, `Map`), putting null into non-null storage.

A type-generic `default` value is rejected: there is no safe value of an arbitrary non-null class
type without calling its constructor, and reading a cleared slot would return a placeholder instead
of trapping. Zero stays a real value where it is one: primitives, ref-free structs, and `T?`.

- **Fill at creation.** For a non-null reference element type, an array is made only through
  constructor functions that set every slot before the array exists for the program:
  `Array(n) { i -> ... }` (inlined loop, no closure; the lambda gets only an index and cannot reach
  the array, so it is safe for any element type), `Array.fill(n, v)`, `Array.copyOf(src, from, len)`,
  `Array.concat(a, b)`, `Array.resize(src, newLen, fill)` (the growth step of a collection), and
  `Array.of(a, b, c)`. They write each slot once and run as bulk fill/copy, so they cost less than
  zeroing and then writing. A callback that receives the whole partly built buffer (`String.Create`
  style) is not offered for reference elements. `Array<T>(n)` stays for primitives, ref-free structs
  and `T?`.
- **Collections store `Array<T?>`.** `List`, `Deque`, `Set` and `Map` keep `T?` slots and check on
  read (`items[i]!!`); clearing stores a real null and `defaultValue<T>()` leaves the collections.
  That is about the check every non-null array load pays today. (`Result`'s failure value is a
  separate use of `defaultValue` and is not covered here.)
- **Later, if profiles show those checks:** a runtime `Buffer<T>` primitive with a capacity and an
  initialized length, where only `[0, len)` is readable, so the bounds check against `len` also
  proves the slot is set, and the GC scans only the prefix.

## 6. Zeroing: kept now, removable later

Allocation keeps zeroing memory. Once §3–§5 hold, a slot no code can read before it is written
needs no prior value, so zeroing could be dropped for verified construction. The conditions, recorded
for that step:

- **The GC sees the object even when the program cannot.** Plain objects are safe because of §3: no
  safepoint between `new` and the last reference store. An array filled by a lambda can reach a GC
  mid-fill, and the collector moves objects, so a "skip this object" header flag is not enough
  (references already stored would not be updated). The fill runs in index order, so the last slot is
  written last: while a "filling" header bit is set, slot `n-1` holds the filled count, the GC scans
  `[0, count)`, and the size still comes from the real length. Writing the last element clears the
  bit.
- **`lateinit` slots** are stored null explicitly by the allocation (the unset marker).
- **Padding** is zeroed when the type allows bytewise access (struct equality or hashing, `asRef`,
  native buffer copies), so stale bytes never leak.
- **Threads (when they exist).** No reference is shared before construction ends, but on a weakly
  ordered CPU another thread can see the published pointer before the field stores. With zeroed memory
  it reads null and traps; with stale memory it could read a dangling pointer. Construction then ends
  with a store-store barrier (`dmb ishst` on aarch64), as Java does for `final` fields; the reader's
  dependent load needs none.

## 7. Order

1. Verifier construction rule (§3); drop the null check on plain non-null field loads.
2. Array constructor functions; reject `Array<T>(n)` for non-null reference `T`; std collections on
   `Array<T?>`, no `defaultValue` in collections (§5).
3. `lateinit` field kind: monotonic `var`, write-once `val` (§4).
4. Phase-2 `lateinit val` initializers; migrate the compiler's back-references.
5. Someday: non-zeroed allocation with the filling-array encoding (§6), `Buffer<T>` (§5), the
   publication barrier once there are threads.
