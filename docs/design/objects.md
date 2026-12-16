# Singleton objects (`object`) and zero-sized storage flattening

**Status: design draft (2026-12-16).**
Design #9 in [roadmap.md](../roadmap.md#design-track).
Related: [memory.md](../internals/memory.md), [ir.md](../internals/ir.md),
[jit.md](../internals/jit.md), [errors.md](errors.md),
[object-construction.md](object-construction.md),
[traits-and-composition.md](traits-and-composition.md).

## 1. Motivation and core decision

Kit currently has `error object Name` for stateless error singletons ([errors.md](errors.md)), but no
general Kotlin-style `object` declaration for singletons, empty ADT cases under `sealed trait`,
stateless trait implementations, or module-level singleton services.

**Core decision: represent singletons in the IR, not purely as lowered `class` + `global`.**

An `object` still *is* a `class` in the IR — so traits, uniform-offset trait fields, `call.iface`,
`ClassLayout`, `MethodTable`, `is`/`as`, and `Any` work identically — with one class flag
(`singleton [init F]`) and one instruction (`const.obj`). Preserving singleton identity through the
IR unlocks three properties that pure frontend lowering cannot express:

1. **Permanent, non-moving addresses known at VM load time** (and link time in future `mmap`-able
   images), so the JIT inlines singleton addresses directly as constants (`RelocKind::ObjectSingleton`,
   like string literals and capture-free closures) and compiles `x is Foo` to a single pointer
   compare (`cmp x, &Foo`) without dereferencing `x->mt_off`.
2. **Zero-GC-overhead references:** pointers to an immortal singleton never move, so frames, fields,
   arrays, and captures holding `Foo` or `Foo?` need no GC scanning and no write/load barriers.
3. **Zero-byte and 1-byte generic storage flattening:** because classes in Kit are final and arrays
   are invariant, a non-null singleton reference carries `log2(1) = 0` bits of information and a
   nullable one carries `1` bit — even when the singleton has mutable `var` fields. `Array<Foo>`
   shrinks to just a 16-byte header + length (0-byte stride), `Array<Foo?>` to 1 byte per element,
   `HashMap<K, Empty>` drops its value buffer to 16 bytes, and `Result<Empty, E>` shrinks to the
   error pointer alone.

---

## 2. Surface language (`.k`)

### 2.1 Declarations (top-level only for v1)

Kit does not have nested classes; v1 supports **top-level** `object` declarations with normal
visibility (`public` default, `internal`, `private`):

```kotlin
sealed trait Expr {
    fun eval(): Int
}

object Zero : Expr {
    override fun eval(): Int = 0
}

private object Config : Configurable {
    val host: String = readEnvOrDefault("HOST", "localhost")
    var retries: Int = 3

    init {
        require(retries >= 0, "retries must be non-negative")
    }

    fun summary(): String = "$host ($retries)"
}
```

**Allowed on an `object`:**
- `val` and `var` properties (stored or computed `get()`/`set()`), `lateinit var` fields of
  non-singleton reference types, and `init { ... }` blocks (evaluated in source order, matching
  classes).
- Methods and `operator` functions.
- Implementing traits (`: Trait`, `: Trait(args)`, `: Trait by field`), including `sealed trait`s
  in the same file/package.

**Disallowed on an `object`:**
- Primary constructor parameters `(...)` and `constructor fun` declarations.
- Type parameters (`object Box<T>` is an error — a singleton has one instance).
- Calling an object like a constructor (`Zero()` is an error: `"is an object: use it without '()'"`).
- `private inline val` dynamic array fields (v1 requires fixed instance size at load time).
- `lateinit` on a property *whose type is a singleton* (`lateinit var x: Zero`) anywhere in the
  program, because a non-null singleton slot has no uninitialized-null representation under 0-byte
  flattening (see §6.4).

### 2.2 Uses, `when`, equality and hashing

- **Value and type name:** `Zero` is both a type (`val e: Zero`, `Array<Zero>`, `Box<Zero?>`) and an
  expression producing the unique instance (`val z = Zero`, `Zero.eval()`).
- **Exhaustive `when`:** On a `sealed trait`, an `object` case can be written either as `Zero -> ...`
  or `is Zero -> ...`, both covering the `Zero` subtype for exhaustiveness and smart-casting the
  subject to `Zero`.
- **Identity (`===` / `!==`):** `Zero === Zero` is always `true`; `a === b` on `Zero?` compares
  identity as usual.
- **Default `equals` and `hashCode`:**
  - Default `operator fun equals(other: Self): Boolean` returns `true` (identity equality, since
    there is one instance; `Any::equals` compares `this === other`). Overridable if needed.
  - Default `override fun hashCode(): ULong` returns a deterministic compile-time 64-bit FNV-1a hash
    of the object's module-qualified name (`[module]pkg.Name`). Overridable, deterministic across
    runs (preserving `self_host_bootstrap` and `tests/expected/vm`), and needs no identity hash.
  - Default `toString()` returns the unqualified name (matching enum entries and `error object`).
- **Unification with `error object`:** `error object NotFound` ([errors.md](errors.md#21-declarations-and-root-error))
  becomes a stateless `singleton` class implementing `Error` and lowers through the exact same IR
  and runtime path (`const.obj NotFound`, immortal storage, pointer-compare `is NotFound`).

### 2.3 Initialization semantics

- **Stateless / zero-initialized objects** (no `init` blocks, no non-zero/non-trivial field
  initializers, no trait initializers — including all `error object`s and empty ADT cases like
  `object Zero : Expr`): **ready at load time**. Accessing them has no runtime initialization check.
- **Objects with initializers** (field initializers, `init { ... }`, or trait initializers):
  **initialized lazily on first access**, matching Kit's module globals ([ir.md](../internals/ir.md#functions-globals-registers-blocks)):
  - Accessing `Config` for the first time runs `Config::__init(&Config)` before returning `&Config`.
  - Inside `Config::__init`, `this` (and direct references to `Config`'s own members) refer directly
    to `%this` without re-triggering initialization.
  - Indirect cyclic initialization (`A.__init` → `B.__init` → `A`) traps at runtime with
    `"cyclic initialization"`, matching global initializers.
  - `x is Config` and `x as Config` do **not** trigger `Config::__init`: before `Config` is
    initialized, no reference to `&Config` can exist, so `x === &Config` is necessarily `false`.

### 2.4 Explicitly deferred

- **Nested `object` / `companion object`:** deferred until nested types exist (`constructor fun`
  already covers named factories like `Person.parse(...)` and `Box<Int>.of(1)`).
- **Anonymous object expressions (`object : Trait { ... }`):** these are non-singleton anonymous
  classes (with captures, like multi-method closures) and belong in a separate design.
- **First-class `object Unit`:** today `Unit` is `void` and cannot be a type argument
  ([reference.md](../language/reference.md#14-key-gotchas-especially-if-you-know-kotlin)). Phase 2's
  0-byte flattening makes turning `Unit` into a real 0-byte singleton straightforward later, so
  `Result<Unit, IoError>` and `HashMap<K, Unit>` work with zero storage overhead.

---

## 3. IR and `.kimg` representation

The IR delta stays minimal and keeps `Instr` at 16 bytes ([ir.h](../../src/ir/ir.h)):

### 3.1 `singleton` on `ClassInfo`

```text
class Zero singleton
  iface Expr
  implement Expr::eval[] = Zero::eval[ref<Zero>]
end

class Config singleton init Config::__init
  field host: ref<String> readonly
  field retries: i32
  iface Configurable
  ...
end

fun Config::__init(%this: ref<Config>)
  ...
end
```

- `ClassInfo` gains `bool is_singleton = false`, `std::string singleton_init = {}`, and
  `uint32_t singleton_init_index = kUnresolved` (resolved by the linker).
- `singleton_init`, when non-empty, names a non-generic, non-extern, non-fallible function with
  signature `(%this: ref<C>): void`.
- **`.kimg` encoding (format version 30, [image.md](../internals/image.md)):** in the `Classes`
  section (kind 3), `flags` bit 3 (`0x08`) marks `is_singleton`; when set, the class record ends
  with `str singleton_init` (`""` for none).

### 3.2 `const.obj` instruction

```text
%r = const.obj Zero
```

- New opcode `Op::ConstObj` (`const.obj`), using `Shape::New` (same `MemberRef` side table as `new`,
  with empty `field` and empty `type_args`).
- Destination register type: `ref<C>` (or any type `ref<C>` is assignable to: `ref<C?>`, or an
  implemented interface `ref<I>`).
- Result is guaranteed non-null.

### 3.3 Verifier rules

1. A `singleton` class must have:
   - `is_interface == false`, `type_params.empty()`, `box` absent, and no `inline_array` field.
   - If `singleton_init` is non-empty, it resolves to a function `(%this: ref<C>): void` (non-generic,
     non-extern, non-fallible).
2. `new C` / `new.inline C` is **rejected** when `C` is a `singleton` class.
3. `const.obj C` is **rejected** unless `C` is a `singleton` class (and `type_args` is empty).
4. **Readonly fields in `singleton_init`:** inside the function named by `C.singleton_init`,
   parameter 0 (`%this`) is accepted as the fresh object being initialized under the structural
   readonly-field dataflow ([ir.md](../internals/ir.md#readonly-fields)) — every `readonly` field of
   `C` must be written at most once and definitely written before `%this` escapes or the function
   returns. (If `C` has `readonly` fields, `singleton_init` is required unless all `readonly` fields
   are primitives/nullable refs/singletons whose zero value is valid.)

---

## 4. Runtime and GC: immortal storage

### 4.1 Load-time allocation in `Heap`

When `Vm` loads a module (in `Vm::Vm`, [vm.cpp](../../src/vm/vm.cpp), right after `TypeTable` builds
non-generic `MethodTable`s and before any precompiled code is patched or JIT compilation runs):

- For every `ClassInfo` with `is_singleton == true`, the VM allocates its single instance via
  `Heap::alloc_immortal(mt)`:
  - **Ref-free singletons (`!mt->has_refs()`):** allocated in the existing unscanned `image_` arena
    ([heap.h](../../src/runtime/heap.h)). Zero GC scanning, zero roots, zero barriers. In a future
    `mmap`-able image, immutable ref-free singletons can live in a read-only `mmap` section.
  - **Ref-bearing singletons (`mt->has_refs()`):** allocated in a writable non-moving immortal arena
    owned by `Heap` (never moved, never collected), and every ref slot in `mt->ref_runs` is
    registered once with `Heap::roots()` (`RootRegistry`) — the exact same root mechanism already
    used for `Vm::globals_` ([vm.cpp:128](../../src/vm/vm.cpp#L128)).
- The object's 8-byte header is initialized to `Object::make_header(mt->mt_off)` and its payload
  starts zeroed.
- `Vm` stores `std::vector<Object*> singletons_` (indexed by `class_index`, `nullptr` for
  non-singletons) and `std::vector<uint8_t> singleton_ready_` (`1` if `singleton_init.empty()`, `0`
  otherwise).

### 4.2 Why GC and barriers need zero fast-path changes

- **Scavenge (`scavenge.cpp`):** ignores any pointer outside `[young_begin, end_of_heap)` — so
  immortal addresses are never copied or forwarded. Ref fields *inside* ref-bearing singletons are
  visited via `gather_roots()` (through `RootRegistry`), so young objects referenced by a singleton
  are kept alive and their slots updated in place.
- **Mark-compact (`mark_compact.cpp`):** `word_of()` returns `false` for addresses outside
  `Heap::memory_`, leaving immortal objects untouched while `gather_roots()` marks and adjusts all
  ref slots inside ref-bearing singletons.
- **Store barrier (`Heap::store_ref` and JIT inline card mark):**
  `if (slot - old_begin < old_span) cards[off >> kCardShift] = 1;`
  Because immortal storage lies outside `[old_begin, old_begin + old_span)`, the existing unsigned
  range test skips card-marking automatically — and no card is needed because `RootRegistry` scans
  those slots unconditionally.
- **`Heap::verify()`:** `verify()` already validates every slot in `gather_roots()`, so ref fields
  inside immortal singletons are automatically verified in debug/stress builds.
- **Future ZGC:** immortal ref fields behave identically to module globals — root scanning colors
  and updates them, and loads through trait/generic code go through the normal load barrier.
- **Multi-VM isolation:** immortal storage is owned by `Heap` (per `Vm`), so in-process tests and
  nested VMs stay completely isolated.

### 4.3 Lazy initialization protocol

`Vm::singleton_ready_[class_index]` uses three states:
- `0`: uninitialized
- `1`: initialized (ready)
- `2`: currently running `singleton_init`

On a `const.obj C` slow path (`Helper::SingletonInit(ctx, class_index)`):
1. If `ready == 1`: return immediately (fast path already handles this inline).
2. If `ready == 2`: raise `"cyclic initialization of '<C>'"`.
3. Set `ready = 2`, call `singleton_init(&C)`.
4. If `singleton_init` returns normally, set `ready = 1`; if it throws/traps, leave `ready = 0`
   (or mark failed; matching `global` init policy) and propagate the error.

---

## 5. JIT and SSA optimizations

### 5.1 Constant address inlining and precompiled code

- Add `RelocKind::ObjectSingleton` to [precompiled.h](../../src/jit/precompiled.h) (mirroring
  `RelocKind::String` and `RelocKind::ClosureSingleton`).
- Non-generic bodies bake the 64-bit immortal address as an immediate (`mov gd, imm64`), patched per
  `Vm` when loading precompiled `.kimg` code (`reloc_value` returns `vm.singleton(class_index)`).
- Shared generic bodies load the address from their per-body `PoolSlot` (see §6.3).

### 5.2 `const.obj` codegen

- If `singleton_ready_[ci] == 1` at compile time (always true for stateless objects and for any lazy
  object already initialized before tier-up): emit **only** `mov gd, &C` (1 instruction, no branch,
  no memory load).
- Otherwise: emit the same 1-byte check as `global.load` ([heap.cpp:520-552](../../src/jit/cpu/x64/heap.cpp#L520-L552)):
  ```asm
  mov rax, [kCtx + kOffCtxSingletonReady]
  cmp byte [rax + ci], 1
  jne slow_init
  mov gd, &C
  ```
- Mark `non_null_[in.dst] = 1` unconditionally.

### 5.3 Type tests (`is.type` / `cast`)

For `is.type %x, ref<C>` or `cast %x, ref<C>` where `C` is a `singleton` class:
- Emit a single pointer compare against the inlined constant address:
  ```asm
  mov rax, &C
  cmp %x, rax
  sete gd          ; (or jne trap_cast for `cast` on non-null %x)
  ```
- No null check, no memory dereference of `[%x]` for `mt_off`, and no `init_check` (even for lazy
  singletons).
- For `cast` on a nullable `%x`, `test %x, %x; jz ok_null; cmp %x, &C; jne trap_cast`.

### 5.4 T3 SSA optimizations

When `C` is ready at compile time (`const.obj C` has no side effects):
- Treat `const.obj C` as a pure, non-null (`kNonNull`) constant value with known exact class `C`.
- **Dead-code elimination:** unused pure `const.obj` disappears.
- **Identity folding:** `eq.ref (const.obj A), (const.obj B)` folds to `true` if `A == B`, `false`
  if `A != B`; comparing with `const.null` folds to `false`.
- **Unconditional devirtualization:** `call.iface I::m(%r)` where `%r` is `const.obj C` (or has
  static type `ref<C>`) resolves directly to `C`'s implementation with no receiver guard or deopt.
- **Future:** loads of `readonly` fields from a ready `const.obj C` can be constant-folded once
  load-elimination / readonly-field promotion lands in T3.

---

## 6. Zero-byte and 1-byte storage flattening (Phase 2)

### 6.1 Why flattening is sound even for stateful singletons

Because Kit classes are final and arrays are invariant ([ir.md](../internals/ir.md#reference-types)):
- A storage slot of static type `ref<Foo>` (non-null singleton) can only ever represent `&Foo` —
  **0 bits** of information.
- A storage slot of static type `ref<Foo?>` (nullable singleton) can only ever represent `null` or
  `&Foo` — **1 bit** (stored as 1 byte: `0` = null, `1` = `&Foo`).
- Mutable fields (`var count: Int`) live inside the immortal instance at `&Foo`, not inside each
  reference slot. Storing `Counter` into `Array<Counter>` and calling `arr[0].inc()` mutates
  `(&Counter)->count`, so `arr[5].count` observes the increment — 100% indistinguishable from
  storing 8-byte pointers.
- Upcasting `Foo` to `Trait` or `Any` happens in registers/values (already holding `&Foo`). Slots
  typed `Array<Trait>`, `Array<Any>`, or `field x: ref<Trait>` are **not** singleton-typed and keep
  their normal 8-byte pointer representation.

### 6.2 Registers vs. storage

| Location | `ref<Foo>` (non-null) | `ref<Foo?>` (nullable) | GC scanning / barriers |
|---|---|---|---|
| **Registers, params, returns** | 8-byte pointer (`&Foo`) | 8-byte pointer (`0` or `&Foo`) | **Excluded from `FnBody::ref_map`** (never scanned) |
| **`Array<T>` / `ImmutableArray<T>` / `ReadOnlyArray<T>`** | **0 bytes/elem** (`component_size = 0`, `element_kind = Void`; 16B total) | **1 byte/elem** (`component_size = 1`, `element_kind = U8`) | **None** (`has_refs() == false`, no barriers) |
| **Class fields (`ClassLayout`)** | **0 bytes** | **1 byte** (1-byte align group) | **None** (not in `ref_runs`, no barriers) |
| **Struct fields (`ValueLayout`)** | **0 bytes** (`zero_valid` stays `true`) | **1 byte** (`zero_valid` stays `true`) | **None** (not in `ref_runs`, no barriers) |
| **Closure captures** | **0 slots** (`closure.cap` → `&Foo`) | 1 byte / slot (or 1-byte packed) | **None** (`capture_is_ref = 0`); capturing only singletons yields a capture-free `ClosureSingleton` |

Keeping registers as 64-bit pointers in the baseline ABI avoids calling-convention impedance at
`call.iface`, `Any`, `opt.*`, and generic calls, while T3 SSA eliminates redundant register traffic.

### 6.3 Operations on flattened storage and generic code sharing

- **`array.new`:**
  - `Array<Foo>`: checks `length >= 0`, allocates 16 bytes (header + `length`), skips payload scaling
    and zeroing (`object_size()` in [object.h:299](../../src/runtime/object.h#L299) already returns
    `base_size == 16` when `component_size == 0`).
  - `Array<Foo?>`: checks `length >= 0`, allocates `align8(16 + length)` zeroed bytes (all `null`).
- **`array.load` / `field.load` / `ref.load`:**
  - For `ref<Foo>`: perform null check (and bounds check for arrays), then materialize `&Foo` (with
    `init_check` only if `Foo` has a lazy `singleton_init` not yet ready at compile time).
  - For `ref<Foo?>`: perform null/bounds check, then branchless 1-byte expand:
    ```asm
    movzx eax, byte [addr]
    mov   gd, &Foo
    test  eax, eax
    cmove gd, zero_reg          ; (no load barrier, no init_check!)
    ```
    Note: no `init_check` is needed when expanding `1 → &Foo`, because `1` can only have been stored
    after a non-null `Foo` value was produced (which already ran `Foo::__init`).
- **`array.store` / `field.store` / `ref.store`:**
  - For `ref<Foo>`: null/bounds check only; the store itself is a **no-op**.
  - For `ref<Foo?>`: null/bounds check, then:
    ```asm
    test val, val
    setne byte [addr]           ; no write barrier
    ```
- **Generic code sharing ([jit.md](../internals/jit.md#shared-generic-code)):**
  - Add `RelocKind::ElementSingleton` / `RelocKind::FieldSingleton` (or generalize
    `RelocKind::ObjectSingleton` with pool slots) so generic bodies read `&Foo` from the activation's
    pool.
  - Result: `ArrayList<Foo>.get` and `ArrayList<Bar>.get` compile to **identical machine code** and
    share one code block; `ArrayList<Foo?>.get` and `ArrayList<Bar?>.get` share another;
    `ArrayList<String>.get` stays on the normal 8-byte ref block.

### 6.4 Edge cases and invariants

1. **`allocArray<Foo>(n)` and `defaultValue<Foo>()` (`std/` collections):**
   - Creating an empty `ArrayList<Foo>()` or `HashMap<K, Foo>()` calls `allocArray<Foo>(cap)`, which
     allocates the 16-byte header and does **not** run `Foo::__init`.
   - `defaultValue<Foo>()` produces `0` in a register (only usable as a store value, per verifier
     rules) and storing it into `Array<Foo>` is a no-op — it does **not** trigger `Foo::__init`.
   - `Foo::__init` runs only when code actually evaluates `Foo` or loads a non-null `Foo` element.
2. **No uninitialized-null trap on non-null singleton storage:**
   - Because `ref<Foo>` occupies 0 bytes, there is no sentinel null to trap on if a legacy
     constructor leaks `this` before assigning `val x: Foo`. Non-null singleton storage is always
     inhabited (like primitives; `ValueLayout::zero_valid = true`), and `lateinit` on a singleton
     type is rejected by Sema.
3. **Zero-sized generic structs (`Pair<Foo, Bar>`):**
   - Relax `TypeTable::make_value` ([layout.cpp:301](../../src/runtime/layout.cpp#L301)) so a generic
     struct whose fields all have size 0 gets `size = 0`, `frame_slots = 0`, and `opt` (`Pair<Foo, Bar>?`)
     gets `size = 1, flag = 0`.
   - Guard `size == 0` as a no-op in `src/jit/cpu/x64/wide.cpp` (copies, `mov`, `default`, `ref.load.t`,
     `ref.store.t`). Then `Array<Pair<Foo, Bar>>` also flattens to 16 bytes.
4. **Explicit-layout structs:**
   - `@StructLayout(LayoutKind.Explicit)` structs (used with `ref.view` over byte buffers) reject
     singleton-typed fields.
5. **`byref<ref<Foo>>` / `byref<ref<Foo?>>`:**
   - `ref.field` on a generic struct field (`Pair<Int, Foo>::second`) or mutable class field produces
     a `byref<ref<Foo>>` / `byref<ref<Foo?>>`; `ref.load` and `ref.store` dispatch on the target
     type's singleton flattening just like `field.load` / `field.store`.

---

## 7. Implementation phases

Each phase keeps `tools/check.sh` (Debug + ASan) and `self_host_bootstrap` green. New `.k` syntax is
not used inside `compiler/` or `driver/` until a bootstrap seed is promoted.

1. **O1 — IR, `.kimg` v30, immortal storage, JIT inlining & SSA**
   - Add `is_singleton` / `singleton_init` to `ClassInfo` (`src/ir/`, `compiler/lowering/Ir.k`,
     `compiler/image/`, `src/image/image.cpp`, `src/ir/link.cpp`, `src/ir/printer.cpp`), plus
     `Op::ConstObj` (`const.obj`) and `tools/gen_op_table.py`.
   - Add verifier rules in `compiler/verify/` (singleton constraints, rejecting `new`, permitting
     `readonly` stores to `%this` in `singleton_init`).
   - Add `Heap::alloc_immortal` + `RootRegistry` registration for ref-bearing singletons,
     `Vm::singletons_` / `singleton_ready_` / `Helper::SingletonInit`.
   - Add `RelocKind::ObjectSingleton`, `const.obj` codegen (with `init_check` elision), pointer-compare
     `is.type`/`cast`, and T3 SSA constant/non-null/devirt handling.
   - Tests: KIR roundtrip, verifier negative tests, JIT + precompiled `.kimg` + T3 SSA + `KIT_GC_STRESS=1`
     (including mutable ref-bearing singletons pointing to young-gen objects).
2. **O2 — `object` syntax in `kitc` & `error object` unification**
   - Parser (`compiler/syntax/`): top-level `object Name [: Traits] [{ ... }]` (reusing `Tk.KwObject`).
   - Sema (`compiler/sema/`): singleton class symbol, type + value binding, forbidding `Foo()`,
     `lateinit` on singleton types, type params, primary/named constructors, and inline arrays;
     `when` matching (`Foo ->` / `is Foo ->`); default `equals`/`hashCode`/`toString`; LSP/doc/fmt.
   - Lowering (`compiler/lowering/`): emit `class ... singleton [init ...]`, `const.obj`, and
     migrate `error object` onto the same `singleton` mechanism.
   - End-to-end compiler, runtime, and GC-stress tests; update `docs/language/reference.md`,
     `docs/language/language.md`, `docs/internals/ir.md`, `docs/internals/image.md`, `docs/changes.md`.
3. **O3 — Zero-byte & 1-byte storage flattening**
   - `TypeTable` / `ClassLayout` / `ValueLayout` / `Array` flattening for `ref<Foo>` (0B) and
     `ref<Foo?>` (1B); `FnBody::ref_map` exclusion; zero-byte generic struct support.
   - `BodyCompiler` (`heap.cpp`, `wide.cpp`, closures) + shared-generic-code pool slots for
     flattened arrays, fields, structs, captures, and `byref`s.
   - Tests: `Array<Foo>` / `Array<Foo?>` size & semantics (stateless and mutable), `ArrayList<Foo>`,
     `HashMap<String, Foo>`, `Result<Foo, Err>`, `Pair<Foo, Bar>`, `Pair<Foo, Bar>?`, shared generic
     code deduplication, lazy-init non-triggering on `allocArray`/`defaultValue`, and `KIT_GC_STRESS=1`.
