# kit execution model: design direction

Status: **agreed direction** (2026-12-10). This document records *why* the runtime is shaped the
way it is and what the next big pieces must respect. The detailed specs stay in
[ir.md](ir.md) (IR), [memory.md](memory.md) (object model, GC), [image.md](image.md) (images
and executables) and [jit.md](jit.md) (the JIT tiers and their plan).

## 1. What the JIT is for

kit apps are **self-contained, closed-world executables** (see the README). The JIT is *not* there
for portability, as it is in the JVM. It exists only to make the **hot paths** faster: the code
that a profile shows is worth optimizing. Everything else can stay in unoptimized T0 code.

Consequences:

- **The bytecode is a high-level compiler IR that ships with the app.** It is the middle end of a
  whole-program compiler, and the JIT finishes the job at runtime with a profile in hand. It
  does not need to be a neutral, minimal instruction set.
- **Closed world in both modes.** Both run modes load the whole program up front, and there is no
  dynamic class loading. The modes differ only in how much is precomputed (§5), never in semantics.
- **Everything the compiler can know or measure ahead of time should reach the JIT.** That means
  static facts at build time and profiles from training runs (§5).

### Execution tiers: T0, T1, T2 (user decision, 2026-12-11)

There is **no interpreter in the execution model**. Every function that runs, runs as machine code
compiled for it. This replaces the 2026-12-10 plan of a HotSpot-style template *interpreter* (one
generic handler per opcode): T0 is a template *compiler*, with separate code for each function.

| tier | code | collects | produced |
|---|---|---|---|
| **T0** | templates, one function at a time, no speculation | call and loop counts | by `kit build`; otherwise on first call |
| **T1** | T0 plus instrumentation | receiver types, branches (done); nulls at type tests (not yet) | at runtime, for warm functions |
| **T2** | speculative: guarded direct calls and pruned branches (done), optimizing (not yet) | nothing, only guards | at runtime, for hot functions |

- T0 is the fallback: anything without better code runs it.
- All tiers share one frame and slot layout (jit.md), so switching tiers inside a running function
  needs no frame conversion.
- A failed T2 guard deoptimizes: the current call finishes in baseline code, and **later calls go
  to T1**, which gathers a fresh profile before T2 is built again. T0 collects no profile, so
  staying there would teach nothing.
- **The C++ `switch` interpreter is gone** (removed 2026-12-11; until then it was the reference
  semantics in `kit`). Behaviour is now pinned by recorded outcomes (`tests/expected/vm`).

## 2. IR v2: lower syntax, never lower meaning

The rule for what the front end (kitc) lowers:

> Desugar what the JIT would never want back. Keep what the JIT would otherwise have to
> rediscover.

**Keep as first-class ops or type information:**

| in the IR | why the JIT cares |
|---|---|
| `call.virt` / `call.iface` naming the declared method (not a vtable load and an indirect call) | devirtualization, closed-world class-hierarchy analysis (CHA), inline caches keyed by method |
| **generic type parameters and instantiations** (§3) | choosing when to specialize; reified type tests |
| lambdas and closures as `closure.new` / `closure.call` (not anonymous classes) | inlining a lambda into `map`/`forEach`/`Array(n) { }` |
| nullability in ref types (`ref<T>` vs `ref<T?>`) | null-check elimination without analysis |
| `val` / readonly fields, `readonly struct`, `ImmutableArray` | constant folding, load elimination, no defensive copies |
| a bounds-checked element access as one op; spans, ranges and counted loops recognizable as such | bounds-check elimination, vectorization |
| `box` / `unbox`, struct copies, `new`, each with a **site id** | escape analysis, scalar replacement, pretenuring |
| byrefs (§4) as a type, not as raw address arithmetic | aliasing and GC correctness |

**Still lowered:** `?.`, `?:`, `!!`, `when`, `&&`/`||`, string templates (to a `string.concat`
intrinsic), default and named arguments, smart casts (already checked by Sema), property syntax.

**The limit on "high level":** the IR stays a typed register machine (non-SSA, see ir.md). Every
op needs a T0 template. Richer ops,
yes; an AST, no.

## 3. Generics: reified always, specialized when it pays

Two separate questions:

- **Reification is a semantic guarantee.** `x is List<String>`, `T::class`, `Array<T>(n)` and the
  default value of `T` work everywhere, including in shared code. Every instantiation has its own
  exact **type descriptor** (MethodTable): `List<String>` and `List<Int>` objects have different
  MTs, as in .NET. Nothing is erased semantically.
- **Specialization is a performance decision** made by the runtime, not the front end. Shared
  (unspecialized) code gets its instantiation through a hidden **generic context**: the receiver's
  MT for instance methods, or an extra hidden argument for generic functions and static members.

The tiers divide the work:

- **T0 compiles each instantiation that runs** (erased type arguments, quickened body; jit.md),
  on first call if the build did not precompile it. A cold instantiation therefore costs a little
  code. Sharing one body between instantiations, to bound that cost, is a possible later change.
- **T2 specializes hot instantiations**, picked from the profile. Reference-type
  instantiations may share one compiled body (.NET's canonical form), unless the profile shows that
  specializing on the exact type would enable devirtualization or inlining.
- **The build step enumerates reachable instantiations** (closed world) and prebakes their
  MethodTables into the image. Polymorphic recursion can make the set unbounded, so lazy
  creation of instantiations at runtime stays as a fallback.

**Consequence for kitc:** `compiler/Sema.k` currently *monomorphizes* (clones generic templates
per instantiation). Under IR v2, the IR carries generic functions and classes and the runtime
instantiates them. Sema still type-checks generic code once against its bounds. The frozen C++ front
end keeps emitting monomorphized IR, which remains valid (it is IR v2 with no type parameters).

## 4. Memory: allocate less, then collect concurrently

### Value types and byrefs

kit follows C#: classes, `struct`, `readonly struct` and `ref struct`, with the layout from
memory.md. **Byrefs are in** (decided 2026-12-10): `ref` locals, parameters and returns, as in C#.
They make `pts[i].x = 5` mutate in place, and they let `Span<T>` and friends avoid allocations
everywhere.

- **A byref is `(base ref, byte offset)`**, two slots in registers and on the stack, exactly like the
  first two fields of a span. **There are never interior pointers** into the GC heap, so the moving,
  concurrent GC never has to resolve one. Native memory uses a null `base` and an absolute offset.
- Byrefs follow the ref-struct rules: never stored on the heap, never captured, never boxed. The
  type checker enforces escape rules like C#'s (`scoped`, no returning a byref to a local).
- The JIT may cache `base + offset` as a raw address **between safepoints** only.

### "Allocate less"

- Language: structs, spans, byrefs, `ImmutableArray` / `ReadOnlyArray` (no defensive copies), `StringView`.
- Build time: closed-world **interprocedural escape analysis**. Its per-function summaries
  ("parameter 0 does not escape", "the result is freshly allocated") go into the image for the JIT.
- JIT: escape analysis and scalar replacement on hot paths, helped by those summaries and by
  allocation-site profiles.

### GC: a ZGC-style collector

The target is a collector shaped like the JVM's ZGC: **region-based, concurrent mark and concurrent
relocation, load barriers with colored pointers**, sub-millisecond pauses, and generations later
(as in generational ZGC). The design follows the generational-ZGC encoding:

- Ref slots **in the heap** hold *colored* pointers (metadata bits in the pointer).
- The **load barrier** (`load_ref`, `src/runtime/heap.h`) runs on every ref load from a heap object.
  It tests the color bits, takes a slow path (mark, relocate or remap) if they are stale, *heals* the
  slot, and returns a plain address.
- The **store barrier** (`store_ref`) colors the value it stores (and, with generations, records
  remembered-set information).
- **Registers, frame slots, globals and Handles hold plain addresses** and need no barrier. They are
  fixed up at safepoints and handshakes.

Contract for every tier, from now on: **every heap ref load and store goes through the barrier
hooks**. Today the load barrier is a no-op and the store barrier marks cards (memory.md §5), in
compiled code and in the runtime. Runtime C++ code reads heap refs through `load_ref` too. The one known exception
is `StringObject::c_str()` (String → its byte array), which goes away when strings store their
bytes inline.

A concurrent collector needs **real OS threads for GC workers**, even while mutators are N:1
green threads. Safepoint polls (calls, loop back-edges) double as GC handshakes and preemption
points.

Staged path (each stage keeps the IR and JIT contract unchanged):

1. **GC v2 (now):** generational and parallel but stop-the-world, like the JVM's Parallel GC
   (memory.md §5): copying young collections, a card table, mark-compact full collections. It
   brings generations forward as an interim step; the ZGC stages below are still the target.
2. **Regions:** a region heap (small, medium and large regions), stop-the-world mark plus
   compaction of selected regions. Large objects get their own regions and do not move.
3. **Concurrent mark:** GC threads mark while mutators run. The load barrier marks through.
4. **Concurrent relocation:** colored pointers, forwarding tables per region, self-healing loads.
5. **Generations:** young and old, store-barrier remembered sets, and pretenuring from
   allocation-site profiles.

## 5. Two run modes, one semantics

| | **dev**: `kit run app.k` | **build**: `kit build app.k -o app` |
|---|---|---|
| front end | kitc compiles everything to IR in memory | same, at build time |
| world | closed (the whole program is loaded up front) | closed |
| precomputed | nothing beyond the IR | everything in "static facts" below, plus precompiled, prelinked code |
| code | T0 on first call | precompiled T0 for selected code (and T2 for profile-hot code), the rest T0 on first call |
| profile | collected live | an embedded training profile, plus live profiling |
| goal | fast edit-run cycle | fast startup: starts in precompiled code, hot code optimized early |

What the built image may carry for the JIT:

- **Static facts, computed without running anything:** CHA results (effectively-final classes and
  methods, monomorphic call sites, which become direct calls with no guard and no deopt), the set of
  generic instantiations, prebaked layouts and MethodTables, escape and purity summaries, the call
  graph, pre-interned literals, and tree-shaken code. Later, perhaps, global initializers evaluated
  at build time (as GraalVM native-image does) where they are pure.
- **A training profile** (`kit build --pgo profile`): branch counts, receiver types at call sites,
  hot instantiations, loop trip counts, and allocation-site lifetimes. Records are keyed by site id
  and **a hash of the function's IR**, so stale entries are dropped, not misapplied.
- **The running app keeps profiling** (call and loop counts in T0, `!site` data in T1), so it
  adapts when real use differs from training.
- **Precompiled, prelinked code** (user decision 2026-12-10; see "Precompiled code in built
  executables" below).

### Precompiled code in built executables (user decision, 2026-12-10)

A built executable **starts in precompiled machine code** and, where
possible, in code that is already **prelinked**. This is like Java's Project Leyden AOT cache or
.NET ReadyToRun, but done in the closed world at `kit build` time.

- **What is precompiled** (revised by the user, 2026-12-11). The code the build judges worth
  compiling ahead of time; everything else is still compiled to T0 lazily, on first call. How the
  build chooses is open. With a training profile, the optimizing tier's output for hot methods is
  precompiled too, compiled under the same speculative assumptions it would make at runtime.
  Today every reachable method is precompiled (jit.md, "Precompiled code").
- **Prelinked.** Calls between precompiled methods are direct (`call rel32`), and references to
  MethodTables, string literals and globals point straight at their prebaked image copies. Nothing
  is patched per call site at startup. The image (code, MethodTables, literals) is `mmap`ed with
  code pages read+execute, so startup does no per-method work. References that can only be resolved
  at load time (runtime helpers in the kit binary, ASLR bases) go through one small table that
  is fixed up once at load, like a GOT. Because `kit build` appends the image to a known copy of
  the runtime binary, the build step could even resolve helper addresses ahead of time.
- **Still tiered and still speculative.** Precompiled code goes through the same code table, carries
  the same counters, deopt metadata and assumption records as JIT output, and can be invalidated
  and recompiled at runtime under different assumptions (jit.md, "Tiering and speculation").
  Anything not precompiled is compiled to T0 on first call.
- **Image validity.** Precompiled code is tied to the exact runtime build (helper ABI, object
  layout, barrier encoding). The image records a runtime build id. On a mismatch, for example
  `kit run app.kimg` with a different `kit`, the precompiled code is ignored and the app is compiled
  from IR as it runs.
- **Dev mode** (`kit run app.k`) precompiles nothing. A persistent code cache for dev runs is
  possible later, but it is not a goal.

Consequences for the JIT design: code generation must be able to emit **relocatable output**
(position-independent code, or code with recorded relocations) into an image section, not only
into a live `JitRuntime`. Deopt metadata, assumptions and the code-table layout must be
serializable.

**Speculation.** The closed world removes deoptimization for CHA-based assumptions. Profile-based
speculation (an untaken branch, a dominant receiver type) can still be wrong, so the JIT supports
**deoptimization from the start** (user decision 2026-12-10): a failed guard resumes baseline code,
and code whose assumptions keep failing is invalidated and recompiled under different ones. A guard
may still use an in-code slow path where that is cheaper. Details in [jit.md](jit.md), "Tiering and
speculation".

## 6. Language and runtime decisions that shape IR v2

Decided 2026-12-10:

- **No finalizers, ever.** Java is removing them, and they complicate a concurrent GC (resurrection,
  ordering, unbounded delay). Resources are released deterministically (`use { }` / `close()`).
  Weak references are fine. A Java-`Cleaner`-style safety net is not planned. Revisit only if
  C interop needs one for native memory.
- **Memory model: Java/C# style.** Racy plain field accesses are allowed and never tear a
  reference, but they promise no ordering. Explicit `volatile` and atomics give ordering. The JIT may
  keep plain field values in registers and reorder plain accesses, as Java and C# do.
- **Nullability is never erased.** Every IR type, generic or not, records whether it can be null,
  in both shared and specialized code. (How `T?` is represented for a struct `T` is still open,
  see §7.)
- **Unsigned integer types** (`UByte`, `UShort`, `UInt`, `ULong`) are primitives with their own
  opcodes (unsigned div/rem/compare/conversions), not value classes over signed types.
- **Overflow: the C# model.** Arithmetic wraps by default. `checked(expr)` and `checked { }`
  trap on overflow, and the IR has overflow-checking variants of `add`/`sub`/`mul` and of
  narrowing conversions (like CIL's `add.ovf`). The default is the same in both run modes, so
  dev and build never differ in semantics.
- **Source positions in the IR** (file, line, column per instruction, kept compact in a side
  table), carried through the image. They are needed for stack traces of inlined JIT code and
  for mapping training profiles back to source.
- **Lambdas escape by default (initial IR v2 P3 decision, 2026-12-10).** Lambdas escape by
  default without an `escaping` modifier, non-local `return`/`break`/`continue` are omitted for now
  (lambdas return locally), and function references (`::foo`) are deferred. Non-escaping / stack
  closures and `escaping` remain an optional later optimization once basic lambdas work.
- **IR caching in dev mode.** `kit run` caches compiled IR per source module, keyed by a hash of
  the module's source and of its dependencies' signatures, so dev-mode compile time does not grow
  with the whole program. The same per-function IR hashes key the profile records (§5).

## 7. Open, under discussion

- **Error model (open, the user is still iterating).** Current leaning: two separate mechanisms.
  **Error values** for *expected* failures, visible in function signatures and propagated
  conveniently (Zig-style `try`). **Exceptions** for things that are *not expected* to happen
  (bugs, broken invariants), not in signatures. Kotlin's rich-errors proposal
  ([KEEP-0441](https://github.com/Kotlin/KEEP/blob/main/proposals/KEEP-0441-rich-errors-motivation.md))
  is a reference point that is close in spirit, not a design we adopt. Undecided: the syntax, the
  representation of error values, how they appear in the IR, and where exceptions may be caught.
  Unions are **not** the error mechanism (see the next item).

  Error values so far (the user, 2026-12-10; the rest is still open):
  - Errors are **declared before use** (not Zig-style ad-hoc `error.X`), and they are ordinary values.
  - They are **error classes**: mostly `error object NotFound` (no data), sometimes
    `error class Timeout(val after: Duration)`. A class by default; the user may choose a value-type
    form when that suits better (spelling open).
  - **No inheritance** to or from error classes. Implementing interfaces: probably not.
  - Signature direction (spelling not final): `fun <T> find(list: List<T>, value: T): NotFound!T`,
    plus a compact form with an inferred error set, `!T`.
  - **Error sets**, two forms (syntax decided by the user):
    - named: `error set IoError = { NotFound, Denied }`, then `fun readFile(p: Path): IoError!Bytes`;
    - anonymous, inline: `fun fetch(u: Url): { NotFound, Timeout }!Page`.
    Still open: structural vs nominal (are two sets with the same members the same set?), whether
    a set may contain other sets (flattening), automatic conversion from a smaller set to a larger
    one, whether a set can be a variable's type, and how a generic error-set parameter is written
    (for `map` passing on its lambda's errors).
- **Modules, packages and libraries:** goals and decisions so far in [modules.md](modules.md).
- **Union types (possible, separate feature).** kit might get general union types later. They are a
  different concept from errors and exceptions and must be designed independently: errors are not
  defined as unions, and unions do not carry error semantics.
- **Reflection** for serialization: runtime metadata kept for reachable types (MethodTables are
  per instantiation already), compile-time derived serializers, or both.
- **Calling interface methods on a struct `T` without boxing** (an implementation rule:
  dispatch through the generic context), and whether to add **static interface members** for
  generic math (`T.zero()`, operators on `T`).
- **`T?` when `T` is a struct:** `Nullable<T>` inline (no allocation) vs a boxed value.

## 8. Order of work

1. **IR v2**: generic IR plus a runtime instantiation of MethodTables and frames,
   `closure.*`, site ids on allocations and calls, structs, spans and byrefs
   (`call.virt`/`call.iface` already exist), source positions, unsigned and checked
   arithmetic ops. Update kitc to emit it (stop monomorphizing)
   and update ir.md. Phased plan: [ir-v2.md](ir-v2.md).
2. **Baseline JIT** ([jit.md](jit.md); phases J1–J3 done), then **T0 as the only way to run**:
   no interpreter (done), counters in compiled code (done), precompiled code in built executables
   (jit.md, "Plan: the tiers"). The remaining IR v2 phases continue alongside it.
3. Green threads, C interop.
4. GC stages 2–5 (§4).
5. T1 profiling, the training-profile format in the image, then T2.
