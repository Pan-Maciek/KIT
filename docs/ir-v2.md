# IR v2: plan

Status: **plan** (2026-12-10). Step 1 of [design.md](design.md) §6. When a phase lands, its spec moves
into [ir.md](ir.md) and the phase is checked off here. The baseline JIT ([jit.md](jit.md)) is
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
- The **C++ front end is frozen**, and its monomorphized output must stay valid IR v2.
- Image format version 3 (the docs said 2; inheritance had already bumped it). P1 moved it to 4.

## Key design decisions

### D1. Shared generic code uses width-neutral ops, and the interpreter quickens them

A type parameter `T` can be `i32`, `f64`, `bool` or a ref (later also a struct). So shared code
cannot use today's width-typed ops (`field.load.i32` vs `field.load.ref`). IR v2 adds a **`.t`
form** of every op whose operand storage kind depends on `T`: `field.load.t`, `field.store.t`,
`array.load.t`, `array.store.t` and `array.new.t` (globals are never generic). `mov`, calls and
`ret` are already width-neutral because slots are 8 bytes. Comparisons of `T` values go through a
method call (`equals`), as in Kotlin.

**The interpreter quickens per instantiation.** On the first call of a (function, instantiation),
it builds and caches a concrete copy of the body: `.t` ops are rewritten to their concrete width,
type operands are resolved to MethodTables, and the frame's RefMap is computed. That frame info
already lives per function (`FnInfo`), so it moves to per (function, instantiation). After the first
call, shared generic code runs exactly as fast as monomorphized code does today. That matters
because kitc runs on the interpreter until the JIT lands, and it is mostly `HashMap`/`ArrayList` code.

### D2. Generic context

As in design.md §3:
- **Instance methods** of generic classes take their instantiation from the receiver's MethodTable
  (`this.mt->type_args`).
- **Generic functions and generic methods** (`fun <U> ...`) take a hidden first argument: an
  *instantiation descriptor* (a runtime object, not a heap ref). A call names its type
  arguments explicitly: `call identity<i32>(%x)`. Inside generic code, a type argument can mention
  the caller's own `T`, so it is resolved against the caller's context.
- Each `Task::Frame` records its instantiation, so the GC picks the right RefMap. The frame already
  stores `ref_map` directly, so this is the pointer it uses.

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
  nullability is recorded, but tiers treat it as a hint until the front end proves "no read before
  initialization". Monomorphized IR from the frozen C++ front end must stay valid. *As built
  (P1):* no pass is needed, because the C++ `Type` constructors default to nullable, so the C++
  front end's output is all-nullable as it is built (see ir.md "Nullability").

### D4. Sites

kitc emits `!site N` on every `new`, `array.new.*`, `call*`, `box` and (later) `closure.new`. The ids
are unique per function. Profiles key them by (function IR hash, site), so they don't have to be
module-unique (design.md §5).

### D5. Byrefs need non-moving Task stacks

A byref to a local register is `(null, absolute address of the slot)`, so slot windows must
never move. *Done early:* the fixed-capacity, non-moving Task stacks landed with the baseline JIT
(jit.md phase J1), which needs them too.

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
   point at; image version 5. Tests: `tests/test_generics.cpp` (containers over `i32`, `f64`,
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
   - **MethodTables ignore the nullability of type arguments** (as P1 decided for arrays):
     `Box<String?>` and `Box<String>` share one MT, so `is.type` cannot tell them apart. The IR
     keeps the nullability; type arguments are invariant statically, nullability included.
   - **`T?` is always a reference.** Instantiating it with a primitive (`Opt<i32>` with a `T?`
     field) is a runtime error when the MT or body is built, until nullable primitives (boxed,
     P4) exist. `.ref` ops are used for `T?` storage, and for a `T` with a (ref) bound; `.t`
     only for an unbounded `T`.
   - **`default`** takes its type from the destination (`%d = default`, like `array.new`), and
     gives null for non-null refs and for a `T` instantiated with one. That is the documented
     escape for clearing slots (`defaultValue<T>()`); such values are a hint, like loads from
     fields and elements.
   - **Definite assignment covers non-null ref and `T` registers only.** The frozen C++ front end
     reads never-written primitive and nullable registers on paths that are dead at runtime
     (after exhaustive `when`s and `npe` blocks); for those types the zero is a valid value, so
     the check would only reject sound code. kitc now writes its dead-path registers with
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
   - **Runtime extension: `eq.t` / `hash.t` and class hooks.** std's `ArrayList.indexOf` and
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
   - **Byte type arguments** are `i32` in the IR (registers cannot be `u8`). A `Byte` field or
     array element typed by `T` would not line up with `u8` storage. No code does this.
   - Result: kitc's own IR (self-compile) shrank from 1179 functions / 56929 lines to 604 / 42633,
     with no `.G.` clones. The self-compile time (Release) went from 1.39 s to 1.27 s with the
     C++-built kitc, and is 1.27 s with the kitc-built (generic IR) one.
4. **[x] P3: Lambdas and closures.** (Split into P3a runtime/IR and P3b front end/stdlib.)
   - **[x] P3a: Closures in IR, image v7, runtime/GC, interpreter, and baseline JIT.** Done (2026-12-10);
     the spec is in [ir.md](ir.md) ("Closures") and [image.md](image.md) (version 7). Added
     `ref<fn<(...) -> R>>` (`RefType::Kind::Func`), `Function::captures`, `closure.new` /
     `closure.cap` / `closure.call` (`%env: ref` as parameter 0; 0-capture image-heap singletons),
     `ClosureObject` + per-closure `MethodTable` layouts with `ref_runs` and `is.type`/`cast`
     support, interpreter quickening/instantiation, and baseline x86-64 JIT codegen.
     Tests: `tests/test_closures.cpp` (round-trips, image v7 corruption checks, verifier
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
     `tests/test_front.cpp`, and `bootstrap/kitc.kir` promoted.
5. **[ ] P4: Structs and byrefs.** The fixed-capacity Task stacks (D5). Language: `struct`, `readonly
   struct`, `ref` locals, parameters and returns, with escape rules. IR: struct types that occupy
   N consecutive slots in a frame, struct copy, field access on struct registers, flat structs in
   fields and arrays, `box`/`unbox` with sites, and `byref<T>` (two slots) with `ref.field`,
   `ref.elem`, `ref.local`, `ref.load.*` and `ref.store.*` through the barriers. Generic `T` can be a
   struct, so frame layout becomes per instantiation (D1 already caches that).
   **`eq.t` / `hash.t` and the class `equals` / `hash` hooks are replaced by a constrained
   call on a type parameter** (like .NET's `constrained.` prefix), e.g. `call.t T.equals(%x, %y)`.
   The runtime resolves it per instantiation: a primitive becomes the concrete op (`eq.i32`,
   `hash.i32`), a class becomes a virtual call to its real `equals` / `hashCode` methods, and a
   struct becomes a direct call with no boxing. This one op covers any method from `T`'s bound
   (`compareTo`, `toString`, ...) instead of one op and one hook kind per method. The hooks go away;
   `equals` / `hashCode` become ordinary methods. This part is pulled forward (see "Equality"
   under Decisions).
6. **[ ] P5: Spans and friends.** `Span<T>`, `ReadOnlySpan<T>`, `ImmutableArray<T>` and `StringView`
   (memory.md), as ref structs built on P4. Bounds-checked span element access as one op.
   String templates lowered to a `string.concat` intrinsic. `val` fields and `readonly struct`
   marked readonly in the IR.
7. **[ ] P6: Source positions, unsigned types, checked arithmetic** (design.md §6). Independent of
   P3–P5 and can run alongside them. Source positions: file/line/column per instruction in a
   compact side table, carried in the image, and used in stack traces. Unsigned primitives
   (`UByte`, `UShort`, `UInt`, `ULong`) with their own div/rem/compare/conversion ops. Overflow-checking
   variants of `add`/`sub`/`mul` and of narrowing conversions, with `checked(expr)` / `checked { }` in
   the language.

Not yet decided, and needed before the phase noted (design.md §7): the **error model**, which shapes
calls in the IR (P3 and the JIT; the representation of error values is undecided, and the leaning
for exceptions is zero-cost unwinding into cleanup and handler blocks); and **`T?`
for a struct `T`** (P4).

## Decisions (2026-12-10)

- **`.t` ops**: confirmed (D1).
- **Nullable primitives (`Int?`)** are **boxed for now**: `Int?` is a `ref` to a boxed `Int`, using
  `box`/`unbox` with sites (P4; until then Sema keeps rejecting them). Later they may become a struct
  with a has-value marker (like C#'s `Nullable<T>`), so keep `box`/`unbox` the only place that
  knows the representation.
- **MethodTables ignore nullability (P1).** `Node?[]` and `Node[]` share one MethodTable. The IR keeps
  nullability everywhere, as design.md §6 requires, but runtime type tests (`is List<String?>` vs
  `is List<String>`) cannot tell the two apart. Revisit in P2a if reified generics need the difference.
  *P2a kept this* for type arguments too (`Box<String?>` and `Box<String>` share one MT).
- **Equality (agreed 2026-12-11; partly implemented: `operator fun equals` through the hooks;
  `Any`'s methods, `call.t` and the `NaN` rule are not).** It no longer waits for P4: the
  constrained call (`call.t`, see P4) is pulled forward and built with it.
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
