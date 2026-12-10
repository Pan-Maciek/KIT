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
- Image format version 2. IR v2 modules need version 3.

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
  initialization". Monomorphized IR from the frozen C++ front end is made valid by one
  load-time pass that marks every ref type nullable.

### D4. Sites

kitc emits `!site N` on every `new`, `array.new.*`, `call*`, `box` and (later) `closure.new`. The ids
are unique per function. Profiles key them by (function IR hash, site), so they don't have to be
module-unique (design.md §5).

### D5. Byrefs need non-moving Task stacks

A byref to a local register is `(null, absolute address of the slot)`, so slot windows must
never move. The fixed-capacity Task stacks from the paused JIT work (`git stash`: "WIP baseline
JIT: fixed-capacity Task stacks") land in P4. They also support the JIT later.

## Phases

Every phase keeps the Debug and `build-asan` builds green, keeps the kitc parity suite and
`self_host_bootstrap` passing, and ends with ir.md, language.md and this doc updated.

1. **[ ] P1: Sites and nullable ref types.** Small and self-contained.
   `ref<T?>` in the type system, parser, printer, verifier, image and builder. The load-time
   "all nullable" pass for C++-front-end modules. `nonnull`. kitc emits nullability and `!site`
   ids. The image moves to version 3.
2. **[ ] P2a: Generic IR in the runtime.** Type parameters and bounds in `Function`/`ClassInfo`,
   instantiated ref types, the `.t` ops, call type arguments, instantiation descriptors, lazy
   per-instantiation MethodTables and layouts, interpreter quickening (D1), the per-instantiation
   RefMap in frames, verifier rules for generic code, and image support. Tested with hand-written
   `.kir` (generic containers over `i32`, `f64` and refs, bounded calls, reified `is.type`/`cast`,
   GC stress with mixed instantiations).
3. **[ ] P2b: kitc stops monomorphizing.** Sema type-checks each generic declaration once against
   its bounds. Instantiation stays a type-level substitution, and it no longer clones bodies.
   Lower emits generic IR. Parity: every test produces the same output as the C++ front end (which
   still monomorphizes). The bootstrap fixed point holds. Performance check: kitc self-compile time
   (Release) stays within 10% of today's 1.47 s.
4. **[ ] P3: Lambdas and closures.** Language: function types `(A) -> R`, lambda literals, `it`,
   trailing lambdas, `Array(n) { }`, and std `forEach`/`map`/`filter`. IR: `closure.new fn, %captures...`
   (with a site) and `closure.call %c(%args)`. Captured `var`s go into a heap cell, as in Kotlin's
   `Ref`. Function types are generic over parameter and result types, which is why this comes after P2.
5. **[ ] P4: Structs and byrefs.** The fixed-capacity Task stacks (D5). Language: `struct`, `readonly
   struct`, `ref` locals, parameters and returns, with escape rules. IR: struct types that occupy
   N consecutive slots in a frame, struct copy, field access on struct registers, flat structs in
   fields and arrays, `box`/`unbox` with sites, and `byref<T>` (two slots) with `ref.field`,
   `ref.elem`, `ref.local`, `ref.load.*` and `ref.store.*` through the barriers. Generic `T` can be a
   struct, so frame layout becomes per instantiation (D1 already caches that).
6. **[ ] P5: Spans and friends.** `Span<T>`, `ReadOnlySpan<T>`, `ImmutableArray<T>` and `StringView`
   (memory.md), as ref structs built on P4. Bounds-checked span element access as one op.
   String templates lowered to a `string.concat` intrinsic. `val` fields and `readonly struct`
   marked readonly in the IR.

## Open questions

- **When does the JIT start?** design.md §6 puts all of IR v2 before the JIT. Alternatively, the JIT
  could start after P2b (or P3) with only the struct and byref *specs* in place, since kitc's
  speed depends on generics, not on structs. That would get the C++ front end deleted sooner.
- **The `.t` ops vs. quickening only.** The interpreter could instead quicken from type information
  alone, keeping one op per family and dispatching on the register's type. `.t` ops are more explicit
  in text and easier to verify, which is why the plan proposes them.
- **Nullable primitives (`Int?`)** need boxing. Leave them out of IR v2, or design them together with
  `box` in P4.
