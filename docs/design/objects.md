# Singleton objects (`object`), immortal enums, and enum flattening

**Status:** phases O1 (IR, image, verifier, runtime, JIT) and O2 (the language) are implemented. Enum storage
flattening (§4) is an open idea ([roadmap.md](../roadmap.md)).
Related: [construction.md](construction.md), [errors.md](errors.md), [traits-and-composition.md](traits-and-composition.md),
[ir.md](../internals/ir.md), [jit.md](../internals/jit.md), [memory.md](../internals/memory.md).

## 1. Core decision and what shipped

`object`, `error object` and `enum class` are one IR concept: a closed class with a fixed count `N` of immortal
instances, `class C immortal N [init F]`.

- `object Foo` and `error object NotFound`: `N = 1`.
- `enum class Op`: `N >= 1` contiguous instances, plus an immortal `ImmutableArray<Op>` for `Op.entries`.

An immortal class is still a `class` in the IR, so traits, `call.iface`, `is`/`as` and `Any` work unchanged.
Fixed cardinality gives three properties:

1. Instance addresses are permanent and never move, so the JIT embeds `&Foo` as a constant, `x is Foo` is a
   pointer compare, and no global-table load is needed.
2. `new` is forbidden on immortal classes, so every `ref<C>` is `null` or an immortal pointer. The GC never
   moves or forwards such a reference.
3. An `N`-instance class carries only `log2(N)` bits per reference, which allows compact enum storage (§4).

**O1 (IR and runtime).** `immortal` and `init` on `ClassInfo`, the `const.obj` and `const.entries` instructions,
verifier rules, instances allocated at load, lazy initialization with a cyclic-initialization trap, and JIT
address constants. Details: [ir.md](../internals/ir.md#immortal-classes), [image.md](../internals/image.md),
[jit.md](../internals/jit.md#immortal-instances).

**O2 (language).** Top-level `object`, `error object` and `enum class` are lowered onto O1. The rules are in §2.

---

## 2. Surface language

### 2.1 `object` declarations

Top-level only (Kit has no nested classes yet), with normal visibility:

```kotlin
sealed trait Expr {
    fun eval(): Int
}

object Zero : Expr {
    override fun eval(): Int = 0
}

private object Config : Configurable {
    val host: String = readEnvOrDefault("HOST", "localhost")
    var retries: Int = nonNegative(3)    // initializers have no `this`; validate in a top-level function

    fun summary(): String = "$host ($retries)"
}
```

**Allowed on an `object`:** `val` and `var` properties (stored or computed), `lateinit var` fields of non-singleton
reference types, methods and `operator` functions, and trait implementations (`: Trait`, `: Trait(args)`,
`: Trait by field`), including `sealed trait`s in the same file or package. Property initializers run in source
order, see only earlier properties as plain values, and cannot name `this`, a member or the object itself.

**Disallowed on an `object`:**
- Primary constructor parameters and `constructor fun`s.
- Type parameters (`object Box<T>`: a singleton has one instance).
- Calling it like a constructor (`Zero()`: `is an object: use it without '()'`).
- `private inline val` array fields (v1 requires a fixed instance size at load time).
- `lateinit` on a property whose type is a singleton (to be lifted, §5).

### 2.2 Uses, `when`, equality and hashing

- **Value and type name:** `Zero` is a type (`val e: Zero`, `Array<Zero>`, `Box<Zero?>`) and an expression for the
  unique instance (`val z = Zero`, `Zero.eval()`).
- **Exhaustive `when`:** on a `sealed trait`, an object case is written `Zero -> ...` or `is Zero -> ...`. Both
  cover the subtype and smart-cast the subject. `Obj ->` is an identity test whatever `equals` the object declares.
- **Identity:** `Zero === Zero` is always `true`.
- **Default `equals`** returns `true` (`Any::equals` compares `this === other`, and there is one instance).
  Overridable.
- **Default `hashCode`** is a compile-time 64-bit FNV-1a hash of the module-qualified name (`[module]pkg.Name`).
  It is deterministic across runs and needs no identity hash. Overridable.
- **Default `toString()`** returns the unqualified name, as for enum entries and `error object`s.

### 2.3 Initialization

- **Stateless objects** (no non-trivial initializers, including every `error object` and empty ADT case such as
  `object Zero : Expr`) are ready at load time, with no runtime check.
- **Stateful objects and enums** are initialized lazily on the first `const.obj` or `const.entries`. The
  initializer receives the instance (`%this` for an object) or the immortal entries array (for an enum). Each
  value is computed into registers first, and then all fields are stored into the preallocated instance (for an
  enum, `name` and `ordinal` first).
- `x is Config` and `x as Config` do not trigger initialization. Before it runs, no reference to the instance
  can exist.
- Re-entry (`A.__init` reaching `B.__init` reaching `A`) traps with `cyclic initialization`, as for globals.

Rules as implemented:

- An initializer cannot name `this`, a member, or the object itself (`'Config' cannot be used while it is
  constructed`).
- Known limitation: a top-level function called from an initializer can read the instance through its global
  reference and sees the zeroed instance.
- An enum entry's arguments can name earlier entries only. The rest of the enum's initializer cannot name its
  entries (a compile error).
- A one-entry enum is a singleton too. An enum without entries is an ordinary class.

### 2.4 Deferred

- **Nested `object` and `companion object`:** after nested types exist. Named factories are covered by
  `constructor fun`s ([construction.md](construction.md)).
- **Anonymous object expressions (`object : Trait { ... }`):** non-singleton anonymous classes with captures.
  They belong in a separate design.
- **`object Unit`:** `Unit` is `void` today and cannot be a type argument
  ([reference.md](../language/reference.md#14-key-gotchas-especially-if-you-know-kotlin)). A real singleton type
  would be an ordinary reference, because arrays and fields of singleton types store references (§4).

---

## 3. IR, runtime and JIT

The representation is documented where it lives, so this section only points there.

- **IR and `.kimg`:** [ir.md#immortal-classes](../internals/ir.md#immortal-classes) (the `immortal N [init F]` class
  form, `const.obj`, `const.entries`, verifier rules) and [image.md](../internals/image.md) (the `Classes` section
  encoding). The verifier does not prove that readonly fields of an immortal initializer are written once, and the
  `new` rejection and the initializer signature are checked as for any class.
- **Runtime:** instances are allocated at load, outside the moving heap. The slots of ref-bearing instances are
  registered as GC roots, so the collector needs no special cases. Lazy initialization uses three states
  (uninitialized, running, ready); re-entry while running traps.
- **JIT:** `const.obj` and `const.entries` compile to constant addresses once initialized, and `is` on a singleton
  is a pointer compare. See [jit.md#immortal-instances](../internals/jit.md#immortal-instances).

---

## 4. Enum flattening (open idea)

**Decided:** arrays and fields of `object` types store a regular 8-byte reference. A 0-byte form for singletons is
not planned. A slot whose static type is exactly a singleton (`class Bar(val foo: Foo)`) carries no information,
so it is rare in practice. The common case is a slot of a trait type that happens to hold an object
(`val order: Comparator` holding `NaturalOrder`), and specialising that would need whole-program knowledge.
Only enums are candidates for compact storage.

Enums with `N = 2..255` could store a 1-byte index, and `Op?` could store `0` for null and `index + 1` otherwise.
Loads then compute `base + idx * stride` with no table load. Enums with `N = 256..65535` would use 2 bytes.

- **Soundness.** Every non-null `ref<Op>` is one of the `N` contiguous instances. Mutable fields live in the
  instance, so storing an index is indistinguishable from storing a pointer. Slots of trait or `Any` type keep
  8-byte pointers.
- **Where it would apply:** arrays, class and struct fields, closure captures, and `byref`s to such fields
  (`ref.load` and `ref.store` dispatch on the flattened encoding, as `field.load` and `field.store` do).
  Registers, parameters and returns stay 8-byte pointers in the baseline ABI, so calls are unaffected.
- **GC.** Flattened enum storage holds no references, so it needs no scanning and no barriers.
- **Generic sharing.** Instantiations over enums with the same stride can share one compiled body through the
  per-body pool slots ([jit.md#shared-generic-code](../internals/jit.md#shared-generic-code)).
- **Uninitialized enum storage.** Zero bytes decode to `Op[0]`. Reserving `0` as "uninitialized" (the `Op?`
  encoding) would make reads of an unset `Array<Op>` slot trap, at no extra space for `N <= 254`.
- **Explicit-layout structs** (`@StructLayout(LayoutKind.Explicit)`, used over byte buffers) should reject
  immortal-class fields.

---

## 5. Open questions

1. **Enum flattening (§4):** is it worth building, and should the uninitialized encoding be reserved?

**Decided: `lateinit` of a singleton type is allowed** (to do: sema still rejects it with
`'lateinit' cannot hold 'X': it has one instance, which needs no storage`, tested in
`tests/diagnostics/ObjectsDiagnosticsTest.kit`). Singleton storage is a regular reference, so a `lateinit`
singleton field is null until set like any other, and dropping the special case also covers a type parameter
later bound to a singleton.
