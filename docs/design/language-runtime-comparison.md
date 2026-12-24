# Kit compared: language and runtime design brief

Status: working reference for maintainers · Snapshot: 20 December 2026

This document compares Kit's **language and runtime core** with nine full external profiles and
three shorter reference profiles (ten full profiles including Kit; twelve external languages
total). Its purpose is to help maintainers decide what to protect, what to build next, and what
to simplify. It is deliberately candid: a difference is
not automatically a gap, and a feature in another language is not automatically worth copying.

**Scope.** The comparison covers syntax and semantics, type and error systems, value/object
models, memory management, concurrency, compilation and execution, FFI, and the properties those
choices create for tooling and deployment. Standard libraries, package managers, editors, and
ecosystem breadth appear only when they illuminate a language/runtime design choice. No
benchmarks were run; performance statements describe mechanisms, not measured rankings.

**Comparison set.** Kit baseline plus full external profiles: Kotlin 2.5.0, Rust 1.100.1,
C# 15 on .NET 11, Swift 6.4.4, Mojo 1.3.0, Go 1.27.5, Zig 0.17.1 (pre-1.0), Scala 3.10.1, and
F# 11 on .NET 11. Shorter reference profiles: C++ (C++23 published; C++26 not yet published),
Java (JDK 27; JDK 25 LTS), and OCaml 5.5.2 (with OxCaml as experimental context).
Version-sensitive, support-line, and preview details are summarized in
[Appendix A](#appendix-a-sources-and-version-notes); treat them as a snapshot, not a permanent
claim.

**Evidence.** Kit facts come from this repository's language reference, internals, design docs,
roadmap, and implementation. External claims come from official documentation, specifications,
release notes, and standards papers. The full source list is in
[Appendix A](#appendix-a-sources-and-version-notes).

**Status labels.** These are used throughout:

| Label | Meaning |
|---|---|
| **Shipped** | Implemented in Kit and covered by the repository's current docs/tests. |
| **Shipped gap** | A stable capability in comparison languages that Kit does not have. It may be a deliberate tradeoff, planned, or simply absent; the next labels disambiguate. |
| **Roadmap / design** | Kit's roadmap or a design document names the item, but it is not implemented. |
| **Not designed** | The roadmap or design docs explicitly list the area as open or unscheduled. |
| **Deliberate tradeoff** | Kit's design intentionally chooses a different point. Keep it unless evidence changes. |
| **Simplification candidate** | Existing or planned Kit surface/runtime complexity that could be removed, unified, or constrained. |

## Executive summary

Kit is an unusual and coherent hybrid. It combines managed-language safety (GC, exact runtime
nullability, reified generics, exceptions) with performance-language tools (structs, explicit
layout, packed integer widths, byrefs, tiered JIT, closed-world executables), and it wraps the
whole pipeline in a self-hosted compiler and unified tool binary. That combination is not a
copy of any one comparison language. It is closest to **C#/.NET and Java** in runtime ambition,
**Kotlin** in surface style, **Rust/Swift** in its interest in value layout and typed failure,
and **Go/Zig** in its simplicity/closed-world deployment instincts—but it makes different
tradeoffs from all of them.

**What is genuinely strong and should be protected:**

1. **Exact runtime nullability with unboxed optionals.** Kotlin's smart casts, C#'s NRT flow
   warnings, Swift's optional binding/enum model, and F#'s Option/ValueOption plus warning-only
   NRT each solve part of the problem, but none combines Kit's default non-null references,
   recursive exact runtime nullability, flow-sensitive smart casts, and unboxed
   `Int?`/`Struct?`/unbounded `T?` representation.
2. **The two-mechanism failure model.** Typed error sets with `E!T`, generic error parameters,
   `{}` collapse, `try?`, and the `rdx` channel are more expressive than Swift's single typed
   throw, Rust's library `Result`, Go's erased `error`, or Java's checked exceptions. Cold
   table-driven exceptions for bugs keep the happy path free. The remaining work is at the
   edges: storable `E!T`, return traces, and deterministic cleanup.
3. **Reified generics checked once, shared when possible, specialized when profitable.** Kit
   avoids JVM/Scala/Java erasure, Rust's full monomorphization bloat, Go's shape/dictionary
   limits, and Swift's witness-table/specialization compromise. It still needs the constraint
   vocabulary and struct/trait unification that make the model ergonomic.
4. **A layout-first value model.** Inline structs with sequential/explicit layouts, packed
   bitfields, constrained-width integers (`IntN`/`UIntN`), checked byte views, byrefs without
   interior GC pointers, and an inline `String` are stronger than the stable value model in most
   targets. C#, Swift, Rust, Mojo, and Zig validate pieces of this direction; none has the same
   combination with a moving GC and reified generics.
5. **Final classes, stateless traits, delegation, and no partly-built object.** The language
   removes class inheritance, `init` blocks, and `this` in initializers without giving up
   polymorphism, shared state, or ergonomic construction. Kotlin/Scala/Swift/C# all show the
   complexity cost of inheritance-plus-interface hierarchies; Kit's model is smaller and more
   uniform.
6. **A closed-world, no-interpreter tiered JIT with standalone executables.** Java HotSpot and
   C#/.NET demonstrate the power of tiering, profiling, deoptimization, and OSR, while Go and
   Zig demonstrate the appeal of simple AOT deployment. Kit's `.kimg` + tiered x86-64 JIT +
   precompiled T0 code is a distinctive middle point: whole-program knowledge, exact runtime
   types, no class loading, and no interpreter, at the cost of current platform, optimizer, and
   GC maturity.
7. **One unified toolchain, self-hosted in Kit.** The compiler bootstraps to a fixed point and
   ships with formatter, LSP, docs, query/refactor, and test support in one `kit` binary. The
   compiler and tools are Kit self-hosted; the native runtime and JIT remain C++23/asmjit, and
   a Kit-written JIT/assembler is a long-term design track. Rust, Go, and Zig self-host their
   compilers; Kotlin, C#, Swift, Scala, F#, Java, and C++ have larger multi-component
   toolchains. Kit's single-binary coherence is an advantage to keep.

Items 5 and 6 are foundational for later language/runtime work; their position below the most
visible gaps reflects user visibility, not lower leverage.

**The largest real gaps, in order of leverage:**

1. **Algebraic data types and exhaustive pattern matching.** Sealed traits cover closed
   dispatch, but Kit has no payload-carrying unions, no general destructuring patterns, and no
   guards/active patterns. Rust, Swift, F#, Scala, OCaml, C# 15, Zig, and Mojo all show the
   value of sum types. This is the most repeated modelling gap.
2. **Concurrency and I/O.** Kit has no threads, async, channels, atomics, or scheduler loops.
   Go's M:N scheduler/netpoll, Java's virtual threads and structured concurrency, Swift's
   structured async/actors, C#'s async runtime, Kotlin's structured coroutines, and Zig's
   explicit `std.Io` provide both blueprints and warnings. Kit's N:1 → M:N green-thread roadmap
   is the right general direction, but the cancellation, stack, FFI, memory-model, and
   observability contracts must be designed together.
3. **Deterministic cleanup plus error completeness.** GC is not a resource manager. Go's
   `defer`, Zig's `defer`/`errdefer`, and C#/Java/F#/Swift/C++/Rust cleanup mechanisms expose
   Kit's missing `finally`/`defer`; the GC never runs destructors, so files, locks, and native
   handles need explicit or lexical cleanup. Storable `E!T` and error-return traces are the
   remaining error-model holes.
4. **Scoped access and non-allocating views.** `Span<T>`, `StringView`, readonly/ref structs,
   `ref`/`inout` parameters, and arenas are drafted in Kit (`Design #2`) but blocked. C# spans
   and ref structs, Swift's ownership/Span work, Rust's borrow checker, Zig's explicit
   allocators/arenas, C++ PMR, Java FFM arenas, and Mojo's origins all point at the same need:
   let hot paths borrow memory without GC allocation. Kit should adopt a targeted subset, not
   a full ownership type system.
5. **C interop breadth.** Static libraries and scalar `@C` calls exist, but structs by value,
   narrow integers, variadics, callbacks, buffer slices, ownership transfer, and dynamic
   linking are pending. Every systems-capable comparison language is ahead here.
6. **Constraints, struct traits, generic math, and equality/hash capabilities.** Kit's
   single-bound generics cannot express `NonNull`, multiple requirements, static numeric
   operations, or structs implementing traits; `equals`/`hashCode` remain trapped on `Any`
   instead of being `Equals<T>`/`Hashable` capabilities. This blocks clean collection bounds,
   generic math, and removal of equality/hash special cases. The decided direction in
   `constraints.md` is promising but unimplemented.
7. **Optimizer and GC maturity on the hot paths Kit claims.** There is no escape analysis,
   scalar replacement, vectorization/SIMD, cross-block register allocation, or PGO/precompiled
   optimizing tier; struct/optional/wide bodies bypass SSA and inlining. GC v2 is
   stop-the-world; the concurrent ZGC-style path is several large stages away. Java, C#, Go,
   Swift, Rust, C++, and Mojo each show a deeper optimizer or collector—and also the cost of
   maintaining one.

**What to simplify.** The main simplification is not deleting Kit's distinctive features. It is
**finishing and unifying half-integrated invariants** before adding more surface area:

- Move `equals`/`hashCode` off `Any` onto `Equals<T>`/`Hashable` constraints, and unify
  primitive, tuple, struct-box, and array equality/hash through one model.
- Separate "capability constraint" from "reference representation" in generics in one place;
  let structs participate in traits and unboxed constrained calls instead of adding more
  bound special cases.
- Settle reference width/coloring, object header, and GC age layout **together** before
  starting ZGC regions; compressed references, colored pointers, and the 8-byte header currently
  pull in different directions.
- Standardize the tier names (T0 baseline/T1 profiling/T2 resume/T3 optimizing), one
  effect/purity predicate shared by compiler and JIT, one profile format, and one authoritative
  scoped/byref specification; the current docs/code drift is a maintenance tax.
- Unify storable `E!T`, `Result<T, error E>`, and error traces around one representation; add
  `defer`/`errdefer` as the single lexical cleanup mechanism instead of layering `finally`.
- Replace the current huge per-task virtual slot reservation with a real small-stack model
  before green threads ship, and bring structs/optionals into the normal optimizing JIT path
  instead of maintaining two quality classes.
- **Do not** import full borrow checking, general macros/type providers, full
  variance/type-level programming, full actor/Sendable type systems, multiple GCs/backends, or
  open-world reflection. Those are the comparison languages' complexity lessons, not their
  gifts.

## 1. Kit baseline

The canonical sources are the [language reference](../language/reference.md),
[architecture](../architecture.md), [roadmap](../roadmap.md), and the design/internals docs.
This section records the baseline used for comparison.

### 1.1 Language and type system

- **Surface and modules.** Kotlin-inspired braces, `fun`, `val`/`var`, expression bodies,
  trailing lambdas, explicit imports, no implicit prelude. Packages are module-qualified;
  `private` is file-private at top level and class/trait-private on members; `internal` is
  module-visible. Projects use `kit.toml` modules, local-path dependencies, separate compilation,
  `.klib` bundles, and link-time tree shaking. There is no package registry or remote
  dependency/lockfile story yet.
- **Types and values.** `Int`/`UInt` (32-bit), `Long`/`ULong` (64-bit), `Double`, `Boolean`,
  `Char`, narrow integers (comparisons/conversions only), and constrained widths `IntN`/`UIntN`
  from 1 to 63 with wrapping arithmetic and checked/truncating casts. Constrained widths have
  no runtime type and cannot be type arguments, type-test targets, boxed, reflected, or `@C`
  parameters/results. No `Float`, no implicit numeric widening. References are non-null; `T?`
  is exact recursively and unboxed for primitives, structs, and unbounded `T?`. `String` is
  immutable UTF-8 with byte length.
- **Classes, traits, objects, enums, structs.** Classes are final; no class inheritance,
  `init` blocks, or `this` during initialization. Polymorphism and shared behavior come from
  stateless `trait`/`sealed trait` (abstract and computed properties, protected hooks,
  defaults, `final` methods) and `by` delegation. Objects and enum entries are immortal
  singletons with lazy initialization. Structs are copy-semantics values with sequential or
  explicit layouts; packed structs store bitfields; `ref var` binds stored struct places;
  `Array<UByte>.asRef<S>` gives checked byte views. Structs cannot yet implement traits;
  `readonly`/`ref` structs and `ref`/`inout` parameters are not implemented.
- **Generics.** Classes, traits, functions, and structs have type parameters. Bounds are a
  single trait/class. Generics are invariant, semantically reified (exact closed type identity),
  checked once at declaration, and may have generic methods and generic virtual/trait methods.
  Bodies are not cloned per instantiation; equivalent machine code is shared, and the JIT can
  specialize hot instantiations. Generic structs are sequential-layout only: explicit layouts,
  type-parameter bounds, and generic methods are unsupported. There is no variance, `T : Any`,
  named constraint composition, generic math, or struct trait conformance yet.
- **Errors.** Expected failures use typed error values: `error object`, `error class`,
  structural `error set` unions with subset widening and flattening, `E!T`/inferred `!T`,
  generic error-set parameters, `{}` collapse, and exhaustively matched `try ... catch`.
  Consumers use `try`, `try?`, `try!`, or `try ... catch`. Unexpected failures use unchecked
  exceptions with cold table-driven unwinding and zero happy-path cost. Error values cannot
  implement traits or inherit; operators and external functions cannot be fallible. There is
  no `finally`, no storable `E!T` as a first-class type yet (std has `Result<T, error E>`), and
  no implemented error-return traces (`errors.md` §6 sketches an optional debug PC-ring buffer).
  A public `.klib` policy for inferred `!T` is also still deferred.
- **Control and abstraction.** `if`/`when` expressions; exhaustive `when` over `Boolean`,
  enums, and sealed traits (including nullable forms); ranges and `for` over ranges/arrays;
  immutable named tuples; first-class function types and closures; local returns from lambdas;
  operator methods; structural collection equality. Missing/not designed: tagged unions and
  general pattern matching, function references (`::foo`), local functions, labels/non-local
  returns, default/named arguments, `do`/`while`, user annotations/macros, compile-time
  evaluation, and generic type aliases.
- **Reflection and concurrency surface.** Built-in annotations only (`@Test`, `@C`, `@Native`,
  `@Intrinsic`, layout/bit annotations); minimal runtime type naming/printing with reflection
  scope only partially designed. No Kit-level concurrency APIs yet (no `spawn`, channels,
  atomics, or async); one runtime `Task` type exists in anticipation of green threads. The
  memory model is **decided but design-only**: Java/C#-style plain accesses with no ordering
  promise, references that do not tear, explicit `volatile`/atomics for ordering, and drafted
  anti-tearing rules for flattened values; no `volatile`/atomics are shipped.
- **FFI surface.** Static C libraries in `kit.toml`, scalar `@C` functions, `@Intrinsic`,
  `NativeBuffer` (borrowed bytes), `NativePtr<T>` (opaque handle), and `NativeHandle`
  (ownership + cleanup lambda with `use`/`release`/`close`). Pointers have no arithmetic or
  dereference; refs/arrays/strings/structs by value, narrow ints, variadics, callbacks, and
  dynamic linking are pending.

### 1.2 Runtime and execution

- **Compiler and pipeline.** The compiler and tools are self-hosted in Kit and run on native
  `kitrt` with a checked-in `bootstrap/kit.kimg` seed, fixed-point bootstrap, and a unified
  `kit` executable. The runtime and JIT are C++23/asmjit; a Kit-written JIT/assembler/GC is
  design-only (`self-hosted-jit.md`). Source lowers to a typed, register-based, non-SSA IR; the
  image is a compact `.kimg` (format version 35) with verified linking, structured modules, and
  deterministic round-tripping. The compiler is verified in Kit; the native loader trusts
  checksum-valid images and links them for runtime indices and dispatch.
- **Execution.** No interpreter. T0 is template-compiled baseline code with counters; T1 adds
  branch and receiver profiling; the design calls the optimizing tier T2, implemented as two
  code tiers: T2 baseline resume code without counters/profiling and T3 guarded/optimizing code
  with bets, inlining, transient SSA, deopt, and OSR. Docs describe this as "three tiers"
  (T0/T1/T2) while code and internals refer to T0–T3; this naming inconsistency is a cleanup
  candidate. All tiers share frame/slot layout. `kit build` embeds the bare runtime, `.kimg`,
  and a footer, and precompiles reachable bodies at T0 only; `kit run` compiles in memory and
  profiles live. Precompiled code is relocatable but not prelinked/mmap-ready; layout and
  method tables are built at load time. Precompiled code selection beyond "everything
  reachable" is an open roadmap question.
- **Generics and traits.** Each closed instantiation gets exact metadata/MethodTables and a
  quickened `FnBody`; generic code sharing compares compiled bytes and keeps per-body data in
  pools; generic virtual methods use per-MethodTable tables. Trait dispatch is selector-colored
  where possible with an `itables` fallback and uniform-offset trait accessors.
- **Objects, values, and GC.** Eight-byte header (`mt_off`, flags/age), weak identity, no
  identity hash or monitors/finalizers. GC v2 is precise, moving, generational, parallel
  **stop-the-world**: parallel copying young generation + card table + mark-compact full
  collection; old compaction is single-threaded. Structs, arrays, inline `String` bytes, inline
  primitive arrays, and `byref` (`base ref + offset`, never an interior GC pointer) are
  first-class. Wide/struct/optional bodies currently use baseline templates rather than the
  SSA/inliner path. No finalizers; resource cleanup is explicit (`use`/handles).
- **Optimizer state.** Shipped: tiering/OSR/deopt, small direct/nested inlining, transient SSA
  with copy/phi propagation, local value numbering, store-to-load forwarding, DCE, constant
  folding, dominating null/bounds-check elision, LICM, inline bump allocation, colored trait
  dispatch, loop-header alignment, and integer pinning. Missing/planned: cross-block register
  allocation, escape analysis/SROA, vectorization/SIMD, speculative checks, profile-guided
  block layout, wide-body optimization, PGO, precompiled T2/T3, and rich user-facing
  observability.
- **Platform and FFI.** x86-64 target (Linux/macOS; Apple silicon via Rosetta 2), C++23/CMake
  host runtime, static C libraries with System V scalar ABI and asmjit stubs, no dynamic
  linking. Managed-to-native calls are not GC safepoints and must not allocate on the Kit heap
  or retain managed references.
- **Roadmap direction.** [Roadmap](../roadmap.md) sequences construction/equality/constraints/
  struct traits/JIT foundations, checked arithmetic, scoped types/arenas/spans, native
  pointers, concurrent GC (ZGC-style stages 2–5), green threads (N:1 then M:N), epoll, static
  musl, self-hosted JIT/AOT, observability, and FFI slices.

## 2. Cross-language snapshot

### 2.1 Full profiles at a glance

| Language | Execution and memory | Concurrency | Type/data-model signature | Main Kit relevance |
|---|---|---|---|---|
| **Kit** | Closed-world `.kimg`; tiered x86-64 JIT, no interpreter, precompiled T0; GC v2 generational parallel STW | None shipped; N:1 green threads then M:N planned | Reified invariant generics, exact runtime nullability, `E!T` + exceptions, final classes/stateless traits, structs/packed widths/byrefs | Baseline |
| **Kotlin 2.5** | JVM bytecode + HotSpot JIT/GC; Android ART; Kotlin/Native LLVM + tracing GC; JS/Wasm | `suspend` coroutines as state machines; platform dispatchers | JVM erasure + inline reified, declaration/use-site variance, compile-time null safety, sealed types, value classes (some experimental) | Surface ergonomics, platform fragmentation warning, structured concurrency |
| **Rust 1.100** | LLVM AOT, no GC; ownership/borrowing; optional Cranelift backend; Cargo | 1:1 OS threads; library executors for lazy futures | Traits + monomorphization + `dyn`, enums/match, `Result`/panic, `unsafe`, const eval, macros | Safe-systems ceiling; ownership/async/macro complexity caution |
| **C# 15 / .NET 11 (STS)** | CoreCLR tiered JIT, dynamic PGO, OSR, GC generations/regions; NativeAOT; Mono/WASM | 1:1 threads + pool/Task/ValueTask; runtime async promoted in .NET 11 | Reified generics (value specialization), variance, warning-only NRT, structs/ref structs/spans, C# 15 unions, LINQ/reflection | Closest runtime/object-model analogue; spans/GC/union/AOT lessons |
| **Swift 6.4** | LLVM AOT via SIL, ARC; Embedded Swift subset | Structured async/await, actors, `Sendable`, cooperative pool | Enums/patterns, protocols/witness tables/opaque/existentials, optionals, typed throws, ownership/noncopyable/Span | Value/metadata/concurrency breadth; protocol/ARC complexity caution |
| **Mojo 1.3** | MLIR/LLVM AOT (build and run), ownership/ASAP destruction, no tracing GC; GPU/MAX | OS/worker threads; async WIP | Python-family syntax, `[]` compile-time parameters, `comptime`, origins/borrowing, traits (static), typed raises, new unions/enums | Numeric/SIMD/parameterization; MLIR/GPU/fast-moving surface caution |
| **Go 1.27** | Self-hosted AOT static binaries; concurrent non-moving tri-color GC (Green Tea default); PGO | M:N goroutines, work-stealing, channels/select, netpoll, async preemption | Structural interfaces, shape/dictionary generics (generic methods on concrete types in 1.27, not interfaces), `error` values/panic, `defer`, no sums/annotations/overloads | Simplicity discipline, scheduler/netpoll, PGO/observability; limits of minimalism |
| **Zig 0.17** | AOT to native/Wasm/SPIR-V, no runtime/GC required, explicit allocators; pre-1.0 | OS threads; `std.Io` library futures/cancellation, experimental Evented backend | `comptime` duck typing, `@typeInfo`, `E!T`/traces, optionals, `union(enum)`, `defer`/`errdefer`, C ABI | Error sets/cleanup/allocators/C interop; comptime/churn caution |
| **Scala 3.10** | JVM bytecode + TASTy/JIT/GC; Scala.js/Wasm; Scala Native LLVM + selectable GC | Futures/thread pools; no standard structured concurrency; JVM virtual threads via interop | ADTs/enums/patterns, unions/intersections, variance, opaque types, givens/type classes, macros/TASTy, explicit nulls (experimental) | Type-system power and cost; ADTs/derivation/platform caution |
| **F# 11 / .NET 11 (STS)** | CLR CIL + tiered JIT/GC; NativeAOT improving but uneven | `Async` and `task` computation expressions; `Async` tail calls | Global HM-style inference, DUs/records/patterns, SRTP, units of measure, computation expressions, quotations/type providers | Data modelling + .NET; inference/SRTP/async-duality caution |
| **C++23/26** | Native AOT compilers (GCC/Clang/MSVC), no required runtime/GC; C++26 pending | OS threads/atomics; stackless coroutines; no standard scheduler | Values/RAII, templates/concepts/constexpr, modules, exceptions/UB, weak contracts | Ceiling and ABI/UB/compile-time complexity caution |
| **Java 27** | JVM bytecode + C1/C2 tiered JIT, ZGC/Shenandoah/G1, compact headers; GraalVM Native Image/Leyden | Virtual threads; structured concurrency preview, targeted final in JDK 28 (not GA); FFM arenas | Erased generics, records/sealed/patterns, checked exceptions, no value types GA (Valhalla JDK 28 preview) | Mature JIT/GC/Loom/FFM; erasure/legacy cost warning |
| **OCaml 5.5** | AOT `ocamlopt` (optional Flambda) + portable bytecode VM; no JIT; concurrent major GC; OxCaml experimental | Domains (1:1 OS threads), effect handlers/fibers | HM inference, modules/functors, variants/GADTs/polymorphic variants, effects, extensible exceptions | Inference/modules/effects; complexity of extensible type systems |

### 2.2 What the landscape shows

The comparison languages cluster into three broad families:

- **Managed JIT/GC platforms** (Java, C#, Kotlin/JVM, Scala/JVM, F#/.NET): deep optimizers,
  mature collectors, reflection/ecosystems, and enormous toolchains. Their lesson is that
  optimizer/GC quality is a long-term investment; their warning is feature and runtime-matrix
  accumulation.
- **Native AOT systems languages** (Rust, C++, Zig, Mojo, Swift, Go in a simpler form): explicit
  deployment, native layout/FFI, and deterministic performance, paid for with ownership,
  manual memory, compile-time metaprogramming, or a smaller/simpler language. Kit deliberately
  keeps GC and JIT, so only targeted ideas transfer.
- **Functional and multi-paradigm type-system languages** (F#, Scala, OCaml, Swift):
  algebraic data, pattern matching, inference, modules/type classes, and effects/metaprogramming.
  Their lesson is high leverage from ADTs/exhaustiveness and careful constraints; their warning
  is that type-level power and implicit search are expensive to compile, explain, and stabilize.

Kit's position is closest to a **closed-world managed native language**: it wants managed
safety and whole-program optimization without a platform VM, class loader, or interpreter. That
makes C#/.NET and Java the best runtime comparisons, Rust/Swift/C# the best value/ABI
comparisons, Go/Zig the best deployment/simplicity comparisons, and Rust/Swift/F#/Scala/OCaml
the best data-modelling and type-system comparisons.

## 3. Language profiles and lessons

### 3.1 Kotlin 2.5.0

Kotlin shares Kit's braces/`fun`/`val` style, final-by-default classes, smart casts, sealed
hierarchies, and tiered-JIT ecosystem. Its null safety is compile-time, with Java platform
types and generic holes; `!!` and Java interop remain runtime-NPE sources. JVM generics are
erased, with `inline fun <reified T>` as a call-site escape hatch; declaration/use-site variance
is rich and expensive. Sealed `when` is exhaustive and guards/data-flow exhaustiveness are
stable, but Kotlin still has no general destructuring/pattern matching. Value classes unbox
conditionally and box in interfaces/generics/nullables; Kotlin 2.5 adds experimental full value
classes, and contracts/compiler-plugin APIs remain experimental. Coroutines are
compiler-transformed state machines (`suspend` colouring) rather than runtime green threads.
Multiplatform spans JVM/Android, Native (LLVM + tracing GC), JS, and Wasm, with real semantic
and reflection differences across targets. **Kit lesson:** Kit's runtime generics, unboxed
optionals, value layout, and single runtime are advantages; borrow exhaustiveness with guards,
structured cancellation, trusted stdlib flow facts, and one shared semantic model (K2), not
Kotlin's accumulating type kinds or platform matrix.

### 3.2 Rust 1.100.1

Rust is the high-water mark for safe systems programming without GC: ownership/borrowing,
move/`Copy`/`Drop`, traits with monomorphization and `dyn`, real `enum` sum types, exhaustive
`match`, `Result`/`?`, `unsafe`, const eval, declarative and procedural macros, and an AOT LLVM
pipeline. Rust 1.100 stabilizes the per-collection `Allocator` API and `DropGuard` closure
cleanup, showing that explicit arenas and lexical cleanup can coexist without replacing the
language's non-GC model. Its costs are equally instructive: lifetime/variance/Pin complexity,
long compile times and monomorphization bloat, trait coherence/specialization limits, async
futures without a standard executor, and a two-tier macro/DSL ecosystem. **Kit lesson:** Rust
validates the value of ADTs, deterministic cleanup, and a small `unsafe` boundary around FFI.
Do not copy the full ownership stack or proc-macro system to obtain scoped spans/arenas; Kit's
GC plus targeted scoped types and `defer` can capture most of the benefit with less language
surface. Rust's error-return values are storable, whereas Kit's `E!T` still lacks that
property.

### 3.3 C# 15 / .NET 11

C# is the closest living analogue to Kit's object/runtime design. It has classes/structs/records,
reified generics with reference sharing and value-type specialization, declaration-site variance,
warning-only nullable reference types, ref/readonly/ref structs, spans, `ref` fields, inline
arrays, exceptions with `try`/`catch`/`finally`/`using`, async/await, and a mature tiered JIT
with dynamic PGO, OSR, ReadyToRun, NativeAOT, and generational/regional GC options. .NET 11
promotes runtime async, and C# 15 adds union declarations and closed hierarchies; the default
union representation boxes value cases unless customized. The active C# 15 preview also
reframes `unsafe` as an audited capability that propagates to callers, conceptually close to
Kit's effects/`@C` boundary. **Kit lesson:** C# validates reified generics, structs/byrefs/spans,
closed-world NativeAOT, and the "one runtime" goal, while showing the cost of multiple runtime
backends, NRT warning holes, delegates/events/LINQ/reflection/expression-tree surface, and
boxing-prone union sugar. Kit's compact header, inline `String`, exact nullability, and typed
error sets are genuine advantages; C# is far ahead in spans, SIMD/intrinsics, FFI, optimizer
depth, and GC maturity.

### 3.4 Swift 6.4.4

Swift combines LLVM AOT, ARC, value/reference semantics, algebraic enums with exhaustive
`switch`, protocols/witness tables/opaque/existential types, optionals, typed throws (one error
type), ownership/noncopyable types, Span/InlineArray work, macros/result builders, and mature
structured concurrency with actors and `Sendable`. Swift 6.4 adds `@c`/`@implementation` C
export/implementation, while Embedded Swift requires compile-time specialization and drops
reflection/ABI/runtime features to shrink binaries. Its optimizer is visibility-driven
specialization/devirtualization, not profile-driven JIT. **Kit lesson:** Swift is the best
cautionary tale about type-system surface: `some`/`any`/associated types/conditional
conformances/`~Copyable` generics and strict concurrency checkability carry a large diagnostic
and migration cost. Kit should borrow its enum/pattern discipline, witness-table blueprint for
future AOT/binary interfaces, ownership/Span ideas in a narrow form, and staged C interop
approach—not ARC cycles, wrappers/macros, or the full actor/Sendable model.

### 3.5 Mojo 1.3.0

Mojo is Python-family syntax with static types, value semantics, ownership/origin checking,
ASAP destruction (no tracing GC), compile-time parameters (`[]` vs runtime `()`), `comptime`,
static traits/generics, typed raises, SIMD, MLIR/LLVM AOT compilation, C ABI export/loading,
Python interop, GPU/MAX integration, and new enum/union pattern matching whose layout is still
unstable. Functions are non-raising unless they declare `raises`/`raises E`; at most one error
type is allowed, and 1.3 adds exhaustive typed `except E` clauses with `Error` carrying an
optional reference-counted stack trace. It is AOT-first even for `mojo run`; its traits are
statically specialized (no existentials yet), and its compiler is not self-hosted. The ABI is
unstable, stdlib APIs are unstable unless marked `@stable`, and enum/union desugaring remains
unsettled. **Kit lesson:** Mojo shows the value of explicit value parameters, SIMD/vectorization,
C ABI breadth, and typed exhaustive errors for numeric kernels. It also shows the cost of
syntax/convention accumulation, Python compatibility constraints, MLIR/GPU carrying costs, and
ABI instability. Kit's `E!T` sets are more expressive than Mojo's single error type, while
Mojo's typed handlers are well integrated; Kit should protect GC simplicity and reified runtime
polymorphism, and a small parameterized-SIMD/layout facility is more plausible than copying
Mojo's full ownership/comptime model.

### 3.6 Go 1.27.5

Go is a deliberate exercise in orthogonality: simple syntax, structural interfaces, no
inheritance/exceptions/annotations/operator overloading/sum types, shape/dictionary generics,
`error` values, `defer`, AOT static binaries, a self-hosted compiler, and a highly engineered
M:N scheduler with work-stealing, growable contiguous stacks, netpoll, channels, async
preemption, concurrent non-moving GC (Green Tea default), PGO, and built-in profiling. Go 1.27
adds generic methods on concrete types, but not on interfaces, so generic methods still cannot
satisfy interface contracts. Its limitations are equally deliberate: no null safety, exhaustive
sum types, typed error tracking, generic interface dispatch, layout/packed-width control, or
runtime re-specialization. **Kit lesson:** Go is the best model for scheduler/netpoll sequencing, small stacks, `defer`,
a canonical erased error boundary, and shipping observability in the core toolchain. It also
shows that concurrent non-moving mark-sweep is already hard; Kit's concurrent *relocating*
ZGC-style roadmap is a much larger research commitment, not a straightforward parity step.

### 3.7 Zig 0.17.1 (pre-1.0)

Zig makes types compile-time values: generics are `comptime` duck typing, reflection is
compiler builtins, error sets are structural `E!T` with inferred `!T`, optionals are `?T`,
tagged unions use `union(enum)` + exhaustive `switch`, and `defer`/`errdefer` make cleanup
explicit. It has no hidden allocation, explicit allocators/arenas, excellent C ABI interop and
bundled cross-compilation, multiple safety modes, small/no-runtime binaries, and a self-hosted
compiler with LLVM plus self-hosted backends. Its error-return traces are enabled by default
only in `debug` builds and disabled in `safe`/`fast`/`small`, so their policy is worth deciding
explicitly rather than copying silently. It is still pre-1.0, with breaking changes across
recent releases and an experimental `std.Io` async/Evented layer. **Kit lesson:** Zig validates
Kit's error-set direction and contributes `defer`/`errdefer`, error traces, tagged unions,
explicit allocators/arenas, and C ABI/cross-compilation priorities. Do not copy comptime
duck typing, `anyerror` drift, debug-only traces, runtime-check-only safety, or pre-1.0 churn.

### 3.8 Scala 3.10.1

Scala offers the deepest type-system toolbox in the set: ADTs/enums, extractors and exhaustive
matching, union/intersection types, variance, path-dependent and match types, opaque types,
givens/type classes, extension methods, named tuples, inline/quoted macros/TASTy derivation,
experimental inline/specialized traits, and experimental explicit nulls/safer exceptions/capture
checking. Scala 3.10 preserves binary compatibility but removes legacy Scala 2 syntax and ends
Scala 2/3 cross-compilation from 3.10 sources. It runs on JVM, JS/Wasm, and Scala Native (LLVM,
selectable Immix/Commix/Boehm/None collectors, C export/embedding, platform threads). Scala
Native also requires `@blocking` annotations around blocking FFI calls so the GC can distinguish
blocked threads—a concrete lesson for Kit's planned FFI/safepoint contract. The cost is visible
in compile times, deep type errors, fuel limits, macro/plugin compatibility, experimental
features, and semantic differences across backends. **Kit lesson:** Scala argues for ADTs,
exhaustiveness, opaque boundaries, and typed derivation, but also for keeping type-level
computation and macros narrow/optional. Kit's native `E!T`, exact runtime nullability, reified
generics, and single runtime are simpler and stronger for its scope; do not copy
variance/match types/implicit search or a multi-backend matrix.

### 3.9 F# 11 / .NET 11

F# is functional-first .NET: global ML-style inference, currying/pipelines, records and
discriminated unions with structural equality, pattern matching and active patterns,
exhaustiveness warnings, SRTP ad-hoc polymorphism, erased units of measure, computation
expressions, `Async` vs `task`, quotations, type providers, and mature CLR JIT/GC with improving
NativeAOT support. F# records provide copy-and-update (`with`) and synthesized structural
equality/comparison by default, with opt-out attributes and struct-record variants; F# 11 adds
record spreads. It is powerful for domain modelling but shows the cost of global inference,
SRTP specialization, warning-only exhaustiveness/nullability, quotation/provider reflection,
and two async models. **Kit lesson:** F# supports adding DUs + exhaustive matching,
active-pattern-like views, and record ergonomics, but warns that automatic structural
equality/comparison is a design commitment. Kit should keep equality explicit/opt-in rather than
adopting F#'s default wholesale, and avoid currying/SRTP/type-provider complexity and
reflection-dependent AOT. Kit's exact nullability, typed `E!T`, and single runtime are better
foundations for its goals.

### 3.10 Reference profiles

**C++.** Native AOT, values/RAII/destructors, templates/concepts/constexpr, modules, exceptions,
OS threads/coroutines/std::execution, and a large UB/ABI surface; C++23 is current, while C++26
(contracts, reflection, senders/receivers) is not yet published and its contract wording is
still unsettled. It is the ceiling for zero-runtime abstraction and deterministic cleanup, and
the clearest warning about ABI fragmentation, compile-time cost, and UB-driven optimization.
Kit should take explicit C ABI boundaries, PMR-style arenas, and value/RAII thinking about
cleanup—not manual lifetime management, templates, or build-mode-dependent contracts.

**Java.** The canonical managed JIT/GC platform: verifier/class files, C1/C2 tiered JIT with
profiling/deopt/OSR, G1/ZGC/Shenandoah collectors, compact object headers now default, records/
sealed/patterns, checked exceptions, virtual threads, structured concurrency preview (targeted
final in JDK 28, not yet GA), scoped values, FFM arenas/downcalls/upcalls, Leyden AOT caches,
and GraalVM Native Image. It shows Kit's tiered JIT/precompilation direction at production
depth and the cost of erasure, primitive/reference duality, identity objects, and retrofitting
value types (Valhalla value objects remain a JDK 28 early-access preview). Kit should protect
its reified/struct model and design Arenas/Span/FFI together; keep one collector and one runtime
rather than copying Java's collector and deployment matrix.

**OCaml 5.5.2.** Native AOT `ocamlopt` with optional Flambda and a portable bytecode VM; no
upstream JIT. HM-style inference, first-class modules/functors, nominal variants/GADTs,
polymorphic variants, unchecked exceptions, one-shot effect handlers/fibers, domains (1:1 OS
threads), and generational per-domain minor GC plus concurrent major mark-sweep. 5.5 adds
module-dependent functions and polymorphic parameters; 4.14 remains maintained. Its uniform
machine-word `value` uses tagged immediates for ints/chars/constants and boxed blocks for
tuples/records/variants/closures/strings, with floats boxed except flat float arrays/records;
explicit-only compaction and a GC-rooted C ABI contrast sharply with Kit's reified layout.
**OxCaml** experiments with modes/ownership/borrowing, stack allocation, unboxed layouts,
`zero_alloc`, and explicit SIMD, with no extension stability promise. Kit should borrow closed
variants/exhaustiveness, fiber/scheduler implementation ideas, and scrutiny of GC/FFI contracts;
avoid HM/value-restriction/GADT/functor complexity, full modal ownership, and untyped user
effect handlers (a non-goal for Kit).

## 4. What Kit already has that is distinctive

The comparison confirms several Kit choices are not incidental—they form a coherent design that
other languages only partially cover:

| Kit capability | Closest analogues | What Kit does differently / why it matters |
|---|---|---|
| Typed `E!T` error sets + separate exceptions | Zig error unions; Swift typed throws; Rust `Result`; Go `error`; Java checked exceptions; Mojo typed raises | Structural sets with widening/flattening, generic error parameters, `{}` collapse, `try?`/catch, and zero-happy-path exceptions. No target combines both mechanisms this way. |
| Exact runtime nullability + smart casts + inline optionals | Kotlin/C# compile-time flow; Swift `Optional` enum; F# option/NRT | Kit checks nullability at every depth in the runtime type, not only in warnings/annotations, and unboxes `Int?`/struct/`T?`. |
| Reified generics with checking once and runtime sharing/specialization | CLR reified value specialization; Swift witness tables; Kotlin inline reified; Go shapes; Rust monomorphization | Exact runtime type identity and generic trait dispatch without cloning bodies per instantiation, while preserving JIT specialization when measurements justify it. |
| Layout-first values, packed widths, byrefs, inline `String` | C# structs/ref structs/spans; Swift value types; Rust layout/unsafe; Mojo structs/SIMD; Zig packed layouts | First-class bit-width integers, explicit/bitfield layout, checked byte views, GC-safe byrefs, and an inline UTF-8 string object; tied to one reified value model. |
| Final classes + stateless traits + `by` delegation + no `this` in construction | Rust/Scala traits; Swift protocols; Kotlin delegation; C# interfaces | Removes class inheritance and half-built objects while keeping defaults, encapsulation, and composition. |
| Closed-world tiered JIT, no interpreter, precompiled T0, standalone executable | Java HotSpot; .NET CoreCLR/ART; Swift/Rust AOT; Go/Zig AOT | Keeps whole-program knowledge, exact metadata, lazy loading inside a fixed graph, and profile-driven optimization without a VM/classloader/interpreter stack. |
| Compact object model + immortal objects/enums | Java compact headers; Go/C++/Swift value layouts; C# headers | 8-byte header, weak identity, no identity hash/monitors/finalizers, inline arrays/strings, and load-time immortal singletons. |
| Unified compiler/tools self-hosted in Kit (runtime/JIT still C++) | Go, Rust, Zig self-hosted compilers; JVM/.NET ecosystems | Compiler, formatter, LSP, docs, query/refactor, and tests ship in one `kit` binary with a fixed-point bootstrap; native runtime/JIT remain C++23/asmjit, with a Kit JIT a long-term design track. |

These are the areas where "missing compared with X" should almost always be answered with
"deliberate tradeoff" unless a concrete user capability is blocked. In particular, GC vs
ownership, closed-world vs open-world reflection, invariant vs variant generics, and no macros
vs metaprogramming are design axes, not maturity checkboxes.

## 5. Missing capabilities, triaged

The table below consolidates the gaps found across the profiles. Priority is a recommendation
for sequencing, not a roadmap promise; **High** means a common program is difficult or
impossible without it, **Medium** means it blocks important libraries or performance, **Low**
means optional/niche for Kit's stated direction, and **Product-dependent** means worthwhile only
if Kit targets that deployment/workload.

| Capability | Best references | Kit status | Triage | Priority |
|---|---|---|---|---|
| Tagged unions (payload-carrying sum types), general pattern matching, guards | Rust, Swift, F#, Scala, OCaml, C# 15, Zig, Mojo | Sealed traits/enums/`when` only; tagged/general unions not designed | Shipped gap; not designed (roadmap open question) | **High** |
| Concurrency runtime: tasks, channels, structured cancellation, I/O polling | Go, Java Loom/FFM, Swift, C#, Kotlin, Zig `std.Io` | None shipped; memory model decided (design-only); N:1 green threads then M:N/epoll planned | Shipped gap; roadmap/design | **High** |
| Deterministic cleanup: `defer`/`errdefer`/`finally`/scoped resources | Go, Zig, C#, Java, F#, Swift, Mojo, C++/Rust | No `finally`/`defer`; `NativeHandle.use` exists; GC never runs destructors | Shipped gap; not designed | **High** |
| Storable `E!T` and error-return traces/context | Rust `Result`, Zig error traces, Swift typed throws, Mojo typed handlers, Go wrapping | `Result<T, E>` helper; storable `E!T` deferred; traces have an `errors.md` PC-ring sketch, not implemented | Shipped gap; deferred sketch/specification | **High** |
| Scoped types/arenas, `ref`/`inout` params, `Span`/`StringView`, `readonly`/`ref` structs | C#, Swift, Rust, Zig, C++, Java FFM, Mojo, OxCaml | Design #2 drafts; blocked; no `ref` params | Roadmap/design; large | **High** |
| Struct traits, unboxed constrained generic calls | C#, Rust, Swift | Bounds imply reference storage; struct traits open in Design #5 | Roadmap/design | **High** |
| Named constraints, implicit traits, `NonNull`, generic math/static trait members | C#, Rust, Swift, Scala, Kotlin | Single bound; natural ordering shipped; Design #4 direction only | Roadmap/design | **High** |
| Equality/hash as capabilities (`Equals<T>`, `Hashable`), not `Any` methods | C#, Rust, Swift, Scala, F# | `Any.equals`/trapping `hashCode`; Design #3 draft | Roadmap/design; simplification + safety | **High** |
| Broader C FFI slices: structs by value, narrow ints, variadics, callbacks, slices, ownership transfer | C/C++/Swift/Zig/Kotlin/Java/C#/Mojo | Static libs + scalar `@C`/handles only | Shipped gap; roadmap waves | **High** |
| Checked arithmetic/overflow | C# `checked`, Rust debug checks/`overflow-checks`, Swift/Zig safety modes, Java `Math.*Exact` helpers | Wrapping default; checked arithmetic delayed to end of implementation track | Roadmap | **Medium** |
| SIMD/vectorization and escape analysis/SROA/inlining wide bodies | Java/C#/Rust/C++/Swift/Mojo/Zig | No SIMD/vectorization; wide/struct/optional bodies skip SSA/inliner | Shipped gap; optimizer planned/later | **Medium** |
| Structured JIT report, `--perf-map`, live heap summary (O1) | Java/.NET/Go | Env logs/stats exist; O1 planned Wave 3 | Roadmap/observability | **Medium–High** |
| PGO, optimizing precompile, `.kprof`/`.kheap` (O2–O4) | Java/.NET/Go | T1 branch/receiver profiles only; O2–O4 blocked Wave 4 | Roadmap; later | **Medium** |
| Weak references, value classes, enum flattening, compressed refs/4-byte header | Java/C#/Kotlin/Swift/Go | Design drafts; 4-byte header is "not planned" in `object-model.md` and a design pass in roadmap | Roadmap/design; not near-term | **Medium–Low** |
| Full AOT/native objects, static musl, ARM64/portable binaries, mmap image | Go, Zig, Rust, C++, Swift, C#, Java Native Image/Leyden | Self-hosted JIT/AOT design only; x86-64; image copied/deserialized | Roadmap/design; product decision | **Product-dependent** |
| C export/embedding, dynamic linking | Swift `@c`, Scala Native `@exported`, C/C++/Zig, Java FFM | Not shipped; dynamic linking deliberately deferred | Shipped gap; deliberately deferred/roadmap | **Product-dependent** |
| Nominal newtypes / opaque aliases | Scala `opaque type`, F# single-case DUs, Rust newtype pattern | Transparent aliases only; distinct classes/structs used as workarounds | Shipped gap; not on roadmap | **Low–Medium** |
| Compile-time units of measure / dimension safety | F# | Absent | Shipped gap; not on roadmap (optional) | **Low** |
| Tail-call and stack-overflow contract | OCaml, F#, Scheme-like languages | No tail-call guarantee; overflow is uncatchable | Open design question; not on roadmap | **Low–Medium** |
| Metadata/reflection scope (Design #7 partial) | C#, Java, Kotlin, Swift, Scala, F#, Go | Minimal type naming/printing; metadata roots/reflection scope partial | Deliberate limited + roadmap/design | **Low–Medium** |
| Remote dependencies, lockfiles, signing, registry | Go modules, Cargo, NuGet, etc. | Local-path modules only; not designed | Out of core scope/backlog | **Low–Medium** |
| Variance | Kotlin, Scala, C#, Swift | Invariant by decision | Deliberate tradeoff | **Low** |
| Macros/comptime/type providers/general compile-time evaluation | Rust, Scala, Zig, Mojo, C++, F# | Built-in annotations only; no user macros/comptime | Deliberate simplification | **Low** |
| Default/named arguments | Kotlin, C#, Scala, F#, Swift | Deliberately omitted | Deliberate tradeoff | **Low** |
| Function references, local functions, labels/non-local returns | Kotlin, C#, Scala, F#, Swift, Rust | Not designed | Shipped gap; not designed | **Low–Medium** |
| Records / record sugar | F#, C#, Scala, Kotlin | Named tuples, structs, and object literals cover some uses; records not on roadmap | Suggested/not on roadmap | **Low–Medium** |
| Multiple GCs/backends, C++/ObjC/COM interop, open-world reflection/plugins, actor/Sendable system, untyped user effects | Java/.NET/Swift/Scala/Kotlin/OCaml | Single runtime/closed world | Deliberate non-goals | **Low (avoid)** |

### 5.1 High-priority gaps in context

**Data modelling is the clearest language gap.** Kit already has sealed traits, objects,
ordinary enums with exhaustive `when`, and numeric enums/flags. What it lacks is a value-level
sum type with payloads and the pattern-matching ergonomics that make ADTs pleasant. Every
functional and modern systems language in the comparison has some version: Rust/Swift/F#/Scala/
OCaml/C# 15 unions and enums, Zig `union(enum)`, Mojo `union`/`enum` (new and unstable). The
design should stay narrow: closed, nominal cases, exhaustive checks, no GADTs, no general
union/intersection algebra, no match types, and a stable non-boxing layout policy. C# 15's
default `object?` union representation shows the cost of shipping convenience before layout;
Mojo's unstable enum/union desugaring shows the cost of promising representation too early.

**Concurrency is the largest runtime gap.** Kit has no user-visible threads or async APIs, and
some planned features (GC safepoints, concurrent GC, preemption, FFI, channels) depend on the
same runtime contracts. Go is the reference for an integrated scheduler/netpoll/growable-stack
design; Java Loom is the reference for continuations, pinning, structured task scope, and
scoped values; Swift/C#/Kotlin show structured async/cancellation and the cost of function
colouring/actors; Zig's `std.Io` shows the value of an explicit I/O capability passed through
APIs with cancellation built in. Kit should ship **one** model: first N:1 green threads with
structured cancellation and channels (following the roadmap's Wave 3), then M:N with netpoll/
epoll and the FFI/thread rules (Wave 4). Finalize/document the already-decided memory model and
ship `volatile`/atomics with safepoints. Avoid introducing `async` colouring unless the runtime
requires it; avoid Swift's full actor/`Sendable` type system as a first step.

**Cleanup and errors should be closed together.** GC does not release file descriptors, locks,
or native buffers deterministically. Kit's `NativeHandle.use`/`close` is a good local pattern,
but ordinary code has no lexical cleanup and no `finally`. Go's near-zero-cost `defer`, Zig's
`defer`/`errdefer`, and C#/Java/F#/Swift/C++ destructors/`using`/`finally` show the range of
solutions. A small `defer` (and possibly `errdefer`/scoped `use`) that composes with returns,
error propagation, and exceptions is lower risk than a full destructor/ownership system.
Storable `E!T` and error-return traces should use the same representation as `Result` and the
existing `rdx` ABI rather than growing a second error mechanism.

**Scoped access is the most tempting place to over-copy.** C# proves spans/ref structs/scoped
lifetimes can be practical in a GC language; Swift shows ownership/noncopyable can stay opt-in;
Rust and OxCaml show the full static-analysis cost. Kit's own design docs already separate
scoped types, arenas, `Span`/`StringView`, and native pointers. Proceed with the smallest set
that lets hot loops borrow arrays/strings and lets libraries allocate regions: `ref`/`inout`
parameters, non-escaping views, simple region-scoped arenas, `readonly struct`, and checked
`Span<T>`/`StringView`. Do not add a general borrow checker or modal type system unless use
cases prove the simple model insufficient.

**Constraints and struct traits unlock several pending cleanups.** Moving equality/hash off
`Any`, adding `NonNull`, bounding `Map` keys/values, generic math, and letting structs
implement traits all require separating what a type can *do* from how it is *represented*.
The current model conflates them (`T : Any` and bounds imply reference storage; structs cannot
satisfy trait bounds). This is both a feature gap and a simplification bottleneck; Design #4
and #5 should be treated as one coherent capability/representation project.

## 6. Simplification opportunities

The goal is a smaller, more predictable Kit—not a smaller feature list at any cost. The
following candidates are grouped by risk. "Breaking" means existing source or binary contracts
would need migration; "internal" means no intended source break, though bootstrap/image/ABI
changes still require care. Several items are already roadmap commitments (modifier/declaration
model: Wave 1 #2.3; construction and storage audits: Design #1/Wave 1 #1; capability/equality:
Designs #3–#5; scoped types: Design #2); they are repeated here because they also reduce
complexity, not as new features.

### 6.1 Safe/internal cleanups (no language break)

| Candidate | Current tension | Proposal | Payoff / risk |
|---|---|---|---|
| One modifier/declaration-site model | Parser uses `DeclMods` booleans, supported/unsupported lists, duplicated soft-keyword logic in cursor/completion; primitive/width name tables live in several sema places | Typed `Modifier` + `DeclSite` lookup shared by parser, formatter, LSP, docs; one primitive/width/reserved-name table | Fewer accept/reject/format mismatches; low risk, mostly compiler code |
| One shared effect/profile predicate | Compiler effects section is not consumed by JIT; `ssa.cpp` has its own effect classification; planned PGO overlaps live `vm/profile.h` | Define one documented effect/fact representation and one profile schema before adding `--pgo`/`.kprof` | Avoids three partial implementations; internal, measurable |
| One authoritative scoped/byref spec and status | `design.md`, `memory.md`, `lifetimes.md`, `spans.md`, `structs.md`, `c-interop.md` repeat/contradict status: `ref` params, `StringView`, `Span` naming, struct return ABI, wide-body optimizer limits | Freeze names and one status table; link designs to it; retire stale prose | Reduces implementation drift and false roadmap assumptions; low risk |
| Standardize tier terminology and views | Design says "three tiers" T0/T1/T2 while code uses T0 baseline, T1 profiling, T2 baseline resume, T3 guarded optimizing; inlined/SSA views and deopt maps are described differently | Publish one canonical tier table (T0 baseline, T1 profiling, T2 resume, T3 optimizing, or merge/rename with explicit ABI/image/observability consequences); document view/deopt metadata ownership | Easier reasoning/testing; low risk if names only, medium if code changes |
| Finish construction/initialization invariants (Design #1) | Sema-only rules; `defaultValue<T>()`/array fill can expose null in non-null storage; `lateinit`/construction follow-ups agreed but not started | Verifier construction rule, lateinit field kind, fill-at-creation array constructors, remove `defaultValue` from collections | Removes runtime checks/null holes and makes non-null fields truly non-null; medium compiler work |
| Stdlib/collection storage audit (Wave 1 #1) | Generic storage/pool slots for reference-bearing `T` can contain cleared slots; `Map`/`Set` accept keys whose `hashCode` traps | Use optional/cleared storage, enforce bounds once constraints exist, audit array constructors | Eliminates traps/UB-adjacent cases; medium risk with tests |
| Finish or narrow trait delegation | Delegation cannot forward generic, fallible, or inferred-return default methods; property delegation has many exclusion rules | Either complete the forwarding rules or explicitly reject/document them instead of surprising users | Smaller mental model, fewer edge cases; additive |

### 6.2 Additive/unbreaking convergence

| Candidate | Proposal | Notes |
|---|---|---|
| Capability vs representation cleanup | One type-model distinction between "implements a trait/constraint" and "known reference storage"; support structs in traits and unboxed constrained calls | Foundation for equality/hash, `NonNull`, generic math, collections; mostly additive to source, deep compiler/runtime change |
| Error representation convergence | Share representation/conversions between stored `Result<T, error E>` and future storable `E!T`; decide later whether `Result` becomes an alias (type identity/source/API impact if so); add error-return traces using the deferred PC-ring sketch and define debug-only vs default policy | Preserves current semantics and avoids a second error layer; specify ABI/catch/inlining/deopt/precompiled obligations; traces must be tested across tiers/modes, not silently debug-only |
| Lexical cleanup | Add `defer` (and consider `errdefer`) as the single lexical cleanup construct for returns, errors, and exceptions; keep `use`/handles for native ownership; Rust/Go/Zig show lexical cleanup works alongside non-destructor models | Avoid separate `finally` and GC-destructor semantics; specify interaction with `break`/`continue`/unwind before shipping |
| Tagged unions + pattern matching | Closed nominal tagged unions integrated with `when`, exhaustiveness, guards/destructuring; non-boxing layout policy and explicit recursive/boxing opt-in | No GADTs/match types/general union algebra initially; coordinate with tuple/struct layout |
| FFI slices as C ABI, not C++ ABI | Prioritize structs-by-value, narrow ints, variadics, callbacks, buffer slices, ownership transfer; treat upstream C++/Objective-C translation as external tools; separate dynamic linking as deliberately deferred | Keeps Kit's FFI surface small and auditable; effects/`@C`/verifier boundary (Kit has no general `unsafe` block); include blocking-call/safepoint rules modeled on Scala Native `@blocking`; tests with GC moving/safepoints |
| Observability before deeper optimization | Ship structured JIT report, `--perf-map`, live heap summary, allocation/GC/compiler timing, and a benchmark suite before adding SROA/vectorization/PGO | Makes optimizer/GC decisions evidence-driven; follows Go/Java/.NET precedent without copying their toolchain size |

### 6.3 Breaking source/API consolidations (label and migrate explicitly)

| Candidate | What breaks / migration cost | Why it may be worth it |
|---|---|---|
| `Any.equals`/`hashCode` removal (Design #3) | Types overriding/using inherited `Any` equality/hash or generic code calling them on unconstrained values; update `when`/templates/collections, generated primitive/tuple/struct/array behavior, and test expectations. Migration is mechanical but source-breaking | Removes trapping default hash, boxes, and special-case lowering; gives one trait-based capability model needed for constraints/collections |
| Overload return-shape rule | Existing overload families relying on "same shape with holes"; rewrite to identical return types or distinct names/generics | The current supertype/hole compatibility checker is unusually intricate for a small language; simplify resolution diagnostics |

No change to the `try`/`try?`/`try!`/catch spellings is recommended without evidence that the
two `try` roles cause recurring diagnostics/tooling pain; semantics and error representation
work matter more than keyword churn.

### 6.4 Internal/ABI/architecture consolidations

| Candidate | Tension / prerequisites | Proposal and migration cost |
|---|---|---|
| Reference width/coloring + header/age decision | Compressed 32-bit refs, 64-bit colored pointers for ZGC, header age bits, and a 4-byte header currently conflict; touching image/ABI/precompiled code/runtime/JIT/bootstrap is very high cost once shipped | Decide one direction before ZGC regions; defer compressed refs until heap census proves payoff. `object-model.md` calls the 4-byte header "not planned" while the roadmap lists a design pass: resolve that status explicitly |
| GC roadmap scope | Kit's moving-GC design is valuable for compaction/fragmentation, but concurrent *relocating* ZGC-style collection is much harder than Go's or OCaml's non-moving/concurrent mark sweep; runtime ABI/barriers/safepoints/image are deeply coupled | Choose one staged collector path—concurrent moving ZGC-style versus a simpler concurrent non-moving mark-sweep as a fallback comparison—and stage it explicitly; do not claim Go/OCaml validate relocation |
| Task stack/GC/scheduler contract | `Task` reserves a very large virtual slot window per task and assumes one mutator; green threads/M:N touch stacks, safepoints, roots, deopt/OSR, exceptions, FFI, and tearing rules | Replace the reservation with small configurable stacks and design safepoints/cancellation before shipping concurrency; doing this late multiplies migration cost; no source break, large internal/ABI change |
| Multi-path runtime/JIT layouts | Layouts are computed by compiler and runtime separately; Kit/C++ IR schemas and image readers/writers are duplicated; prebaked/mmap image or self-hosted JIT magnifies this | Establish one authoritative layout/metadata baking path and generated/shared schema before adding mmap image/self-hosted JIT; no immediate source break, large internal migration |
| Tuple → readonly struct (Design #5) | Hidden generic tuple classes (`__tuple.x.y`) become inline structs; affects optional/boxing behavior, generic/type-argument positions, trait conformance, metadata/reflection, image layout, and precompiled code; depends on struct traits/readonly struct | Keep named tuples and structural `==`/hash while removing hidden-class special cases; do not promise source compatibility without diagnostic/type-name tests; medium–high ABI migration |
| Struct/optional optimization path | `has_wide()` currently gates structs, optionals, and related frame/ABI/deopt/OSR handling; wide bodies skip inliner/SSA/pinning, creating two quality classes | Bring wide bodies into SSA/inliner/loop pinning or explicitly document a baseline-only tier; add SROA/escape work after benchmarks. Proposed resequencing relative to Wave 4's green-thread blocker; not merely adding passes |
| Primitive/String/tuple reflection special cases | Generated tuple classes, private `rtField*` natives, primitive class declarations and reflection limits leak across std/tools (e.g. `Char` vs `Int` introspection) | Concrete first step: route tuple/primitive printing through decided metadata instead of private `rtField*` natives; replace the broader special cases as value-class/struct/reflection work lands; breaks reflection-facing internals/image format |

### 6.5 Do not simplify away

These are the choices that make Kit worth comparing in the first place:

- Tracing GC with safe object graphs and weak identity, rather than an ownership checker.
- Exact runtime nullability and unboxed optionals.
- Reified generics checked once, with runtime sharing and measured JIT specialization.
- Separate typed error values and unchecked zero-happy-path exceptions (with `rdx` design).
- Layout-first structs, packed widths, explicit layout, byrefs, inline fields/String.
- Final classes + stateless traits + delegation + no partly-built `this`.
- Closed-world images, no interpreter, tiered JIT, standalone executables.
- Explicit imports, no prelude, one unified compiler/tools binary (runtime/JIT still C++).
- Invariant generics, no user macros/annotations beyond built-ins, no open-world reflection.

If a proposed simplification weakens one of these without a concrete replacement, it is probably
importing a comparison language's complexity rather than reducing Kit's.

## 7. Recommended sequence and decision points

This is a synthesis of the comparison, not a replacement for the [roadmap](../roadmap.md).
The ordering favors low-regret closures first, foundations before dependent features, and
measurement before optimizer/GC expansion.

1. **Close the highest-leverage user-facing gaps with narrow designs.**
   - Tagged unions + exhaustive `when`/pattern matching (closed, non-boxing, no GADTs/match
     types/general union algebra); guards and structured destructuring.
   - `defer`/`errdefer` lexical cleanup; storable `E!T` and error-return traces sharing
     representation/ABI with `Result` and the existing `rdx` channel, with an explicit trace
     debug/default policy.
   - Construction/storage safety: verifier construction rule, fill-at-creation arrays,
     collection storage audit, remove `defaultValue` null exposure.
   - Near-term C FFI slices: structs by value, narrow ints, variadics, callbacks, buffer
     slices/ownership transfer; dynamic linking stays deliberately deferred.
2. **Unify the type-model foundations.**
   - Capability vs representation split; structs in traits; unboxed constrained calls;
     named constraints/implicit traits as bounds/`NonNull`; generic math/static members.
   - Move equality/hash to `Equals<T>`/`Hashable`; finish overload/trait-delegation cleanup or
     explicitly narrow them; migrate tuples to readonly structs only with the Design #5
     prerequisites and metadata/image tests.
   - Decide the scoped-access subset (`ref`/`inout`, `readonly struct`, arenas, `Span`,
     `StringView`) and freeze names/spec before implementation spreads.
3. **Make the runtime measurable, then optimize the right path.**
   - Benchmark suite + structured JIT/GC/heap reports and `--perf-map`.
   - Proposed resequencing: bring wide/struct/optional bodies into SSA/inliner/loop pinning
     (accounting for `has_wide()` frame/ABI/deopt/OSR implications) ahead of Wave 4's
     green-thread blocker; add escape analysis/SROA/checks after profile evidence; only then
     consider SIMD/vectorization and PGO/precompiled optimizing tiers.
   - Decide reference width/coloring, header/age layout, compressed-ref payoff, and one GC
     concurrency direction **before** starting ZGC regions or 4-byte header work.
4. **Build concurrency in dependency order (following the roadmap's wave split).**
   - Finalize/document the already-decided memory model and ship `volatile`/atomics;
     safepoints; small configurable task stacks and cancellation/structured task scope; N:1
     green threads + channels (Wave 3); then M:N + netpoll/epoll + FFI-thread rules + static
     musl (Wave 4). Keep GC concurrent-mark and moving relocation behind the safepoint/root
     contracts.
5. **Treat reach and ecosystem as product decisions, not implicit gaps.**
   - Static musl/x86-64/Linux deployment, mmap/prebaked image, full AOT/native objects, and
     ARM64 are valuable if Kit targets servers/embedded/portable binaries; otherwise keep them
     explicit non-goals. Reflection metadata, remote dependencies/lockfiles/signing, and
     registry work should follow the same product test.
6. **Keep the non-goals explicit.** No full borrow checker, general macro/comptime/type
   provider system, general variance/match types, full actor/`Sendable` type system, multiple
   GCs/backends, C++/Objective-C ABI emulation, open-world dynamic loading, untyped user effect
   handlers, or GPU/Python compatibility layer in the core. Revisit only with repeated,
   concrete use cases.

**Open decisions that deserve a short design note before implementation:**

- Union representation: tag layout, payload boxing/recursive case policy, interaction with
  existing struct/optional/enum layouts, and exhaustiveness/guards diagnostics.
- Storable `E!T` + traces + `Result`: one ABI/representation, interaction with inlining,
  deopt, precompiled code, and generic error parameters.
- Cleanup semantics: `defer` vs `errdefer` vs scoped `use`; behavior on `return`/`break`/
  `continue`/throw/error propagation; cleanup order and exception-precedence rule.
- Scoped subset: exactly which of lifetimes, regions, `ref`/`inout`, `Span`, `StringView`,
  `readonly struct`, `ref struct`, and native pointers ship, and how they interact with GC
  safepoints and FFI.
- Runtime representation: ref width/coloring, header/age layout, GC design direction, task
  stack/safepoint contract, and one profile/effect schema.
- Constraint model: nominal traits, implicit structural traits only as bounds, named
  constraints, `NonNull`, static members, and whether numeric structural conformance is
  allowed.
- Existing roadmap open questions to resolve alongside the above: construction cycles without
  `this`/`init`; what remains on `Any` after equality/hash/reflection; `Span`/`Arena` naming
  clashes with existing `SourceText.Span` and the runtime MethodTable arena; struct ABI and
  caller-owned result temporaries; tail-call/stack-overflow contract; precompiled-code
  selection beyond "everything reachable"; public `.klib` policy for inferred `!T`.

## Appendix A: Sources and version notes

Version/support-line snapshot checked on 20 December 2026:

| Language | Current / support-line notes |
|---|---|
| Kotlin | 2.5.0 current; full value classes, contracts, plugin APIs, and several other features are experimental; JVM/Native/JS/Wasm capabilities differ |
| Rust | 1.100.1 current; no LTS; 2024 edition; nightly-only items may move; `Allocator`/`DropGuard` noted for 1.100 |
| C# / .NET | C# 15 / .NET 11 current **STS**; C# 14 / .NET 10 is the LTS line; C# 15 preview includes the memory-safety model |
| F# / .NET | F# 11 / .NET 11 current (STS); F# 10 / .NET 10 LTS; F# 11.2 features are preview in SDK 11.0.100 |
| Swift | 6.4.4 current stable; 6.5 in development snapshots; Embedded Swift/C++ interop are fast-moving |
| Mojo | 1.3.0 current (17 Dec 2026); ABI unstable; stdlib APIs unstable unless `@stable`; enum/union layout/traits unsettled |
| Go | 1.27.5 current (1.26.12 on the previous line); six-month cadence; Go 1 compatibility promise |
| Zig | 0.17.1 pre-1.0; 0.18.0-dev; `std.Io` Evented and several backends experimental |
| Scala | 3.10.1 current; 3.9.0 and 3.3.9 LTS; 3.10 preserves binary compatibility but drops legacy Scala 2 syntax/cross-compilation; explicit nulls/safer exceptions/capture checking/inline-specialized traits experimental |
| C++ | C++23 published; C++26 feature-complete on paper but not published; contract wording/compiler support unsettled |
| Java | JDK 27 current GA; JDK 25 LTS; JDK 28 targeted March 2027 (structured concurrency targeted final, Valhalla preview) |
| OCaml | 5.5.2 current; 4.14 maintained; OxCaml is experimental with no extension compatibility promise |

### Kit repository sources

- [README](../../README.md) · [language reference](../language/reference.md) ·
  [nullability](../language/nullability.md) · [overloading](../language/overloading.md) ·
  [stdlib](../language/stdlib.md)
- [architecture](../architecture.md) · [roadmap](../roadmap.md) · [changes](../changes.md)
- [execution design](design.md) · [errors](errors.md) · [constraints](constraints.md) ·
  [object model](object-model.md) · [traits](traits-and-composition.md) ·
  [structs](structs.md) · [construction](construction.md) · [inline fields](inline-fields.md) ·
  [equality](equality.md) · [modules](modules.md) · [lifetimes](lifetimes.md) ·
  [spans](spans.md) · [allocators](allocators.md) · [C interop](c-interop.md) ·
  [observability](observability.md) · [self-hosted JIT](self-hosted-jit.md)
- [IR](../internals/ir.md) · [image](../internals/image.md) · [memory](../internals/memory.md) ·
  [JIT](../internals/jit.md) · [JIT optimizations](../internals/jit-optimizations.md)
- Implementation references mentioned in design analysis: `compiler/`, `src/vm/task.h`,
  `src/jit/`, `src/runtime/`.

### External official sources (accessed 20 December 2026)

**Kotlin 2.5.0**
- [What's new in Kotlin 2.5.0](https://kotlinlang.org/docs/whatsnew25.html)
- [Kotlin language features and proposals](https://kotlinlang.org/docs/kotlin-language-features-and-proposals.html)
- [Generics: in, out, where](https://kotlinlang.org/docs/generics.html)
- [Inline value classes](https://kotlinlang.org/docs/inline-classes.html)
- [Kotlin/Native memory management](https://kotlinlang.org/docs/native-memory-manager.html)
- [GraalVM Native Image](https://www.graalvm.org/latest/reference-manual/native-image/)

**Rust 1.100.1**
- [Rust 1.100.0 announcement](https://blog.rust-lang.org/2026/11/12/Rust-1.100.0/)
- [The Rust Reference](https://doc.rust-lang.org/reference/)
- [The Rustonomicon: FFI](https://doc.rust-lang.org/nomicon/ffi.html)
- [rustc codegen options](https://doc.rust-lang.org/rustc/codegen-options/index.html)
- [Rust Project Goals / 2026 roadmaps](https://goals.rust-lang.org/2026/roadmaps.html)

**C# 15 / .NET 11**
- [What's new in C# 15](https://learn.microsoft.com/en-us/dotnet/csharp/whats-new/csharp-15)
- [Union types](https://learn.microsoft.com/en-us/dotnet/csharp/language-reference/builtin-types/union)
- [Generics in .NET](https://learn.microsoft.com/en-us/dotnet/standard/generics/)
- [Nullable reference types](https://learn.microsoft.com/en-us/dotnet/csharp/fundamentals/null-safety/nullable-reference-types)
- [.NET runtime compilation](https://learn.microsoft.com/en-us/dotnet/core/runtime-config/compilation)
- [.NET garbage collection](https://learn.microsoft.com/en-us/dotnet/core/runtime-config/garbage-collector)
- [Native AOT deployment](https://learn.microsoft.com/en-us/dotnet/core/deploying/native-aot/)

**Swift 6.4.4**
- [Swift 6.4 released](https://swift.org/blog/swift-6.4-released/)
- [The Swift Programming Language: Concurrency](https://docs.swift.org/swift-book/documentation/the-swift-programming-language/concurrency/)
- [SE-0413: Typed throws](https://github.com/swiftlang/swift-evolution/blob/main/proposals/0413-typed-throws.md)
- [SE-0427: Noncopyable generics](https://github.com/swiftlang/swift-evolution/blob/main/proposals/0427-noncopyable-generics.md)
- [A Vision for Embedded Swift](https://github.com/swiftlang/swift-evolution/blob/main/visions/embedded-swift.md)
- [C++ interoperability status](https://swift.org/documentation/cxx-interop/status/)
- [Swift ABI: Type Metadata](https://github.com/swiftlang/swift/blob/main/docs/ABI/TypeMetadata.rst)

**Mojo 1.3.0**
- [Mojo manual: Basics](https://mojolang.org/docs/manual/basics/)
- [Mojo manual: Values/ownership](https://mojolang.org/docs/manual/values/)
- [Mojo errors](https://mojolang.org/docs/manual/errors/)
- [Mojo FAQ](https://mojolang.org/docs/faq/)
- [Mojo v1.3.0 release](https://mojolang.org/releases/v1.3.0/)
- [Mojo roadmap](https://mojolang.org/project/roadmap/)

**Go 1.27.5**
- [Go release history](https://go.dev/doc/devel/release)
- [Go Language Specification](https://go.dev/ref/spec)
- [Go FAQ](https://go.dev/doc/faq)
- [Go 1.27 release notes](https://go.dev/doc/go1.27)
- [The Green Tea Garbage Collector](https://go.dev/blog/greenteagc)
- [Profile-guided optimization](https://go.dev/doc/pgo)
- [Go runtime HACKING](https://go.dev/src/runtime/HACKING)

**Zig 0.17.1 (pre-1.0)**
- [Zig downloads](https://ziglang.org/download/)
- [Zig 0.17.0 release notes](https://ziglang.org/download/0.17.0/release-notes.html)
- [Zig 0.16.0 release notes](https://ziglang.org/download/0.16.0/release-notes.html)
- [Zig language reference](https://ziglang.org/documentation/0.17.1/)
- [Zig overview](https://ziglang.org/learn/overview/)
- [Zig build system](https://ziglang.org/documentation/master/build.html)

**Scala 3.10.1 / Native 0.5.13 / JS 1.23.0**
- [Scala releases](https://scala-lang.org/download/all.html)
- [Scala 3.10 announcement](https://scala-lang.org/news/3.10/)
- [Scala 3 Reference](https://docs.scala-lang.org/scala3/reference/)
- [Explicit Nulls (experimental)](https://docs.scala-lang.org/scala3/reference/experimental/explicit-nulls.html)
- [CanThrow capabilities (experimental)](https://docs.scala-lang.org/scala3/reference/experimental/canthrow.html)
- [Capture checking (experimental)](https://docs.scala-lang.org/scala3/reference/experimental/capture-checking/overview.html)
- [Scala Native user's guide](https://scala-native.org/en/latest/user/)
- [Scala.js WebAssembly backend](https://www.scala-js.org/doc/project/webassembly.html)

**F# 11 / .NET 11**
- [What's new in F# 11](https://learn.microsoft.com/en-us/dotnet/fsharp/whats-new/fsharp-11)
- [What's new in F# 10](https://learn.microsoft.com/en-us/dotnet/fsharp/whats-new/fsharp-10)
- [Discriminated Unions](https://learn.microsoft.com/en-us/dotnet/fsharp/language-reference/discriminated-unions)
- [Computation Expressions](https://learn.microsoft.com/en-us/dotnet/fsharp/language-reference/computation-expressions)
- [Type Providers](https://learn.microsoft.com/en-us/dotnet/fsharp/tutorials/type-providers)
- [F# component design guidelines](https://learn.microsoft.com/en-us/dotnet/fsharp/style-guide/component-design-guidelines)
- [Native AOT deployment](https://learn.microsoft.com/en-us/dotnet/core/deploying/native-aot/)

**C++**
- [ISO C++ standard status](https://isocpp.org/std/the-standard)
- [cppreference: C++26](https://en.cppreference.com/w/cpp/26)
- [C++ Core Guidelines](https://isocpp.github.io/CppCoreGuidelines/CppCoreGuidelines)
- [C++ working draft](https://eel.is/c++draft/)
- [P2900 contracts](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2025/p2900r14.pdf)
- [P3589 safety profiles](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2025/p3589r2.pdf)

**Java 27 / JDK 25 LTS**
- [JVM Specification SE 25](https://docs.oracle.com/javase/specs/jvms/se25/html/index.html)
- [OpenJDK JDK 25](https://openjdk.org/projects/jdk/25/)
- [OpenJDK JDK 27](https://openjdk.org/projects/jdk/27/)
- [OpenJDK JDK 28](https://openjdk.org/projects/jdk/28/)
- [Project Valhalla](https://openjdk.org/projects/valhalla/)
- [GraalVM Native Image](https://www.graalvm.org/latest/reference-manual/native-image/)

**OCaml 5.5.2 / OxCaml**
- [OCaml releases](https://ocaml.org/releases/)
- [OCaml 5.5 manual](https://ocaml.org/manual/5.5/)
- [OCaml manual: Effect handlers](https://ocaml.org/manual/5.5/effects.html)
- [OCaml manual: Parallel programming](https://ocaml.org/manual/5.5/parallelism.html)
- [OCaml manual: C interface](https://ocaml.org/manual/5.5/intfc.html)
- [OxCaml documentation](https://oxcaml.org/documentation/)
- [OxCaml uniqueness/ownership/borrowing](https://oxcaml.org/documentation/uniqueness/intro/)
- [OxCaml SIMD](https://oxcaml.org/documentation/simd/intro/)
