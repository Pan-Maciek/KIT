# Construction: constructor functions, object literals, always-set storage

**Status:** the construction rules in §1 are implemented. §3 (the verifier rule, `lateinit` as an IR field
kind, fill-at-creation arrays) is an agreed design, not implemented
([roadmap.md](../roadmap.md#design-track)).
Related: [inline-fields.md](inline-fields.md), [objects.md](objects.md), [object-model.md](object-model.md),
the load checks in [ir.md](../internals/ir.md#nullability), and
[nullability.md](../language/nullability.md).

## 1. Construction rules

A classic constructor runs on an uninitialized object, so it can expose zero or null fields and let
`this` escape. Here nothing observes a partly built object. A `class` or `struct` is built in one of
two ways:

- **Compact primary constructor** (`class Point(val x: Int, val y: Int)`,
  `struct Vec2(var x: Double, var y: Double)`), concise sugar when no construction logic is needed.
- **Body fields + `constructor fun`s**, using private **object literals** to allocate and initialize
  all fields at once:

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

0. **Nothing observes a partly built object.** Every declaration initializes from values computed
   before allocation, with no `this`. There are no `init` blocks (`init { }` is a compile error). A
   field initializer is checked in the scope of a `constructor fun` body: it sees the constructor or
   trait parameters and the *earlier* fields of the declaration (as plain values bound to the registers
   that computed them), and top-level declarations. It cannot name `this`, a member (method, computed
   property, even an abstract one) or a lambda capturing one. A **primary constructor is pure sugar**
   for `constructor fun new(params): C = C { field = <initializer>, ... }`, lowered through the
   object-literal path (`FunSym.ctorLit`, built by `ConstructorChecker.buildCtorLiteral`). Code that
   needs `this` after construction runs in a `constructor fun`
   (`val c = C { ... }; register(c); return c`).
1. **Mutual exclusion.** If a `class` or `struct` declares any `constructor fun`, it **cannot** declare
   primary constructor parameters `(...)`. A `struct` with `constructor fun`s declares its fields as
   `val`/`var` in the body (supporting `@FieldOffset(n)` under `@StructLayout(LayoutKind.Explicit)`).
2. **Multiple and named constructor functions.**
   - A `class` or `struct` may declare any number of `constructor fun`s, with normal visibility
     (`public` default, `internal`, `private`) and standard overloading by name and parameter types.
   - `constructor fun new(...)` is the default constructor invoked by `Foo(...)` (also callable as
     `Foo.new(...)`).
   - Named constructor functions (`of`, `fromBytes`, ...) are called on the type name: `Value.of("")`,
     `Box<Int>.of(1)`.
   - `constructor fun`s have no `this` receiver.
   - Allowed return types for a `constructor fun` of `C<T...>`: `C`, `C?`, `E!C`, `!C`, `E!C?`, or `!C?`.
3. **Object literals (`C { ... }`).**
   - Syntax: `Person { name = n, age = a }`, shorthand `Person { name, age }`, generic `Box<Int> { value = 1 }`
     or inferred `Box { value = 1 }`. Fields are separated by commas or newlines. `{}` is allowed when all
     fields are defaulted or the type has no fields.
   - **Privacy:** object literals are allowed **only** inside a `constructor fun` of the same enclosing
     `class`/`struct`. Outside them, callers go through a constructor function, so invariants cannot be
     bypassed.
   - **Trailing lambdas:** inside a `constructor fun` of `C`, `C { ... }` and `C<...> { ... }` always parse
     as an object literal (`C({ ... })` invokes a constructor taking a trailing lambda). Elsewhere,
     `Name { ... }` remains a trailing-lambda call.
   - **Field completeness:** every stored field without a default initializer (including non-defaulted
     trait fields and `private inline val` array fields) is supplied exactly once. Fields with default
     initializers or `lateinit var` may be omitted; defaulted fields may be overridden. Computed
     (`get()`/`set()`) properties cannot be listed.
   - **Evaluation order:** trait arguments first (in written order), then the supplied field expressions
     (in written order), then the omitted default initializers: the traits' fields first (a trait's own
     supertypes first), then the class's own in declaration order. Only after every value is computed,
     and no validation or argument expression can fail, does allocation occur (`new` / `new.inline`),
     followed by the field stores, each field once. A primary constructor follows the same order (its
     parameters are the first locals). An immortal class (`object`, `enum class`) stores into its
     preallocated instance in the same order.
4. **Traits.**
   - A trait is initialized **only through its parameter list**. Its parameters and field initializers
     are a pure function from the arguments to its fields, evaluated before allocation. A field
     initializer may validate by calling a top-level function that uses `require`. A trait has no
     `init` block and no `constructor fun`.
   - **Trait arguments in a literal.** A class with `constructor fun`s passes the arguments of its
     parameterized traits as an entry beside the fields: `Person { Named(raw), age = 3 }` (generic traits
     as in the supertype list, `Box<T>(x)`). Each parameterized, non-delegated trait is given exactly once,
     checked against the trait's parameters. Listing the arguments in the supertype list of such a class
     is an error (`a class with constructor functions passes the parameters of trait 'T' in its object
     literals`). `class P(raw: String) : Named(raw)` desugars to exactly that literal.
   - The fields of a parameterized trait cannot be set directly in a literal (error: the field belongs to
     trait 'T', which takes parameters). A trait without parameters works as before: its stored fields with
     initializers are defaults, and those without are set in the literal.
   - Delegated traits (`: T by field`) work normally when `field` is initialized in the literal.
5. **Inline arrays in object literals.**
   - A `private inline val data: Array<T>` or `ImmutableArray<T>` field may omit its initializer on the
     declaration and be supplied in the literal by one of:
     - `Array<T>(n) { i -> ... }` / `ImmutableArray<T>(n) { i -> ... }`: the lambda is inlined as a loop,
       with no closure.
     - `ImmutableArray<T>.copyOf(src, from, len)` and `ImmutableArray<T>.copyConcat(a, b)`: bulk copies with
       one allocation (used by `std/kit/core/String.kit`).
   - `Array<T>(n)` with no initializer is **rejected for non-null reference `T`, singletons included**,
     because its slots start null. Such arrays must be filled at creation (§3.3). `ImmutableArray<T>(n)`
     follows the same rule. The rejection is not enforced yet (§3.5, step 2).
   - Primitives, ref-free structs and `T?` keep `Array<T>(n)` with no initializer, because zero is a real
     value for them.

## 2. Open: cycles

If every field is set at once, two objects that point at each other through non-null `val` fields cannot
be built directly. Options, in order of preference:

1. A mutable collection behind a `val` (`val children = ArrayList<TreeNode>()`).
2. A nullable or `lateinit` back-pointer. The agreed direction is a write-once `lateinit val` (§3.2), and
   later a phase-2 form whose initializers see `this`.
3. Later, if needed: a recursive literal group (like OCaml's `let rec`).

**Conflict with rule 0.** The phase-2 sketch `lateinit val wallet = Wallet(this)` puts `this` in a field
initializer, which rule 0 forbids. The choice is undecided:

- (a) Allow `this` in initializers that run after the literal's stores, before the reference escapes.
  This relaxes rule 0 to "nothing observes a partly built object".
- (b) Keep rule 0. The back-reference is stored by a `constructor fun` after the literal, which is how the
  compiler wires its collaborators today (`lateinit var` plus an assignment such as `b.x = X(b)` in
  `BodyChecker`, `Lower`, `Sema` and `Parser`).

## 3. Next: always-set storage (agreed, not implemented)

### 3.1 Goal

Make every non-null reference slot (a field, an array element) **set from the moment anyone can reach
it**. The "may be unset" state then lives in exactly two declared places: `lateinit` fields and `T?`. A tier
can drop the null check on a load of a plain non-null field or element and treat it as a fact, and a `val`
loaded once is the same value forever.

Today every load into a non-null destination is checked (`uninitialized non-null value in '...'`). The
constructor-escape reason is gone, because an object literal computes every value, allocates, and stores
every field before anyone holds the reference. What remains is arrays (§3.3) and `lateinit`, which lowers
today to a nullable field with a check on every read (`isLateinit` in `compiler/sema/Symbols.kit`).

Already holds: objects and enums run their field initializers once, lazily, with a ready flag that traps
re-entry (`cyclic initialization of 'C'`). Top-level globals have the same trap. Every non-null,
non-`lateinit` field of a class built by kitc is stored by its literal before the reference is used.
"Const after initialization" is shallow (a `val` can point at a mutable object). It is a sema rule: the
verifier does not check readonly stores, so a hand-built module can break it.

### 3.2 Verifier construction rule, and `lateinit` as an IR field kind

**Verifier rule.** After `%o = new C`, `%o` may only be the target of `field.store`s until every non-null
reference field of `C` that is not `lateinit` has been stored. Only then may `%o` be read, passed, stored
or returned. No safepoint may come between the `new` and the last of those stores. kitc's literal lowering
already has this shape (all values are computed before `new`), so the check is local and linear. It is much
smaller than the readonly proof the verifier used to carry (removed; the verifier keeps memory-safety checks
only). With it, a load of a plain non-null field needs no check. `default` must not be stored into a non-null
field.

**`lateinit` as an IR field kind.** Today `lateinit var x: T` is a nullable field that a tier cannot tell
apart from any other `T?`. It becomes a field kind with verifier-enforced rules:

- **Monotonic (`lateinit var`).** The field goes from unset to set and never back: no null or `default`
  store. Once a load has seen it set, later checks of the same field on the same object can be dropped,
  across calls and loops. The value may still change.
- **Write-once (`lateinit val`).** Written only by an init store that traps if the field is already set.
  Reading it before that traps, as today. A read either traps or returns the field's one value, so a tier
  may CSE the load and keep it across calls, which it cannot do for any `var`. The store is allowed wherever
  the setter is visible (`internal`, `private set` limit who can write), so it covers fields wired after
  construction: `Expr.type` set by the checker, or a bottom-up tree's `parent` set by the parent's constructor
  function (a second parent traps).

| Shape of back-reference | Declaration |
|---|---|
| Parent pointer, tree built top-down | plain `val parent: Node?` (the parent exists first) |
| Wired once after construction | `lateinit val` |
| Genuinely mutable link (doubly linked list) | `var next: Node? = null` |
| Owner creates a part that points back | `lateinit val` set in the constructor function; later the phase-2 form |

**Phase 2.** `lateinit val wallet = Wallet(this)` (see §2 for the open conflict with rule 0). Initializers would
run right after the literal's stores, in declaration order, with `this` in scope. Only other `lateinit` fields
can be seen unset. This is sugar for a write-once store after the literal. It would replace the
`lateinit var` + assignment pattern in the compiler.

### 3.3 Arrays

Arrays are the remaining source of unset non-null slots. `allocArray<T>(n)` (the form of `Array<T>(n)` in std)
of a non-null reference type starts null-filled. The std collections clear slots with `defaultValue<T>()`
(`List`, `Deque`, `Set`, `Map`), which puts null into non-null storage. A type-generic default value is not
offered for non-null reference types: there is no safe value of an arbitrary class type without calling its
constructor, and a cleared slot would return a placeholder instead of trapping. Zero stays a real value only
for primitives, ref-free structs and `T?`.

- **Fill at creation.** For a non-null reference element type, an array is made only by constructor functions
  that set every slot before the array is visible to the program: `Array(n) { i -> ... }` (inlined loop, no
  closure; the lambda gets only an index and cannot reach the array, so it is safe for any element type),
  `Array.fill(n, v)`, `Array.copyOf(src, from, len)`, `Array.concat(a, b)`, `Array.resize(src, newLen, fill)`
  (the growth step of a collection), and `Array.of(a, b, c)`. The implemented forms today are
  `ImmutableArray<T>.copyOf` and `copyConcat`; the rest are planned. They write each slot once and run as
  bulk fill or copy, which is cheaper than zeroing and then writing. A callback that receives the whole
  partly built buffer (`String.Create` style) is not offered for reference elements. `Array<T>(n)` stays for
  primitives, ref-free structs and `T?`.
- **Collections store `Array<T?>`.** `List`, `Deque`, `Set` and `Map` keep `T?` slots and check on read
  (`items[i]!!`). Clearing stores a real null, and `defaultValue<T>()` leaves the collections. This is the
  check that every non-null array load pays today. (`Result`'s failure value is a separate use of
  `defaultValue<T>()` and is not covered here.)
- **Later, if profiles show those checks:** a runtime `Buffer<T>` with a capacity and an initialized length,
  where only `[0, len)` is readable. The bounds check against `len` then also proves the slot is set, and the
  GC scans only the prefix.

### 3.4 Zeroing: kept now, removable later

Allocation keeps zeroing memory. Once §3.2 and §3.3 hold, a slot that no code can read before it is written
needs no prior value, so zeroing could be dropped for verified construction. Conditions for that step:

- **The GC must see the object.** Plain objects are safe because of §3.2: no safepoint between `new` and the
  last reference store. An array filled by a lambda can reach a GC mid-fill, and the collector moves objects,
  so a "skip this object" header flag is not enough (references already stored would not be updated). Fill
  runs in index order, so the last slot is written last. While a "filling" header bit is set, slot `n-1` holds
  the filled count, the GC scans `[0, count)`, and the size still comes from the real length. Writing the last
  element clears the bit.
- **`lateinit` slots** are stored null explicitly by the allocation (the unset marker).
- **Padding** is zeroed when the type allows bytewise access (struct equality or hashing, `asRef`, native
  buffer copies), so stale bytes never leak.
- **Threads (when they exist).** No reference is shared before construction ends, but on a weakly ordered CPU
  another thread can see the published pointer before the field stores. With zeroed memory it reads null and
  traps. With stale memory it could read a dangling pointer. Construction then ends with a store-store barrier
  (`dmb ishst` on aarch64), as Java does for `final` fields. The reader's dependent load needs none.

### 3.5 Order

1. Verifier construction rule (§3.2); drop the null check on plain non-null field loads.
2. Array constructor functions; reject `Array<T>(n)` for non-null reference `T`; std collections on `Array<T?>`,
   with no `defaultValue` in collections (§3.3).
3. `lateinit` field kind: monotonic `var`, write-once `val` (§3.2).
4. Phase-2 `lateinit val` initializers, once §2 is decided; migrate the compiler's back-references.
5. Later: non-zeroed allocation with the filling-array encoding (§3.4), `Buffer<T>` (§3.3), and the publication
   barrier once there are threads.
