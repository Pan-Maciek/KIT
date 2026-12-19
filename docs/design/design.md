# kit execution model: design principles

Status: agreed principles (2026-12-10, revised 2026-12-19). This records *why* the runtime is shaped the
way it is. Specs live in [ir.md](../internals/ir.md) (IR), [memory.md](../internals/memory.md) (object model, GC),
[image.md](../internals/image.md) (images), [jit.md](../internals/jit.md) (tiers),
[errors.md](errors.md) (error model), [constraints.md](constraints.md) (constraints and generic math),
[structs.md](structs.md) (value types) and [roadmap.md](../roadmap.md) (status and order).

## 1. What the JIT is for

kit apps are **self-contained, closed-world executables** (see the README). The JIT is not there for
portability. It exists to make **hot paths** faster. Everything else can stay in unoptimized code.

- **The bytecode is a high-level compiler IR that ships with the app.** It is the middle end of a
  whole-program compiler, and the JIT finishes the job at runtime with a profile in hand. It does not
  need to be a neutral, minimal instruction set.
- **Closed world in both run modes.** All modules are known at link time. Code loads lazily within that
  fixed program, and the modes differ in how much is precomputed (§5), never in semantics.
- **Everything the compiler can know ahead of time should reach the JIT**, along with profiles from
  training runs.

### Tiers: no interpreter

Every function that runs, runs as machine code compiled for it. There is no interpreter: T0 is a template
compiler with separate code per function. Behaviour is pinned by recorded outcomes (`tests/expected/vm`).

| tier | collects | produced |
|---|---|---|
| **T0** | call and loop counts | by `kit build`, otherwise on first call |
| **T1** | T0 plus receiver types and branches | at runtime, for warm functions |
| **T2** | nothing, only guards | at runtime, for hot functions; speculative and optimizing |

- T0 is the fallback: anything without better code runs it.
- All tiers share one frame and slot layout, so switching tiers needs no frame conversion.
- A failed T2 guard deoptimizes: the current call finishes in baseline code, and later calls go to T1,
  which gathers a fresh profile before T2 is built again.

Details: [jit.md](../internals/jit.md).

## 2. The IR: lower syntax, never lower meaning

> Desugar what the JIT would never want back. Keep what the JIT would otherwise have to rediscover.

**Kept as first-class ops or type information:**

| in the IR | why the JIT cares |
|---|---|
| `call.iface` naming the declared trait method, including generic trait methods | devirtualization, inline caches keyed by method ([ir.md](../internals/ir.md#trait-interface-dispatch)) |
| generic type parameters and instantiations | choosing when to specialize; reified type tests |
| lambdas and closures as `closure.new` / `closure.call`, not anonymous classes | inlining a lambda into `map`, `forEach`, `Array(n) { }` |
| nullability at every depth, and optional primitives and structs (`opt.*`) | unboxed nullable values, check elision ([ir.md](../internals/ir.md#optional-values)) |
| `readonly` fields and immutable arrays | load elimination, no defensive copies |
| `byref<T>` and `ref.*` ops; no `span.*` or `struct.get` / `struct.set` | aliasing, GC correctness, bounds-check elimination ([ir.md](../internals/ir.md#structs-and-byrefs)) |
| boxing as `new` plus field ops, with a verified `box` link; no `box` / `unbox` instructions | escape analysis, scalar replacement |
| `new`, `array.new` with profile sites | escape analysis, pretenuring |
| `switch` terminator and `trap` | dense jump tables, clean dead paths |

**Still lowered:** `?.`, `?:`, `!!`, `when`, `&&` / `||`, string templates, default and named arguments,
smart casts (already checked by Sema), property syntax.

**The limit on "high level":** the IR stays a typed register machine (non-SSA, see ir.md). Every op needs
a T0 template. Richer ops, yes; an AST, no. The binary encoding is a base opcode plus a modifier byte and
variable-length operands ([ir.md](../internals/ir.md#in-memory-encoding)).

Planned ops (`indy` call sites, the prefix type spelling, checked arithmetic) are in
[ir.md](../internals/ir.md#planned-extensions-not-implemented).

## 3. Generics: reified always, specialized when it pays

- **Reification is a semantic guarantee.** Type tests, allocation and reflection use the exact closed
  type, including in shared code. `List<String>`, `List<String?>` and `List<Int>` have distinct type
  descriptors (MethodTables). Nothing is erased semantically.
- **The compiler selects the declaration; the [linker](modules.md#structured-linking) binds it.** Module,
  owner, name and open signature identify an overload. Shared code receives the exact generic context
  through the resolved body ID, including method type arguments.
- **Sharing:** code is shared between instantiations when the compiled bytes are the same, which is the
  case for reference arguments. Sharing never grants a conversion
  ([jit.md](../internals/jit.md#shared-generic-code)). T2 uses per-instantiation profiles. The build
  enumerates reachable instantiations and precompiles them.

### Invariance

**Decided (2026-12-13).** Generic classes, interfaces and arrays are invariant, including read-only
views. Function types require exact parameter and result types. There is no declaration-site or
use-site variance.

Suppose `Dog` and `Cat` implement the trait `Animal`:

- `ArrayList<Animal>` can hold both. Each `add` accepts an `Animal`.
- `ArrayList<Dog>` is a `List<Dog>`, not a `List<Animal>`. Giving a caller a `MutableList<Animal>` alias
  would let it insert a cat into a list of dogs. The same rule holds for `List` even when an operation
  only reads.
- Write `fun <T : Animal> feedAll(xs: List<T>)` to accept either list without changing its element type.

The same rule covers [nullability](../language/nullability.md#contract): a `String` can be passed as
`String?`, but `List<String>` and `List<String?>` cannot substitute for one another. Revisit variance only
if a concrete API cannot be expressed well with invariant types and bounds.

### Checked once

kitc type-checks each generic declaration once against its bounds and lowers generic IR directly. An
instantiation is a type-level substitution. Bodies are never cloned per instance. On a value of type `T`
only what its bound gives is allowed, plus `==`, `!=` and `hashOf`. Code that depends on per-instance
checking is an error, as in Kotlin.

### Generic dictionaries and capabilities

Keep three questions separate: *which exact type is `T`*, *what representation does the method require*,
and *which operations does its contract permit*. Identical storage does not imply identical operations:
`Int` and `UInt` share a load but not a signed comparison.

A shared body gets a **generic dictionary** for the exact metadata and operations it needs, selected by
the exact body ID. Resolve known entries at build time and the rest on demand. Keep `ArrayList<String>` and
`ArrayList<String?>` shared by default. A separate non-null implementation is worth considering only for a
hot method with a measured benefit and a proven non-null contract.

### Named constraints and generic math

Named constraints, implicit traits and generic math are decided in direction but not implemented:
[constraints.md](constraints.md).

### Generic virtual and interface methods

Trait methods may declare their own type parameters. Dispatch uses a per-MethodTable array indexed by
(declared method, closed type arguments), shipped
([ir.md](../internals/ir.md#trait-interface-dispatch)).

## 4. Values, memory and the GC

### Value types and byrefs

kit follows C#: classes, `struct`, `readonly struct` and `ref struct`, with the layout in
[memory.md](../internals/memory.md). Byrefs are in: `ref` locals and parameters make `pts[i].x = 5` mutate in
place, and let `Span<T>` and friends avoid allocation.

- **A byref is `(base ref, byte offset)`**, two slots. **There are never interior pointers into the GC
  heap**, so the moving, concurrent GC never resolves one. Native memory uses a null base and an absolute
  offset.
- **Packed struct locals.** Struct locals use the same byte layout as heap fields and array elements, so
  `byref<Point>` is uniform whether it points to a local, a field or an element.
- Byrefs follow ref-struct rules: never stored on the heap, never captured, never boxed. The type checker
  enforces C#-like escape rules.
- The JIT may cache `base + offset` as a raw address **between safepoints** only.

### Allocate less

- Language: structs, spans, byrefs, immutable arrays (no defensive copies), `StringView`.
- Build time and JIT: escape analysis and scalar replacement on hot paths, helped by allocation-site
  profiles and, possibly, per-function escape summaries in the image.
- Measure allocations and calls separately, and preserve shared mutable captures, evaluation order and
  exceptions. A missed optimization must never change program behavior.

### Function effects: infer first

Start with compiler-inferred facts, not required annotations or an ownership system: whether a call may
mutate or retain each argument, and whether its result is fresh or aliases an input. Use a guarantee at a
virtual call only if every possible target provides it. Treat unknown behavior conservatively. Optional
compiler-checked contracts are a separate proposal: [proofs.md](proofs.md).

### GC: a ZGC-style collector

The target is a region-based collector shaped like ZGC: concurrent mark and relocation, load barriers with
colored pointers, and sub-millisecond pauses. Generations come in ZGC form later.

**Barrier contract (every tier):** every heap ref load and store goes through the barrier hooks, in compiled
code and in runtime C++ alike. Loads go through `load_ref` and stores through `store_ref`
([src/runtime/heap.h](../../src/runtime/heap.h)). Registers, frame slots, globals and handles hold plain
addresses and need no barrier; they are fixed up at safepoints and handshakes. A concurrent collector needs
real OS threads for GC workers, and safepoint polls double as handshakes.

Staged path. Each stage keeps the IR and the JIT contract unchanged:

| stage | state |
|---|---|
| 1. GC v2: generational, parallel, stop-the-world (copying young collections, card table, mark-compact full collections) | shipped ([memory.md](../internals/memory.md#5-gc-v2-generational-parallel-stop-the-world)) |
| 2. Regions: small, medium and large regions; large objects do not move | planned |
| 3. Concurrent mark: GC threads mark while mutators run; the load barrier marks through | planned |
| 4. Concurrent relocation: colored pointers, per-region forwarding, self-healing loads | planned |
| 5. Generational ZGC form: remembered sets from the store barrier, pretenuring from allocation-site profiles | planned |

## 5. Two run modes, one semantics

| | **dev**: `kit run app.kit` | **build**: `kit build app.kit -o app` |
|---|---|---|
| front end | kitc compiles everything to IR in memory | same, at build time |
| world | closed, lazy materialization | closed, lazy materialization |
| precomputed | nothing beyond the IR | static facts, layouts, instantiations, prelinked precompiled code |
| code | T0 on first call | precompiled code for selected methods, T0 for the rest |
| profile | collected live | an embedded training profile, plus live profiling |
| goal | fast edit-run cycle | fast startup, with hot code optimized early |

Precompiled code (relocatable, prelinked, tied to the runtime build and still speculative) is described in
[jit.md](../internals/jit.md#precompiled-code). Dev mode precompiles nothing.

### Reflection and loading

**Fixed module graph, lazy loading.** The linker knows all declarations. Runtime descriptors, MethodTables
and code are materialized as needed. The JIT may generate code for new instantiations of known definitions.
Neither mechanism loads new modules or adds subtypes to the linked program.

**Metadata first, code on demand.** Aim to cover ordinary application use without general runtime
reflection. Reuse the exact type and layout information the JIT and GC need. Field names, annotations and
visibility are additional metadata, not something a GC reference map supplies. The scope of a public
reflection API remains open.

### Build facts and stable identities

Keep the structured declaration key stable across builds. Use separate fingerprints for the exported
contract (dependent recompilation), the implementation IR (stale code and profile detection), and code
generation inputs (shape, ABI, assumptions). Persist profiles by declaration, exact instantiation, IR hash
and site, never by MethodTable addresses, body IDs or slot numbers. A private body edit can invalidate an
inlined caller's machine code without invalidating its source module.

## 6. Decisions that still shape the runtime

- **No finalizers, ever.** Resources are released deterministically (`use { }` / `close()`). Weak references
  are fine.
- **Memory model: Java/C# style.** Racy plain field accesses never tear a reference but promise no ordering.
  Explicit `volatile` and atomics give ordering. The JIT may keep plain field values in registers and reorder
  plain accesses.
- **Overflow: the C# model** (planned): arithmetic wraps by default; `checked` traps. Same in both run modes.
  See [ir.md](../internals/ir.md#planned-extensions-not-implemented).
- **Errors:** two mechanisms, error values and exceptions, decided and shipped. See [errors.md](errors.md).
- **Lambdas escape by default.** Non-escaping closures are an optional later optimization.
- **IR caching in dev mode.** `kit run` caches compiled IR per module, keyed by a hash of the module's source
  and of its dependencies' signatures.

## 7. Open, under discussion

Open design questions and their status live in [roadmap.md](../roadmap.md) (design track). Modules and
packages: [modules.md](modules.md). Union types are a separate future concept, not errors.

## 8. Order of work

Status and the prioritized backlog: [roadmap.md](../roadmap.md).
