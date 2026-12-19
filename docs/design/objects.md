# Singleton objects (`object`), immortal enums, and compact storage flattening

**Status (2026-12-16):** phases O1 (IR, image, verifier, runtime and JIT, §3 to §5) and O2 (the language, §2) are
implemented. Storage flattening (§6, phase O3) is not.
Design #9 in [roadmap.md](../roadmap.md#design-track).
Related: [memory.md](../internals/memory.md), [ir.md](../internals/ir.md),
[jit.md](../internals/jit.md), [errors.md](errors.md),
[object-construction.md](object-construction.md),
[traits-and-composition.md](traits-and-composition.md).

## 1. Motivation and core decision

Kit currently has `error object Name` for stateless error singletons ([errors.md](errors.md)) and
`enum class` ([Lower.kit](../../compiler/lowering/Lower.kit)), which allocates every enum entry and
`entries` array on the GC heap behind module globals. It has no general Kotlin-style `object`
declaration for singletons, empty ADT cases under `sealed trait`, stateless trait implementations,
or module-level singleton services.

**Core decision: unify `object`, `error object`, and `enum class` in the IR as closed classes with a
fixed count `N` of immortal instances (`class C immortal N [init F]`).**

- `object Foo` / `error object NotFound`: **`N = 1`** immortal instance.
- `enum class Op`: **`N >= 1`** contiguous immortal instances, plus an immortal
  `ImmutableArray<Op>` for `Op.entries`.

An immortal class still *is* a `class` in the IR — so traits, uniform-offset trait fields,
`call.iface`, `ClassLayout`, `MethodTable`, `is`/`as`, and `Any` work identically. Preserving
closed-immortal cardinality through the IR unlocks three properties that pure frontend lowering
(`class` + `global`) cannot express:

1. **Permanent, non-moving addresses known at VM load time** (and link time in future `mmap`-able
   images), so the JIT inlines instance addresses (`&Foo`, `&Op.Add`, `&Op.entries`) directly as
   constants (like `String` literals and capture-free closures), compiles `x is Foo` / `op == Op.Add`
   to a single pointer compare (`cmp x, &Foo`) without dereferencing `x->mt_off`, and drops the
   global-table load on every access.
2. **Zero-GC-overhead references everywhere:** because `new` is forbidden on immortal classes, every
   `ref<C>` or `ref<C?>` in the program is guaranteed either `null` or an immortal pointer. Frames,
   fields, arrays, structs, and captures holding `C` or `C?` need **no GC scanning and no write/load
   barriers**.
3. **Compact / zero-sized generic storage flattening:** because classes in Kit are final and arrays
   are invariant, a reference to a closed `N`-instance class carries only `log2(N)` bits of
   information — even when instances have mutable `var` fields:
   - **`N = 1` (`object Foo`):** `Foo` = **0 bytes** (`Array<Foo>` is just a 16-byte header +
     length; `HashMap<K, Empty>` drops its value buffer to 16 bytes; `Result<Empty, E>` shrinks to
     just the error pointer), `Foo?` = **1 byte** (`0` = null, `1` = `&Foo`).
   - **`N = 2..255` (`enum class Op`):** `Op` = **1 byte** (index `0..N-1`), `Op?` = **1 byte**
     (`0` = null, `1..N` = index + 1) — **8× smaller** `Array<Op>` and `Array<Op?>`, expanded via
     pure pointer arithmetic `base + idx * stride` with zero lookup-table memory loads!
   - **`N = 256..65535`:** **2 bytes** per element (`Op` and `Op?`).

---

## 2. Surface language (`.kit`)

### 2.1 `object` declarations (top-level only for v1)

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
    var retries: Int = nonNegative(3)    // initializers have no `this`; validate in a top-level function

    fun summary(): String = "$host ($retries)"
}
```

**Allowed on an `object`:**
- `val` and `var` properties (stored or computed `get()`/`set()`), `lateinit var` fields of
  non-immortal reference types. There are no `init { ... }` blocks (a compile error, as for every
  declaration): property initializers run in source order, see only earlier properties as plain values,
  and cannot name `this`, a member or the object itself.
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

### 2.3 Unification with `error object` and `enum class`

- **`error object NotFound`:** lowers as a stateless `class NotFound immortal 1` implementing
  `Error` — immortal storage, `const.obj NotFound, 0`, pointer-compare `is NotFound`.
- **`enum class Op`:**
  - Lowers as `class Op immortal N init Op::__init` (where `N = entries.size`).
  - **`Op.entries` changes from `Array<Op>` to `ImmutableArray<Op>`**, pre-allocated in immortal
    storage alongside the `N` entries (`const.entries Op`). All existing read/iteration uses
    (`for (e in Op.entries)`, `Op.entries[i]`, `Op.entries.size`, passing as `ReadOnlyArray<Op>`)
    continue working unchanged while closing the mutable-entries footgun.
  - `Op.Add`, `Op.Mul`, ... lower to `const.obj Op, 0`, `const.obj Op, 1`, ... instead of per-entry
    `GlobalSym` slots.

### 2.4 Initialization semantics

- **Stateless / zero-initialized objects** (`immortal_init` empty — no
  non-zero/non-trivial field initializers, no trait initializers, including all `error object`s and
  empty ADT cases like `object Zero : Expr`): **ready at load time**. Accessing them has zero
  runtime initialization check.
- **Immortal classes with initializers** (stateful `object`s and `enum class`es): **initialized
  lazily on first access**, matching Kit's module globals ([ir.md](../internals/ir.md#functions-globals-registers-blocks)):
  - First `const.obj C, k` or `const.entries C` runs `C::__init` before returning the immortal
    pointer.
  - Inside `C::__init`:
    - For `N = 1` (`object`): `C::__init(%this: ref<C>)` receives `&C` directly, so initializing
      `this` / `C`'s own members does not re-enter `const.obj`.
    - For `N > 1` (`enum`): `C::__init(%entries: ref<ImmutableArray<C>>)` receives the pre-allocated
      immortal `ImmutableArray<C>`, loads each pre-allocated entry `k` from `%entries`, and
      populates its fields (`name`, `ordinal`, constructor args, body fields): every value is computed first, then
      the header and the fields are stored.
  - Indirect cyclic initialization (`A.__init` → `B.__init` → `A`) traps at runtime with
    `"cyclic initialization"`, matching global initializers.
  - `x is Config` and `x as Config` do **not** trigger `Config::__init`: before `Config` is
    initialized, no reference to `&Config` can exist, so `x === &Config` is necessarily `false`.

As implemented (O2):

- `Obj ->` in a `when` is an identity test, whatever `equals` the object declares, as `is Obj ->` is.
- An initializer of an object or enum cannot name `this`, a member or the object itself (`'Config' cannot be used
  while it is constructed`); `C::__init` evaluates every field value into registers, then stores them all into the
  preallocated instance (the enum header `name`/`ordinal` first). A top-level function that an initializer calls can
  still read the instance through its global reference, and then sees the zeroed instance (known limitation).
- An enum entry's arguments can name earlier entries only, and the rest of an enum's initializer cannot name its
  entries (a compile error instead of a runtime one).
- A one-entry enum is a singleton too (`lateinit` of its type is rejected); an enum without entries is an ordinary
  class.
- The `lateinit` rule is not checked for a type parameter later bound to a singleton (`H<Zero>` with
  `lateinit var x: T`): phase O3 must handle it.

### 2.5 Explicitly deferred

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

### 3.1 `immortal N` on `ClassInfo`

```text
class Zero immortal 1
  iface Expr
  implement Expr::eval[] = Zero::eval[ref<Zero>]
end

class Config immortal 1 init Config::__init
  field host: ref<String> readonly
  field retries: i32
  iface Configurable
  ...
end

class Op immortal 2 init Op::__init
  field name: ref<String> readonly
  field ordinal: i32 readonly
  field prec: i32 readonly
  ...
end
```

- `ClassInfo` gains:
  ```cpp
  uint32_t immortal_count = 0;                // 0 = normal heap class, 1 = object, N >= 1 = enum
  std::string immortal_init = {};             // "" = ready at load time
  uint32_t immortal_init_index = kUnresolved; // resolved by the linker
  ```
  Helper predicates: `is_immortal()` (`immortal_count > 0`) and `is_singleton()` (`immortal_count == 1`).
- `immortal_init`, when non-empty, names a non-generic, non-extern, non-fallible function returning
  `void`, taking:
  - `(%this: ref<C>)` when `immortal_count == 1`, or
  - `(%entries: ref<ImmutableArray<C>>)` when `immortal_count > 1` (also usable for 1-entry enums
    if desired, or uniform `ref<ImmutableArray<C>>` whenever `const.entries` is used; keeping `(%this: ref<C>)`
    for `N = 1` keeps singleton `readonly` verification trivial, and 1-entry enums can still expose
    `const.entries`).
- **`.kimg` encoding ([image.md](../internals/image.md)):** in the `Classes`
  section (kind 3), `flags` bit 3 (`0x08`) marks `is_immortal`; when set, the class record ends
  with `u32 immortal_count, str immortal_init` (`""` for none). Non-immortal classes pay 0 extra
  bytes.

### 3.2 `const.obj` and `const.entries` instructions

```text
%z = const.obj Zero             ; shorthand for `const.obj Zero, 0` (when immortal_count == 1)
%a = const.obj Op, 0            ; immortal instance 0 of Op (`ref<Op>`)
%e = const.entries Op           ; immortal `ref<ImmutableArray<Op>>` of length N
```

- `Op::ConstObj` (`const.obj`): uses `Shape::New` (`MemberRef` in `in.imm` names `C`; the instance
  index `k` lives in `in.a` — or `MemberRef` — keeping `Instr` at 16 bytes; valid `0 <= k < C.immortal_count`).
  Destination type: `ref<C>` (or any type `ref<C>` is assignable to). Guaranteed non-null.
- `Op::ConstEntries` (`const.entries`): uses `Shape::New` (`MemberRef` names `C`). Destination type:
  `ref<ImmutableArray<C>>` (or `ref<ReadOnlyArray<C>>` / nullable twin / `ref<Any>`). Guaranteed
  non-null.

### 3.3 Verifier rules

1. An `immortal` class (`immortal_count > 0`) must have:
   - `is_interface == false`, `type_params.empty()`, `box` absent, and no `inline_array` field.
   - If `immortal_init` is non-empty, it resolves to a non-generic, non-extern, non-fallible
     function with the expected parameter (`ref<C>` for `N = 1`, `ref<ImmutableArray<C>>` for `N > 1`)
     and `void` return.
2. `new C` / `new.inline C` is **rejected** when `C.immortal_count > 0`.
3. `const.obj C, k` is **rejected** unless `C.immortal_count > 0`, `type_args` is empty, and
   `k < C.immortal_count`.
4. `const.entries C` is **rejected** unless `C.immortal_count > 0` and `type_args` is empty.
5. **Readonly fields in `immortal_init`:**
   - For `N = 1`, inside `C.immortal_init`, parameter 0 (`%this`) is verified under the structural
     readonly-field dataflow ([ir.md](../internals/ir.md#readonly-fields)) — every `readonly` field
     of `C` is written at most once and definitely written before `%this` escapes or returns.
   - For `N > 1` (enums), `Op::__init` populates each entry via the existing constructor/init helper
     path (migrating onto structural per-entry verification as primary constructors migrate).

---

## 4. Runtime and GC: immortal storage

### 4.1 Load-time allocation in `Heap`

When `Vm` loads a module (in `Vm::Vm`, [vm.cpp](../../src/vm/vm.cpp), right after `TypeTable` builds
non-generic `MethodTable`s and before precompiled code is patched or JIT compilation runs):

For every `ClassInfo` with `immortal_count > 0`:
1. **Contiguous immortal instances:** `Heap::alloc_immortal_array_of_instances(mt, N)` allocates
   `N * stride` bytes (`stride = align8(mt->base_size)`) contiguously in immortal storage:
   - **Ref-free classes (`!mt->has_refs()`):** allocated in the existing unscanned `image_` arena
     ([heap.h](../../src/runtime/heap.h)). Zero GC scanning, zero roots, zero barriers. In a future
     `mmap`-able image, immutable ref-free instances can live in a read-only `mmap` section.
   - **Ref-bearing classes (`mt->has_refs()`):** allocated in a writable non-moving immortal arena
     owned by `Heap` (never moved, never collected), and every ref slot across all `N` instances
     (from `mt->ref_runs`) is registered once with `Heap::roots()` (`RootRegistry`) — the exact same
     mechanism already used for `Vm::globals_` ([vm.cpp:128](../../src/vm/vm.cpp#L128)).
   - Each instance `k` starts zeroed with its 8-byte header set to `Object::make_header(mt->mt_off)`.
   - Instance `k` is at exact address `base + k * stride`.
2. **Immortal `ImmutableArray<C>` for `entries`:**
   - Allocated in `image_` (always unscanned! Its elements are immortal instances of `C`, which never
     move — so `entries` itself never needs GC scanning even if `C` has ref fields!).
   - Header set to `MethodTable` of `ImmutableArray<C>`, `length = N`.
   - Payload pre-populated at load time:
     - Phase 1 (before storage flattening): pointers `&C[0], &C[1], ..., &C[N-1]`.
     - Phase 2 (after storage flattening): `0` payload bytes for `N = 1` (`16B` total); bytes
       `0, 1, ..., N-1` for `N = 2..255` (`align8(16 + N)` bytes); `u16` indices for `N > 255`.
   - Note: `ImmutableArray<C>` is allocated lazily-or-on-demand only for classes with `immortal_count > 1`
     or where `const.entries C` appears in the module, so `object` singletons that never use
     `entries` pay zero bytes for an entries array.
3. **`Vm` state:**
   - `Vm::immortal_base_[class_index]` (`std::byte*` pointing to `&C[0]`, `nullptr` if non-immortal)
   - `Vm::immortal_stride_[class_index]` (`uint32_t`, `align8(mt->base_size)`)
   - `Vm::immortal_entries_[class_index]` (`ArrayObject*`, the immortal `ImmutableArray<C>`)
   - `Vm::immortal_ready_[class_index]` (`uint8_t`: `1` if `immortal_init.empty()`, `0` otherwise)

### 4.2 Why GC and barriers need zero fast-path changes

- **Scavenge (`scavenge.cpp`):** ignores any pointer outside `[young_begin, end_of_heap)` — so
  immortal instances and immortal `ImmutableArray<C>` are never copied or forwarded. Ref fields
  *inside* ref-bearing immortal instances are visited via `gather_roots()` (through `RootRegistry`),
  keeping referenced young objects alive and updating those slots in place.
- **Mark-compact (`mark_compact.cpp`):** `word_of()` returns `false` for addresses outside
  `Heap::memory_`, leaving immortal storage untouched while `gather_roots()` marks and adjusts all
  ref slots inside ref-bearing immortal instances.
- **Store barrier (`Heap::store_ref` and JIT inline card mark):**
  `if (slot - old_begin < old_span) cards[off >> kCardShift] = 1;`
  Because immortal storage lies outside `[old_begin, old_begin + old_span)`, the existing unsigned
  range test skips card-marking automatically — and no card is needed because `RootRegistry` scans
  those slots unconditionally.
- **`Heap::verify()`:** `verify()` already validates every slot in `gather_roots()`, so ref fields
  inside immortal instances are automatically verified in debug/stress builds.
- **Future ZGC:** immortal ref fields behave identically to module globals — root scanning colors
  and updates them, and loads through trait/generic code go through the normal load barrier.
- **Multi-VM isolation:** immortal storage is owned by `Heap` (per `Vm`), so in-process tests and
  nested VMs stay completely isolated.

### 4.3 Lazy initialization protocol

`Vm::immortal_ready_[class_index]` uses three states:
- `0`: uninitialized
- `1`: initialized (ready)
- `2`: currently running `immortal_init`

On a `const.obj C, k` or `const.entries C` slow path (`Helper::ImmortalInit(ctx, class_index)`):
1. If `ready == 1`: return immediately (fast path already handles this inline).
2. If `ready == 2`: raise `"cyclic initialization of '<C>'"`.
3. Set `ready = 2`, call `immortal_init(&C[0])` (for `N = 1`) or `immortal_init(entries)` (for `N > 1`).
4. On normal return, set `ready = 1`; if it throws/traps, leave `ready = 0` and propagate the error.

---

## 5. JIT and SSA optimizations

### 5.1 Constant address inlining and precompiled code

- Add `RelocKind::ImmortalInstance` (`a = class_index, b = instance_index`) and
  `RelocKind::ImmortalEntries` (`a = class_index`) to [precompiled.h](../../src/jit/precompiled.h),
  mirroring `RelocKind::String` and `RelocKind::ClosureSingleton`.
- Non-generic bodies bake the 64-bit immortal address as an immediate (`mov gd, imm64`), patched per
  `Vm` when loading precompiled `.kimg` code.
- Shared generic bodies load base/instance addresses from their per-body `PoolSlot` (see §6.3).

### 5.2 `const.obj` and `const.entries` codegen

- If `immortal_ready_[ci] == 1` at compile time (always true for stateless objects and for any lazy
  object/enum already initialized before tier-up): emit **only** `mov gd, &C[k]` (or `&entries`) —
  1 instruction, no branch, no memory load.
- Otherwise: emit the same 1-byte check as `global.load` ([heap.cpp:520-552](../../src/jit/cpu/x64/heap.cpp#L520-L552)):
  ```asm
  mov rax, [kCtx + kOffCtxImmortalReady]
  cmp byte [rax + ci], 1
  jne slow_init
  mov gd, &C[k]
  ```
- Mark `non_null_[in.dst] = 1` unconditionally.

### 5.3 Type tests (`is.type` / `cast`)

- For `is.type %x, ref<C>` or `cast %x, ref<C>` where `C` is a **singleton** (`immortal_count == 1`):
  emit a single pointer compare against `&C[0]`:
  ```asm
  mov rax, &C[0]
  cmp %x, rax
  sete gd
  ```
  No null check, no memory dereference of `[%x]` for `mt_off`, and no `init_check` (even for lazy
  singletons).
- For `immortal_count > 1` (`enum`), `is.type` uses the normal exact-`mt_off` compare (or range
  check `[base, base + N * stride)`). `op === Op.Add` / `op == Op.Add` compiles to `cmp %op, &Op[0]`
  with the inlined constant address.

### 5.4 T3 SSA optimizations

When `C` is ready at compile time (`const.obj` / `const.entries` has no side effects):
- Treat `const.obj C, k` and `const.entries C` as pure, non-null (`kNonNull`) constants with known
  exact class `C` (or `ImmutableArray<C>`).
- **Dead-code elimination:** unused pure `const.obj` / `const.entries` disappears.
- **Identity folding:** `eq.ref (const.obj A, i), (const.obj B, j)` folds to `true` iff
  `A == B && i == j`, else `false`; comparing with `const.null` folds to `false`.
- **Unconditional devirtualization:** `call.iface I::m(%r)` where `%r` is `const.obj C, k` (or has
  static type `ref<C>`) resolves directly to `C`'s implementation with no receiver guard or deopt.
- **Future:** loads of `readonly` fields (including `Op.Add.ordinal`, `Op.Add.name`, or singleton
  `val` fields) from a ready `const.obj` can be constant-folded once readonly-field promotion lands
  in T3.

---

## 6. Compact and zero-sized storage flattening (Phase 2)

### 6.1 Soundness across `N = 1` (`object`) and `N > 1` (`enum`)

Because Kit classes are final, arrays are invariant ([ir.md](../internals/ir.md#reference-types)),
and `new` is forbidden on immortal classes:
- Every value of static type `ref<C>` (non-null) is one of `N` fixed contiguous immortal instances
  at `base + idx * stride` (`0 <= idx < N`).
- Every value of static type `ref<C?>` (nullable) is either `null` or one of those `N` instances.
- Mutable fields (`var count: Int`) live inside the immortal instance at `&C[idx]`, not inside each
  reference slot. Mutating `arr[0].inc()` mutates `(&C[idx])->count`, 100% indistinguishable from
  storing 8-byte pointers.
- Slots typed `Array<Trait>`, `Array<Any>`, or `field x: ref<Trait>` are **not** immortal-class-typed
  and keep their normal 8-byte pointer representation.

### 6.2 Registers vs. storage

| Location | `N = 1` (`Foo` / `Foo?`) | `N = 2..255` (`Op` / `Op?`) | `N = 256..65535` (`Op` / `Op?`) | GC scanning / barriers |
|---|---|---|---|---|
| **Registers, params, returns** | 8B pointer (`&Foo` / `0`) | 8B pointer (`&Op[i]` / `0`) | 8B pointer (`&Op[i]` / `0`) | **Excluded from `FnBody::ref_map`** (never scanned) |
| **`Array` / `ImmutableArray` / `ReadOnlyArray`** | **0B** (`Void`, 16B total) / **1B** (`U8`) | **1B** (`0..N-1`) / **1B** (`0`=null, `1..N`) | **2B** (`0..N-1`) / **2B** (`0`=null, `1..N`) | **None** (`has_refs() == false`, no barriers) |
| **Class fields (`ClassLayout`)** | **0B** / **1B** | **1B** / **1B** | **2B** / **2B** | **None** (not in `ref_runs`, no barriers) |
| **Struct fields (`ValueLayout`)** | **0B** / **1B** (`zero_valid = true`) | **1B** / **1B** | **2B** / **2B** | **None** (not in `ref_runs`, no barriers) |
| **Closure captures** | **0 slots** / 1B | 1B / 1B | 2B / 2B | **None** (`capture_is_ref = 0`) |

Keeping registers as 64-bit pointers in the baseline ABI avoids calling-convention impedance at
`call.iface`, `Any`, `opt.*`, and generic calls, while T3 SSA eliminates redundant register traffic.

### 6.3 Operations on flattened storage and generic code sharing

**`N = 1` (`object Foo`):**
- **`Array<Foo>` `array.new`:** checks `length >= 0`, allocates 16 bytes (header + `length`), skips
  payload scaling/zeroing (`object_size()` in [object.h:299](../../src/runtime/object.h#L299)
  already returns `16` when `component_size == 0`).
- **Load `ref<Foo>`:** null/bounds check, then materialize `&Foo` (with `init_check` only if lazy
  and not yet ready).
- **Store `ref<Foo>`:** null/bounds check, then **no-op**.
- **Load `ref<Foo?>`:** null/bounds check, then branchless 1-byte expand:
  ```asm
  movzx eax, byte [addr]
  mov   gd, &Foo
  test  eax, eax
  cmove gd, zero_reg          ; no load barrier, no init_check
  ```
- **Store `ref<Foo?>`:** null/bounds check, then `test val, val; setne byte [addr]` (no barrier).

**`N = 2..255` (`enum class Op` — contiguous layout at `base`, fixed `stride`):**
- **Load `ref<Op>`:** null/bounds check, load `idx = byte [addr]`, compute `base + idx * stride`
  (pure arithmetic — `shl` for power-of-two stride or `imul`, **zero lookup-table memory load**!).
- **Store `ref<Op>`:** null/bounds check, extract `idx` (e.g. from `val`'s `ordinal` or
  `(val - base) / stride` via multiply-shift), store `byte [addr] = idx` (no write barrier).
- **Load `ref<Op?>`:** load `b = byte [addr]`; if `b == 0` → `0` (`null`), else
  `base + (b - 1) * stride` (branchless `cmov`, no load barrier, no `init_check`).
- **Store `ref<Op?>`:** if `val == null` → `0`, else `idx + 1` (no write barrier).
- Note on uninitialized `Array<Op>` (`allocArray<Op>(n)` in `std/`): all-zero bytes decode to index
  `0` (`Op[0]`), matching non-null `Foo` (see §6.4); if strict uninitialized-non-null trapping is
  wanted for enums with `N <= 254`, `Op` can optionally reserve `0` as uninitialized (same 1..N
  encoding as `Op?`) at zero extra space!

**Generic code sharing ([jit.md](../internals/jit.md#shared-generic-code)):**
- Generic bodies read `&Foo` (or `(base, stride)`) from their activation's `PoolSlot`s.
- Result: `ArrayList<Foo>.get` and `ArrayList<Bar>.get` share **one** compiled code block;
  `ArrayList<Foo?>.get` and `ArrayList<Bar?>.get` share another; `ArrayList<Op1>.get` and
  `ArrayList<Op2>.get` (same stride) share another; `ArrayList<String>.get` stays on the normal
  8-byte ref block.

### 6.4 Edge cases and invariants

1. **`allocArray<T>(n)` and `defaultValue<T>()` (`std/` collections):**
   - Creating an empty `ArrayList<Foo>()` or `HashMap<K, Foo>()` calls `allocArray<Foo>(cap)`, which
     allocates the 16-byte header and does **not** run `Foo::__init`.
   - `defaultValue<Foo>()` produces `0` in a register (only usable as a store value, per verifier
     rules) and storing it into `Array<Foo>` is a no-op — it does **not** trigger `Foo::__init`.
   - `Foo::__init` runs only when code actually evaluates `Foo` or loads a non-null `Foo` element.
2. **Uninitialized non-null storage:**
   - For `N = 1` (`Foo`), non-null storage occupies 0 bytes and has no sentinel null bit; it is always
     inhabited (`ValueLayout::zero_valid = true`), and `lateinit` on a singleton type is rejected.
   - For `N = 2..254` (`Op`), using `0 = uninitialized/null` and `1..N = entry k` preserves
     uninitialized-non-null trapping on `Array<Op>` / `lateinit var op: Op` with **zero extra
     bytes** (`N = 255` either uses 2 bytes or skips the sentinel).
3. **Zero-sized generic structs (`Pair<Foo, Bar>`):**
   - Relax `TypeTable::make_value` ([layout.cpp:301](../../src/runtime/layout.cpp#L301)) so a generic
     struct whose fields all have size 0 gets `size = 0`, `frame_slots = 0`, and `opt` (`Pair<Foo, Bar>?`)
     gets `size = 1, flag = 0`.
   - Guard `size == 0` as a no-op in `src/jit/cpu/x64/wide.cpp` (copies, `mov`, `default`, `ref.load.t`,
     `ref.store.t`). Then `Array<Pair<Foo, Bar>>` also flattens to 16 bytes.
4. **Explicit-layout structs:**
   - `@StructLayout(LayoutKind.Explicit)` structs (used with `ref.view` over byte buffers) reject
     immortal-class fields.
5. **`byref<ref<C>>` / `byref<ref<C?>>`:**
   - `ref.field` on a generic struct field (`Pair<Int, Foo>::second`, `Pair<Int, Op>::second`) or
     mutable class field produces a `byref`; `ref.load` and `ref.store` dispatch on the target
     type's flattened encoding just like `field.load` / `field.store`.

---

## 7. Implementation phases

Each phase keeps `tools/check.sh` (Debug + ASan) and `self_host_bootstrap` green. New `.kit` syntax is
not used inside `compiler/` or `driver/` until a bootstrap seed is promoted.

1. **O1 — IR, `.kimg`, immortal storage, JIT inlining & SSA**
   - Add `immortal_count` / `immortal_init` to `ClassInfo` (`src/ir/`, `compiler/ir/IrModule.kit`,
     `compiler/image/`, `src/image/image.cpp`, `src/ir/link.cpp`, `src/ir/printer.cpp`), plus
     `Op::ConstObj` (`const.obj`), `Op::ConstEntries` (`const.entries`), and `tools/gen_op_table.py`.
   - Add verifier rules in `compiler/verify/` (immortal constraints, rejecting `new`, permitting
     `readonly` stores to `%this` in `N = 1` `immortal_init`).
   - Add `Heap::alloc_immortal_instances` + `RootRegistry` registration for ref-bearing immortal
     classes, immortal `ImmutableArray<C>` for `entries`, and `Vm::immortal_*` / `Helper::ImmortalInit`.
   - Add `RelocKind::ImmortalInstance` / `ImmortalEntries`, `const.obj` / `const.entries` codegen
     (with `init_check` elision), pointer-compare `is.type`/`cast` for `N = 1`, and T3 SSA
     constant/non-null/devirt handling.
   - Tests: KIR roundtrip, verifier negative tests, JIT + precompiled `.kimg` + T3 SSA +
     `KIT_GC_STRESS=1` (including mutable ref-bearing singletons & enums pointing to young-gen
     objects).
2. **O2 — `object` syntax in `kitc`, `error object` & `enum class` unification**
   - Parser (`compiler/syntax/`): top-level `object Name [: Traits] [{ ... }]` (reusing `Tk.KwObject`).
   - Sema (`compiler/sema/`): singleton class symbol, type + value binding, forbidding `Foo()`,
     `lateinit` on singleton types, type params, primary/named constructors, and inline arrays;
     `when` matching (`Foo ->` / `is Foo ->`); default `equals`/`hashCode`/`toString`; change
     `Enum.entries` type from `Array<E>` to `ImmutableArray<E>`; LSP/doc/fmt.
   - Lowering (`compiler/lowering/`): emit `class ... immortal 1 [init ...]`, `const.obj`; migrate
     `error object` (`immortal 1`) and `enum class` (`immortal N init E::__init`, `const.obj E, k`,
     `const.entries E`) onto the unified mechanism.
   - End-to-end compiler, runtime, and GC-stress tests; update `docs/language/reference.md`,
     `docs/language/language.md`, `docs/internals/ir.md`, `docs/internals/image.md`, `docs/changes.md`.
3. **O3 — Zero-byte & compact storage flattening**
   - `TypeTable` / `ClassLayout` / `ValueLayout` / `Array` flattening for `N = 1` (0B / 1B) and
     `N = 2..255` (1B / 1B, plus 2B for `N > 255`); `FnBody::ref_map` exclusion for all immortal
     classes; zero-byte generic struct support.
   - `BodyCompiler` (`heap.cpp`, `wide.cpp`, closures) + shared-generic-code pool slots for
     flattened arrays, fields, structs, captures, and `byref`s.
   - Tests: `Array<Foo>` / `Array<Foo?>` / `Array<Op>` / `Array<Op?>` sizes & semantics (stateless
     and mutable), `ArrayList<Foo>`, `HashMap<String, Foo>`, `Result<Foo, Err>`, `Pair<Foo, Bar>`,
     `Pair<Foo, Bar>?`, `Op.entries` (`ImmutableArray<Op>`), shared generic code deduplication,
     lazy-init non-triggering on `allocArray`/`defaultValue`, and `KIT_GC_STRESS=1`.
