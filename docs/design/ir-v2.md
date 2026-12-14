# IR v2: plan

Status: **plan** (2026-12-10). Step 1 of [design.md](design.md) §6. When a phase lands, its spec moves
into [ir.md](../internals/ir.md) and the phase is checked off here. The baseline JIT ([jit.md](../internals/jit.md)) is
revised against the result.

Goal: the IR becomes the high-level compiler IR described in design.md §2. It carries generics,
closures, value types and allocation/call sites, so later tiers do not have to rediscover them. It
stays a typed, non-SSA register machine. Every op has a direct interpreter implementation and could
have a template in the baseline JIT.

## Where we start

- **Generics** exist in the language (classes, interfaces, functions, bounds; primitive arguments
  such as `Node<Int>` are allowed). kitc's `Sema.k` **monomorphizes** them: it clones each template
  per instantiation (`instantiateClass` / `instantiateFun`, mangled names). The IR has no type parameters.
- **No lambdas, structs, spans or byrefs** in the language yet (language.md, "Not supported yet").
- **`!site N`** exists in the IR text and `Instr::site`, but no front end emits it.
- **Nullability** is not in IR types: `ref<T>` may always be null.
- Image format version 3 (the docs said 2; inheritance had already bumped it). P1 moved it to 4.

The interpreter this plan speaks of was removed on 2026-12-11; the same quickening now happens in
the VM (`src/vm/vm.cpp`) and the JIT compiles its result.

## Key design decisions

### D1. Generic IR uses width-neutral ops, and the VM quickens them

A type parameter `T` can be `i32`, `f64`, `bool` or a ref (later also a struct). So shared code
cannot use today's width-typed ops (`field.load.i32` vs `field.load.ref`). IR v2 adds a **`.t`
form** of every op whose operand storage kind depends on `T`: `field.load.t`, `field.store.t`,
`array.load.t`, `array.store.t` and `array.new.t` (globals are never generic). `mov`, calls and
`ret` are already width-neutral because slots are 8 bytes. Comparisons of `T` values go through a
method call (`equals`), as in Kotlin.

**The VM quickens per instantiation.** It builds and caches an `FnBody`: `.t` ops become
concrete, type operands resolve to MethodTables and the frame's RefMap is computed. This
does not require a separate machine-code copy for each `FnBody` (D2).

### D2. Generic context

**P3.5 decision:** [structured linking](modules.md#structured-linking) precedes
[sharing code between instantiations](../internals/jit.md#shared-generic-code). kitc emits
open generic KIR and names the statically selected declaration, never a shape.
Canonical calls use `[module]`, `<type arguments>`, `[declared parameter types]`
excluding the receiver, and `(registers)`, e.g. `call.virt [io]Writer::append[ref<String>](%writer, %text)`.
Use `[]` even for zero parameters. The linker assigns slots; the receiver's
MethodTable selects the implementation and its declaring instantiation.

Pass the resulting body ID as hidden runtime context to shared code, not as a Kit argument.
It selects the exact `FnBody` for type-dependent operations and the frame's RefMap.
Use its indexed side tables as a [generic dictionary](design.md#generic-dictionaries-and-capabilities).
Resolve entries against the declaring type and method arguments, not the shared shape.
Prepopulate known targets and type descriptors at build time; cache lazy resolutions.
For example, the shared `ArrayList<T>` constructor must allocate the exact `Array<T>`
before the first insertion.

For [named constraints](design.md#named-constraints-and-generic-math), verify a
constrained call against the member's declaring class or interface, not the name
of the composed constraint. For an implicit interface, check the [exact substituted
signature](design.md#structural-matching) before binding the operation in the
dictionary. A shared ABI or code shape is not a signature match. Preserve virtual
dispatch for overridable members and unboxed calls for inline receivers. Explicit
and inferred conformance must lower equivalently. An explicit promise must not
introduce a distinct runtime type, slot or code shape.

#### Type shapes in runtime KIR

Not implemented: [sharing](../internals/jit.md#shared-generic-code) compares compiled code, so it needs no shape
spelling. This section is the earlier design.

`T` in today's KIR (`$T` in [D7](#d7-prefix-types-and-nullability)) names a generic
parameter. `#T` describes what a shared implementation needs to know about its
representation. MethodTables keep exact type arguments even when their methods
share code. Reserve `#` for the runtime's specialized
KIR dialect and its dumps. It cannot start a Kit identifier; kitc must never emit
shape operands. Ordinary `.kir` input and module types must reject them. A shape is
not a type argument for substitution, a cast target or a type visible to reflection.

Planned runtime KIR spellings:

- `ArrayList<#T{ref}>::get[i32]` — the first P3.5 shape. Load a managed reference, whether
  `T` is `String`, `String?` or `User`. No non-null assumption.
- `ArrayList<#T>::size[]` — no dependence on `T`'s representation, provided the receiver
  field offset and call ABI agree. Bare `#T` does **not** imply pointer-sized storage.
- `ArrayList<#T{scalar, size=4}>::get[i32]` — one raw load for `Int` and `UInt`.
  Operations sensitive to signedness can require `#T{scalar, size=4, signed}` or
  `#T{scalar, size=4, unsigned}` instead.
- `ArrayList<#T{ref, nonnull}>::indexOf` — a possible refinement once non-null reads are
  guaranteed. A profile alone cannot prove non-nullness.
- `HashMap<String, #V{ref}>::get` — specialize the key while still sharing across
  compatible values. `HashMap<#K{ref}, #V{ref}>::get` shares both independently.
- `ArrayList<#T{struct, size=8, align=8, refs=none}>::get` — a future layout shape.
  Size, alignment and reference offsets are in **bytes**: `size=8` means 64 bits.
  `refs=[0]` would indicate a managed reference at offset zero, not a reference-free
  layout. Size alone never proves compatibility.

Only `#T{ref}` is needed for the first sharing pass. Keep unsupported arguments exact.
The parameter name in a dump identifies its declaration slot, not a nominal shape name.
The [precompiler and lazy JIT](../internals/jit.md#shared-generic-code) would derive and validate
shapes per method from the body and its closed arguments. A shape in an implementation
dump cannot select an overload or assert that an optimization is safe.

### D3. Types in IR v2

- Type parameters as types: `T` (in a class or function header: `class ArrayList<T>`,
  `fun identity<T>(%x: T): T`), with optional bounds (`T: ref<Getter<i32>>`) that the verifier uses
  for calls on `T`.
- Instantiated class types: `ref<ArrayList<String>>`, `ref<HashMap<String, i32>>`. Each
  instantiation gets its own MethodTable (reified: `is.type %a, ref<List<String>>` is exact). MTs are
  created lazily and cached. `kit build` can prebake the reachable set later (design.md §5).
- **Nullability:** `ref<T?>` (may be null) vs `ref<T>` (never null). **Recommendation:** the verifier
  enforces it on registers (only nullable registers take `const.null`; going from nullable to
  non-null needs a checking op, `nonnull %a`, which traps like `!!`). Field and array element
  nullability is recorded, and since [N4](../language/nullability.md#n4-make-non-null-reads-trustworthy)
  a load into a non-null register checks it. *As built (P1):* no pass was needed, because the C++ `Type` constructors then
  defaulted to nullable (see ir.md "Nullability"; since P3.5 they are non-null).

### D4. Profile sites (revised 2026-12-12)

Originally `Instr` carried a 4-byte `site` field on every instruction (`!site N`). Within a
[versioned instantiation](design.md#build-facts-and-stable-identities), profileable sites (`new`, `array.new`,
`call*`, `closure.new`, `br`, `is.type`, `cast`, `indy`) can be numbered deterministically in
instruction order — or recorded in a sparse side table alongside source positions — removing the
4-byte tax from every `Instr`.

### D5. Byrefs, packed struct locals, and non-moving Task stacks

A byref to a local is `(null, absolute address of the local)` inside the non-moving Task stack
(already landed in J1). So that a `byref<Point>` has the **same field offsets** whether it points
to a local (`ref.local`), a class field (`ref.field`), or an array element (`ref.elem`), struct
locals in baseline T0 use the **same packed byte layout** as heap structs (not 1-field-per-64-bit-slot
scalarization). T2's SSA pass scalarizes non-address-taken structs (SROA).

### D6. Orthogonal x86-style binary encoding (decided 2026-12-12)

`Op` (`uint8_t`) was at 220/256 opcodes because storage and arithmetic types were baked into the
enum. Before adding P4/P5/P6/volatile/error ops:
- **Base opcode + modifier/prefix byte:** collapse per-type memory ops (`field.load`, `field.store`,
  `array.new`, `array.load`, `array.store`, `global.load`, `global.store`, `ref.load`, `ref.store`)
  and parameterized ops into orthogonal base opcodes + a modifier/prefix byte (width/type, signedness,
  immediate mode, overflow-checked, volatile). This also removes the `.t` special case (the register
  or member `Type` drives quickening). **Landed 2026-12-12:** `Instr::mod` holds the `TypeKind`
  spelling, `Op` is 80 base opcodes, and the text format is unchanged (the typed mnemonics are
  spellings of base + modifier).
- **Compact variable-length `.kimg` bytecode stream:** emit x86-inspired compact instructions
  (`[prefix?] [op] [mode/flags] [regs] [imm8/32/64]`) instead of fixed 22-byte records.
  **Landed 2026-12-12:** one-byte base opcode (bit 7 = modifier byte follows), then LEB128
  register, block, side-table and immediate operands, with a byte length per block.
- **Compact in-memory `Instr`:** drop `site` and use 32-bit `imm32` + a per-function 64-bit constant
  pool so `sizeof(Instr)` shrinks from 24 bytes to 16 bytes (or less).

### D7. Prefix types and nullability

**Decided 2026-12-13, partly implemented:** optional primitives and the `opt.*` ops exist in the IR,
image and runtime, spelled `i32?` ([ir.md](../internals/ir.md#optional-values)), and kitc lowers
`.k`'s `Int?`, `Point?` and `T?` to them; the prefix spelling is still to do.
[IR today](../internals/ir.md#reference-types) remains the grammar for the current compiler and
bootstrap seed. First [restore exact runtime
identity](../language/nullability.md) without changing the text format.

Use the same type syntax in signatures, registers, fields and nested type arguments.
`ref`, `struct`, `byref` and `opt` are prefix tags. Reserve `<...>` for generic
parameters and arguments. Once [structured linking](modules.md#structured-linking)
retires `$`-mangled overload names, write `$T` at both declaration and use sites.
`%x` marks a value register; `#T` remains a [runtime shape](#type-shapes-in-runtime-kir).

```text
fun lookup<$K, $V>(%map: ref Map<$K, $V>, %key: $K): opt $V
fun read<$T: ref Any>(%box: ref Box<$T>): $T
fun apply<$T>(%f: opt ref fn($T) -> $T, %x: $T): $T

ref Array<opt ref String>       ; non-null array, nullable elements
opt ref Array<ref String>       ; nullable array, non-null elements
ref Map<ref String, opt struct Point>
byref struct Point
```

- `ref T` is a non-null reference to a nominal type named `T`, never a type
  parameter. Bare `ref` is the untyped non-null reference. Do not infer `ref`
  inside `<...>`. Resolve `$T` against the enclosing parameter list; an unbound
  `$T` is an error, not a class name.
- `opt` applies to the complete following type. It may qualify a reference, primitive,
  struct or type parameter, not `void` or a `byref`. Print it at most once and never
  print `?` in D7 IR. Source `.k` keeps `T?`.
- Keep `Type::nullable` and extend it to value types. `$T` stands for the exact
  argument, which may already be nullable. Substitution of `opt ref String` for
  `$T` in `opt $T` yields `opt ref String`, not a second layer. Normalize before
  interning or caching. `opt $T` alone no longer proves a reference representation.

**Optional operations.** Lifting stays implicit in `.k` but is explicit in IR.
`mov`, stores, calls and returns need no hidden payload construction.

- `%n = opt.none` creates absence at the destination's optional type.
- `%o = opt.lift %v` lifts a value to its optional type. For an already optional
  argument this is identity, including on absence. There is no present-null case.
- `%b = opt.is_none %o` returns `bool`, true exactly for absence.
- `%v = opt.unwrap %o` traps on absence and otherwise projects the payload.
  Even when `$T` itself is nullable, unwrapping `opt $T` into `$T` still checks.

Choose layout after substitution: `opt ref String` uses a single pointer (zero is
absent), so lifting a reference changes no bits. Optional primitives and structs
store a presence flag and inline payload, without boxing. Absence is a valid value,
not an uninitialized slot. [N4](../language/nullability.md#n4-make-non-null-reads-trustworthy)
allows checked loads before full initialization proofs are available.

### D8. `switch`, `trap`, `indy`, and generic virtual/interface methods (decided 2026-12-12)

- **`switch %v, default, [k0 -> b0, ...]`** terminator for dense/sparse integer jumps (enums, `Int`,
  `Char`, and the dispatch tail of pattern/`String` switches, as on the JVM) and **`trap`** terminator
  for unreachable/fault paths (replacing `string.len` on null and dummy `ret`s).
- **`indy` (`invokedynamic`)**: call sites backed by a bootstrap method returning a `CallSite`.
  Bind and relink targets within the [fixed module graph](design.md#reflection-and-loading).
  Constant/link-time bootstraps (string concat, pattern/`String` switches, structural `toString` /
  serializers) resolve to direct targets T2 inlines through; mutable `CallSite`s hook into T2's
  deopt/invalidation machinery.
- **Generic virtual/interface methods (done 2026-12-14):** `virtual name<#U>(...)`; `call.virt` /
  `call.iface` name the method's type arguments after the class's, and implementing functions take
  `<this ClassT..., MethodU...>` ([ir.md](../internals/ir.md#virtual-dispatch)). Dispatched through
  a per-MethodTable array indexed by a number for (declared method, closed type arguments)
  ([jit.md](../internals/jit.md)). This replaces the planned global cache plus per-call-site inline
  cache: it costs the same at monomorphic and polymorphic sites and needs no interface scan, for up
  to 4 bytes per MethodTable and pair. A call-site cache can be added if profiles ask for one.

## Phases

Every phase keeps the Debug and `build-asan` builds green, keeps the kitc parity suite and
`self_host_bootstrap` passing, and ends with ir.md, language.md and this doc updated.

1. **[x] P1: Sites and nullable ref types.** Done (2026-12-10); the spec is in ir.md
   ("Nullability", `nonnull`, "Profile sites"). `ref<T?>` in the type system, parser, printer,
   verifier, image and builder; `nonnull`; kitc emits precise nullability and `!site` ids.
   Deviations from the plan:
   - **No "all nullable" pass.** The verifier runs inside `front::compile()` (frozen
     `src/front/`), before any pass outside it could. Instead the C++ `Type` constructors
     (`Type::ref_class()` etc.) return the *nullable* type, so the C++ front end builds
     all-nullable IR by itself, unchanged. Text without `?` is non-null.
   - **Image version 4, not 3**: version 3 was already taken by the inheritance work.
   - `x!!` compiled by kitc now traps with `null reference in 'nonnull'` (was
     `... in 'string.len'`, a lowering artifact; the C++ front end keeps that one).
   - Field, element and global nullability are a hint, and so is the nullability of a
     register read before its first write (the verifier has no definite-assignment check).
2. **[x] P2a: Generic IR in the runtime.** Done (2026-12-10); the spec is in ir.md ("Generics",
   "Definite assignment", `default`). Type parameters (with ref bounds) on classes, interfaces and
   functions; `T`/`T?` and instantiated types (`ref<Box<T>>`) everywhere a type goes; call type
   arguments; the `.t` ops; reified `is.type`/`cast`; lazy per-instantiation MethodTables and
   layouts; per-(function, instantiation) quickened `FnBody`s with their own RefMap, which frames
   point at; image version 5. Tests: `tests/integration/generics.cpp` (containers over `i32`, `f64`,
   `bool` and refs, nested instantiations, generic functions, bounded `call.iface`/`call.virt`,
   dispatch through subclasses of instantiations, reified tests, GC stress, verifier rejections,
   text and image round trips) plus definite-assignment tests in `test_verifier.cpp`.
   Decisions and deviations from the plan:
   - **Methods of generic classes** declare the class's parameters as `this` parameters
     (`fun Box.get<this T>(%this: ref<Box<T>>)`); their instantiation comes from the receiver's
     MethodTable (the ancestor MT of the method's class, so inherited methods work on subclasses
     of instantiations). Other type parameters come from the caller.
   - **The instantiation descriptor is not a register.** In the interpreter it selects the
     callee's `FnBody` (cached per call site, and per MethodTable slot for dynamic dispatch) and
     lives in the frame (`Task::Frame::body`). A JIT may pass it in a register; the IR does not
     fix that.
   - **`call.virt` / `call.iface` name the instantiation of the slot's class** (`call.iface
     Getter<T>.get(%g)`), and class operands name theirs (`new Box<T>`, `Box<T>.value`), so the
     IR states the types and the verifier does not infer them from register types.
   - **Generic virtual methods are not supported yet**: a vtable or interface implementation may
     only have `this` type parameters (no hidden descriptor through dynamic dispatch).
   - **MethodTables keep the nullability of type arguments** ([nullability.md](../language/nullability.md) N1):
     `Box<String?>` and `Box<String>` have distinct MTs, so `is.type` tells them apart. The outer
     `?` on a reference still shares a table (`Box<String>?` is `Box<String>`). The IR
     keeps the nullability; type arguments are invariant statically, nullability included.
   - **`T?` is always a reference.** Instantiating it with a primitive (`Opt<i32>` with a `T?`
     field) is a runtime error when the MT or body is built, until nullable primitives (D7)
     exist. `.ref` ops are used for `T?` storage, and for a `T` with a (ref) bound; `.t`
     only for an unbounded `T`.
   - **`default`** takes its type from the destination (`%d = default`, like `array.new`), and
     gives null for non-null refs and for a `T` instantiated with one. That is the documented
     escape for clearing slots (`defaultValue<T>()`); such values are a hint, like loads from
     fields and elements.
   - **Definite assignment covers non-null ref and `T` registers only.** Primitive and nullable
     registers start zeroed, so the zero is a valid value and the check would only reject sound
     code. kitc now writes its dead-path registers with
     `default` (exhaustive `when` without `else`, the `ret` after a call returning `Nothing`) and
     uses `default` for `defaultValue<T>()` of a non-null `T`, instead of reading never-written
     registers.
   - **Image version 5**: type-parameter types (tag 19), type arguments on class types, type
     parameters and instantiated parents/interfaces on classes and functions, type arguments on
     calls and members.
3. **[x] P2b: kitc stops monomorphizing.** Sema type-checks each generic declaration once against
   its bounds. Instantiation stays a type-level substitution, and it no longer clones bodies.
   Lower emits generic IR. Parity: every test produces the same output as the C++ front end (which
   still monomorphizes). The bootstrap fixed point holds. Performance check: kitc self-compile time
   (Release) stays within 10% of today's 1.47 s.
   Done. Notes and deviations:
   - **Sema.** A generic class has one *definition* `ClassSym` (its type arguments are its own
     `Param` types: `SemTypeKind.Param`, `TypeParamSym`), whose members and bodies are checked
     once. Every other argument list is an *instance* `ClassSym`: its member signatures are
     resolved from the template's type nodes under the arguments. It has no bodies, and its
     inferred property and return types are substituted from the definition's. Generic functions
     and methods work the same way (instance `FunSym`s, lowered as calls of the definition with
     type arguments). Errors while declaring an instance are not reported, because they are the
     definition's errors and are reported there. Exceptions are use-site bound violations and
     "nests too deeply". On a `T` value, only `==`/`!=` and `hashOf` are allowed beyond what its
     bound gives. Code that relied on per-instance checking (say `println(x)` or `x + y` on a `T`)
     is now an error, as in Kotlin. No std or test code did that.
   - **`T?` with a primitive argument.** A type parameter used as `T?` anywhere (types, `null`
     joins, safe calls, `arrayOfNulls<T>`, propagated through generic code that passes its own
     parameters on) cannot be instantiated with a primitive. The error ("nullable type 'Int?' is
     not supported yet") is reported at the use site after checking, not inside the template.
   - **Runtime extension: `eq.t` / `hash.t` and class hooks** (since replaced by `call.t`). std's `ArrayList.indexOf` and
     `HashMap` compare keys with `==` and hash them with `hashOf`, whose meaning depends on the
     type argument. So the IR gained `eq.t` and `hash.t`, the concrete `hash.i32/i64/f64/bool`, and
     class `equals = F` / `hash = F` hooks (ir.md "Equality and hashing", image version 6). The
     interpreter quickens them per instantiation. kitc emits `equals = String.equals` and a
     `hash` hook (the `hashCode()` method, or a `C.__hash` wrapper for a virtual or interface
     `hashCode` and for enum ordinals) only when reachable code uses them. Hash values match the
     monomorphized `hashOf` exactly, so `HashMap` iteration order, and with it the bootstrap
     fixed point, is unchanged.
   - **`nonnull` into an unbounded `T`** from `T?` is now allowed by the verifier (`x!!` and smart
     casts in generic code): `T?` is always a reference, so such a `T` is one too.
   - Result: kitc's own IR (self-compile) shrank from 1179 functions / 56929 lines to 604 / 42633,
     with no `.G.` clones. The self-compile time (Release) went from 1.39 s to 1.27 s with the
     C++-built kitc, and is 1.27 s with the kitc-built (generic IR) one.
4. **[x] P3: Lambdas and closures.** (Split into P3a runtime/IR and P3b front end/stdlib.)
   - **[x] P3a: Closures in IR, image v7, runtime/GC, interpreter, and baseline JIT.** Done (2026-12-10);
     the spec is in [ir.md](../internals/ir.md) ("Closures") and [image.md](../internals/image.md) (version 7). Added
     `ref<fn<(...) -> R>>` (`RefType::Kind::Func`), `Function::captures`, `closure.new` /
     `closure.cap` / `closure.call` (`%env: ref` as parameter 0; 0-capture image-heap singletons),
     `ClosureObject` + per-closure `MethodTable` layouts with `ref_runs` and `is.type`/`cast`
     support, interpreter quickening/instantiation, and baseline x86-64 JIT codegen.
     Tests: `tests/integration/closures.cpp` (round-trips, image v7 corruption checks, verifier
     rejections, zero-capture singletons, mixed/large captures, GC stress, generics, type ops,
     error/stack-trace parity across interpreter & JIT).
   - **[x] P3b: Lambdas in kitc & stdlib.** Done (2026-12-10). Language: function types
     `(A) -> R` / `((A) -> R)?`, lambda literals (`{ a, b -> ... }`, `{ -> ... }`, `{ it }`,
     `_` discard parameters), trailing lambdas, direct & safe calls (`f()`, `obj.cb()`,
     `cb?.invoke()`), `Array(n) { }` and `*Array(n) { }` initializers, and `ArrayList`
     higher-order helpers (`forEach`, `map`, `filter`, `any`, `all`, `none`, `fold`,
     `indexOfFirst`). Captures escape by default; mutable `var` captures are boxed into
     `__kit_cell<T>` heap cells; `return` is local to the lambda and `break`/`continue` cannot
     cross a lambda boundary; function references (`::foo`) remain deferred. Tests in
     `tests/compiler/`, and `bootstrap/kitc.kir` promoted.
5. **[ ] P3.5: IR cleanup, encoding, exact generics, type shapes, prefix types, `switch`/`trap`, GVM and `indy`.**
   - [x] Prune dead C++ frontend compatibility (non-null `Type::ref_*` defaults, drop legacy `Class.member`,
     update verifier/docs). Done 2026-12-12.
   - Orthogonal x86-style binary opcode encoding (D6), drop per-instruction `Instr::site` (D4), and
     shrink in-memory `Instr` (`imm32` + constant pool). `site` and the 16-byte `Instr` landed;
     the base-opcode + `Instr::mod` spelling (80 base opcodes for the 220 text spellings, image
     version 17) and the compact variable-length `.kimg` instruction stream (version 18, LEB128
     registers and immediates) landed 2026-12-12.
   - [x] [Restore runtime nullability](../language/nullability.md) in MTs, generic bodies and host
     boundaries; verify precompiled code (N1–N3). Done 2026-12-13.
   - [x] [Structured linking](modules.md#structured-linking) (L1–L4): module-qualified declarations
     and open signatures, [indexed image metadata](../internals/image.md#structured-linking-metadata),
     dispatch slots assigned at link time. Done 2026-12-14.
   - [x] [Generic code sharing](../internals/jit.md#shared-generic-code): instantiations whose
     code is byte-identical share it, in every tier and precompiled. Done 2026-12-14.
   - [x] [Trustworthy non-null reads](../language/nullability.md#n4-make-non-null-reads-trustworthy)
     (N4): loads into non-null registers are checked, and `default` of a non-null type can only be
     stored. Done 2026-12-14. A proof of initialization that drops the checks is not planned yet.
   - Migrate the parser, printer and kitc to [prefix types](#d7-prefix-types-and-nullability)
     and the four `opt.*` operations. Keep the old seed readable until promotion.
     Enable unboxed `Int?` / `T?` across generics and remove hidden use-site `T?` constraints.
   - Add `switch` and `trap` terminators, generic virtual/interface methods (done),
     and `indy` call sites (D8). Reuse the structured method references from L1–L3.
     `switch`/`trap` landed (IR, VM/JIT and image) and kitc now emits them: a `when` over a
     non-nullable integer, `Char` or `enum` subject with constant conditions becomes one
     `switch` (enum keys are `ordinal`s), and the dead unmatched path of an exhaustive `when`
     without `else` becomes a `trap`. `indy` is left.
6. **[~] P4: Structs and byrefs (CIL model).** Language: `struct`, `readonly struct`, `ref struct`,
   `ref` / `inout` parameters and in-place mutation (`pts[i].x = 5`), with escape rules. IR: packed
   struct layout in frames (D5), flat structs in fields and arrays, `byref<T>` (two slots:
   `(base, offset)`) with `ref.local`, `ref.field`, `ref.elem`, `ref.add`, `ref.from_addr`,
   `ref.load`, `ref.store` (through GC barriers). Keep boxing as ordinary class operations with
   verified metadata linking each struct to its box; see the [struct repair plan](../language/structs.md).
   **No `struct.get`/`struct.set` ops.** Generic `T` can be a struct, so frame layout becomes per
   instantiation (D1 already caches that). Migrate named tuples to `readonly struct`s.
   **Decided 2026-12-12 (first slice):** C# design. Layout by C# attributes: `@StructLayout(LayoutKind.Explicit)`
   on the struct and `@FieldOffset(n)` on each field; sequential layout by default. Offsets and size
   are stored in the IR (`StructInfo`) and the image, not recomputed from field types. Primitive fields
   only (no class references inside a struct yet, so no GC runs). Reading bytes is an in-place view:
   `byref<T>` over a byte array at an offset, as C# `MemoryMarshal`/`Unsafe.As`. So byrefs
   (`ref.local`, `ref.elem`, `ref.field`, `ref.add`, `ref.load`, `ref.store`) are part of the first slice,
   along with `pts[i].x = 5`. First slice is regular mutable `struct` only; `readonly struct` (and C#
   record structs) are deferred.
   **First slice done (2026-12-12):** `struct` with methods, sequential and explicit layouts, struct
   values in locals, parameters, results, class fields and flat arrays, `ref var`, and
   `bytes.asRef<S>(offset)`; IR `struct`/`byref` types with `ref.local`, `ref.field`, `ref.elem`,
   `ref.view`, `ref.load`, `ref.store` (image version 19). Wide bodies can tier up but skip
   inlining, SSA and loop pinning.
   **Then done (2026-12-12):** structs inside structs; structs as type arguments, in function types
   and in closure captures; `equals`, `hashCode` and `toString` from `ValueType`, overridable
   (`call.t` compares and hashes a struct field by field or calls the struct's functions); boxing to
   `Any` / `ValueType`, done by kitc with one hidden class per struct (no `box` / `unbox` ops).
   **Correctness fixes [S1–S4](../language/structs.md#2-correctness-fixes-first) done (2026-12-14).**
   One `ValueLayout` per struct, verified box links and reference fields (non-generic structs;
   `ref.load.ref` / `ref.store.ref`, GC maps and barriers) and generic structs (a layout per
   instantiation, image version 26) done 2026-12-14.
   Left: `ref.add` / `ref.from_addr`, `ref` / `inout` parameters,
   interfaces, `readonly struct` / `ref struct`, tuple migration,
   inlining and SSA for struct functions.
   **Done early (2026-12-11):** `call.t Any::equals` / `call.t Any::hashCode` replaced
   `eq.t`, `hash.t` and the class hooks (ir.md "Equality and hashing"). P4 extends it to
   structs (a direct call with no boxing) and to other methods of `T`'s bound.
7. **[ ] P5: Spans and friends (pure stdlib on P4).** `Span<T>`, `ReadOnlySpan<T>` and `StringView`
   (memory.md) as regular `.k` `ref struct`s / `readonly struct`s built on `byref<T>` and `ref.add`
   — **no `span.*` IR opcodes**. (`ImmutableArray<T>` was done early, as an array type, with
   `ReadOnlyArray<T>`.) Inline `String` bytes into `StringObject`. String templates lowered via
   `indy` / `string.concat`. Definite-initialization proof for `readonly` and non-null `ref` fields.
8. **[ ] P6: Source positions, unsigned types, checked arithmetic** (design.md §6). Independent of
   P4–P5 and can run alongside them. Source positions: file/line/column per instruction in a
   compact side table, carried in the image, and used in stack traces. Unsigned primitives
   (`UByte`, `UShort`, `UInt`, `ULong`) with their own div/rem/compare/conversion ops (done). Overflow-checking
   variants of `add`/`sub`/`mul` and of narrowing conversions (modifier bit in D6), with
   `checked(expr)` / `checked { }` in the language.

Not yet decided, and needed before P4/T2 freeze the ABI (design.md §7): the **error model**, which
shapes calls in the IR and the JIT ABI (likely two-register return for `E!T` + zero-cost task-level
unwinding for panics/exceptions).

## Decisions

### 2026-12-13

- [D7](#d7-prefix-types-and-nullability): use prefix tags and `$T` in text, retain the
  nullable bit internally, and make lifting explicit with `opt.lift`.

### 2026-12-12

- **No `span.*` or `struct.get`/`struct.set` IR ops:** follow CIL — structs and `Span<T>` build on
  `byref<T>` (`ref.local`, `ref.field`, `ref.elem`, `ref.add`, `ref.load`, `ref.store`),
  with `Span<T>` / `ReadOnlySpan<T>` as pure `.k` `ref struct`s. No `box`/`unbox` opcodes:
  use [verified box metadata](../language/structs.md#4-boxing-verified-metadata-ordinary-ir-operations).
- **Packed struct locals in T0 (D5):** so `byref<T>` has one layout for locals, fields, and array
  elements; scalar replacement in T2 is planned.
- **x86-style orthogonal binary encoding (D6) & drop per-instruction `Instr::site` (D4):** base
  opcode + modifier/prefix byte, compact variable-length `.kimg` instruction stream, 32-bit `imm32`
  + constant pool in `Instr`.
- **`ref<T>` (strictly non-null) + flattening `opt<T>` (D7):** supersedes the 2026-12-10 "box `Int?`
  for now" decision. `opt<T>` works for refs (niche pointer), primitives, structs (inline `{bool, T}`),
  and type parameters; `(String?)?` flattens (`opt<opt<T>> == opt<T>`).
- **Generic virtual/interface methods (D8):** supported; dispatch design revised 2026-12-14 (D8).
- **`switch`, `trap`, and `indy` (D8):** first-class `switch` terminator (as in JVM alongside `indy`),
  `trap`, and `invokedynamic`-style call sites.
- **Prune dead C++ frontend compatibility (done):** the C++ `Type` constructors are non-null and the
  legacy `Class.member` syntax is gone.

### 2026-12-10 / 2026-12-11

- **`.t` ops**: confirmed for P2 (D1); to be unified with type-driven memory ops in D6.
- ~~**Nullable primitives (`Int?`) boxed for now**~~: *superseded (2026-12-12)* by unboxed `opt<T>` (D7).
- ~~**MethodTables ignore nullability (P1/P2a).**~~ *Superseded (2026-12-12)* by
  [exact runtime type arguments](../language/nullability.md), implemented: `Box<String?>` and
  `Array<Node?>` have their own MethodTables. An outer `?` still shares a table.
- **Equality (agreed and implemented 2026-12-11; `call.t` was pulled forward from P4).**
  - **`Any`** is the root of all reference types. It has `equals` (identity) and `hashCode`
    (identity hash, kept in the object header). Primitives are not `Any` until boxing exists.
  - A class or interface declares **`operator fun equals(other: ItsOwnName)`**, at most one per
    hierarchy. A subclass inherits it and may override it only if it is `open`; it cannot add
    one with another parameter type. A class that would get `equals` from two places is rejected.
  - The parameter is non-null. `==` handles null itself (`null == null` is true, a null on one
    side is false) and calls `equals` only with two non-null operands.
  - **The compiler generates `equals(other: Any)`** (`other is X && equals(other)`); users do
    not write it.
  - **No cross-type equality.** Types that must compare equal declare `equals` in a common base
    class or interface. `==` on unrelated reference types (`name == "bob"`) compiles and is
    false; a warning may come later. A primitive against a reference stays a compile error.
  - Declaring `equals` without `hashCode` is a compile error. `hashCode` alone is allowed.
  - `===` is identity.
  - **`Double`:** `a == b` is IEEE (`NaN != NaN`). Equality through a type parameter
    (collections) treats `NaN` as equal to `NaN`, so a stored `NaN` can be found.
- **The JIT starts after P2b**, with the struct, byref and span specs settled first (see jit.md).
