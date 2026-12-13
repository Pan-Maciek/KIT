# kit execution model: design direction

Status: **agreed direction** (2026-12-10). This document records *why* the runtime is shaped the
way it is and what the next big pieces must respect. The detailed specs stay in
[ir.md](../internals/ir.md) (IR), [memory.md](../internals/memory.md) (object model, GC), [image.md](../internals/image.md) (images
and executables) and [jit.md](../internals/jit.md) (the JIT tiers and their plan).

## 1. What the JIT is for

kit apps are **self-contained, closed-world executables** (see the README). The JIT is *not* there
for portability, as it is in the JVM. It exists only to make the **hot paths** faster: the code
that a profile shows is worth optimizing. Everything else can stay in unoptimized T0 code.

Consequences:

- **The bytecode is a high-level compiler IR that ships with the app.** It is the middle end of a
  whole-program compiler, and the JIT finishes the job at runtime with a profile in hand. It
  does not need to be a neutral, minimal instruction set.
- **Closed world in both modes.** All Kit modules must be known when the program is
  compiled and linked. [Load lazily](#reflection-and-loading) within that fixed program;
  do not admit new modules at runtime. The modes differ in how much is precomputed (§5),
  never in semantics.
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
| `call.virt` / `call.iface` naming the declared method (including generic virtual/interface methods, §3) | devirtualization, closed-world class-hierarchy analysis (CHA), inline caches keyed by method |
| **generic type parameters and instantiations** (§3) | choosing when to specialize; reified type tests |
| lambdas and closures as `closure.new` / `closure.call` (not anonymous classes) | inlining a lambda into `map`/`forEach`/`Array(n) { }` |
| [Prefix types](ir-v2.md#d7-prefix-types-and-nullability): `ref String`, `opt ref String`, `opt $T` | explicit nullability at every depth, unboxed nullable primitives and structs |
| `val` / readonly fields, `readonly struct`, `ImmutableArray` | constant folding, load elimination, no defensive copies |
| `byref<T>` (§4) and `ref.*` ops (not raw address arithmetic; no `span.*` or `struct.get`/`set` ops — `Span<T>` is pure stdlib code over `byref<T>`, as in CIL) | aliasing, GC correctness, bounds-check elimination, vectorization |
| `box` / `unbox`, `new`, `array.new` (with profile sites derived deterministically or kept in a sparse side table, not a 4-byte field on every instruction) | escape analysis, scalar replacement, pretenuring |
| `switch` terminator and `trap` | dense jump tables / binary search without rediscovering `if`/`else` chains; clean dead paths |
| `indy` (`invokedynamic`-style call sites: constant/link-time bootstraps and mutable `CallSite`s wired to T2 deopt) | string concat, pattern/`String` switches, serialization, dynamic dispatch without coupling `.klib` IR to runtime lowering |

**Still lowered:** `?.`, `?:`, `!!`, `when`, `&&`/`||`, string templates (to a `string.concat`
intrinsic), default and named arguments, smart casts (already checked by Sema), property syntax.

**The limit on "high level":** the IR stays a typed register machine (non-SSA, see ir.md). Every
op needs a T0 template. Richer ops,
yes; an AST, no. Its binary encoding is moving toward an orthogonal, x86-style layout: a small
base opcode byte plus a modifier/prefix byte (type/width, signedness, immediate mode, overflow
checking, volatile) and compact variable-length operands in `.kimg`, rather than a flat `u8`
opcode per `(operation, type)` pair (see [ir-v2.md](ir-v2.md)).

## 3. Generics: reified always, specialized when it pays

Keep declaration identity separate from executable code:

- **Reification is a semantic guarantee.** Type tests, allocation and reflection use the
  exact closed type, including in shared code. `List<String>`, `List<String?>` and `List<Int>`
  have distinct **type descriptors** (MethodTables). Nothing is erased semantically.
- **The compiler selects the declaration; the [linker](modules.md#structured-linking) binds it.**
  Module, owner, name and open signature identify an overload without mangling. The linker assigns
  slots; the receiver's MT selects the implementation. Shared code receives the exact
  **generic context** through the resolved body ID, including method type arguments.

The [P3.5 implementation plan](../internals/jit.md#shape-based-generic-code-sharing) replaces today's
one compilation per erased instantiation with the following policy:

- **T0 and T1 share code by type shape.** A shape describes what the implementation needs
  from each parameter. `List<String>` and `List<String?>` remain distinct, but compatible
  methods can share the [reference shape `#T{ref}`](ir-v2.md#type-shapes-in-runtime-kir).
  Keep primitive and struct arguments exact initially.
- **T2 specializes only hot, profitable instantiations.** Use per-instantiation profiles.
  If knowing the exact type enables no useful optimization, keep sharing. Never clone a
  method just because one type argument is non-null.
- **The build step enumerates reachable instantiations** (closed world) and prebakes their
  MethodTables into the image. [Choose baseline implementations per method](../internals/jit.md#build-time-shape-selection)
  from known layouts and operations without profiling. `Int` and `UInt` can share a raw load
  even when signed comparison needs separate code. Polymorphic recursion can make the set
  unbounded, so lazy creation of instantiations at runtime stays as a fallback.

- **Generic virtual and interface methods** (decided 2026-12-12): `vmethod` slots may declare their
  own type parameters (`vmethod visit<U>(...): U`), dispatched through a runtime Generic Virtual
  Method (GVM) cache plus a per-call-site inline cache (since the caller's quickened `FnBody` fixes
  the method's type arguments), as in CoreCLR.

**Status in kitc:** `compiler/sema/Sema.k` type-checks generic code once against its bounds and lowers
generic IR directly (P2b done); the old C++ front end has been removed and its legacy IR
compatibility shims are being pruned.

### Invariance

**Design decision (2026-12-13).** Keep generic classes, interfaces and arrays
invariant, including read-only views. Function types likewise require exact parameter
and result types. No declaration-site or use-site variance for now.

Suppose `Dog` and `Cat` implement the nominal interface `Animal`:

- `ArrayList<Animal>` can hold both dogs and cats. Each `add` accepts an `Animal`.
- `ArrayList<Dog>` implements `List<Dog>`, not `List<Animal>`. Giving a caller a
  `MutableList<Animal>` alias would let it insert a cat into a list of dogs.
  Keep the same rule for `List` even when a particular operation only reads.
- Write `fun <T : Animal> feedAll(xs: List<T>)` to accept either list without
  changing its element type. The bound lets the body use `Animal` operations on `T`.

The same distinction applies to [nullability](../language/nullability.md#contract): a `String`
can be passed as `String?`, but `List<String>` and `List<String?>` cannot substitute
for one another. Sharing machine code never grants a conversion. Revisit variance
only if a concrete API cannot be expressed well with invariant types and bounds.

### Generic dictionaries and capabilities

**Design direction (2026-12-12).** Keep three questions separate: *which exact type is
`T`*, *what representation does this method require*, and *which operations does its
contract permit*? Identical storage does not imply identical operations. For example,
`Int` and `UInt` can share a load but not an implementation of signed comparison.

Use a **generic dictionary** for the exact metadata and operations a shared body needs.
Build on the indexed side tables in [FnBody](../../src/vm/vm.h), not a string-keyed map.
The exact body ID selects the dictionary. For example, `ArrayList<#T{ref}>::grow[]`
can use the same machine code for `String` and `String?` but must fetch the right
`Array<T>` MethodTable before allocation. The new array then carries its own exact
identity; it does not need a dictionary pointer per element.

Resolve known entries at build time, and resolve and cache the remainder on demand.
Only request entries used by the body: constructed types, nested generic call targets,
resolved interface operations, equality/hash operations or box descriptors. Test two
instantiations alternating through one shared entry, including allocation and dispatch.
Keep `ArrayList<String>` and `ArrayList<String?>` shared by default. Consider a separate
non-null implementation only for a hot method with measurable benefit and a proven
non-null contract; a profile is not that proof.

### Named constraints and generic math

**Design decision (2026-12-12); syntax illustrative, not implemented.** Interfaces
declare operations. Constraints combine requirements. Neither specifies a code shape.

- **`interface`** is nominal. Conformance must be declared or inherited; matching
  member names and signatures alone do not suffice.
- **`implicit interface`** is structural. A type satisfies it through accessible
  members with exact signatures. An explicit declaration is optional.
- **`constraint`** names a reusable, possibly generic combination of other constraints,
  interface requirements and base-class bounds. It declares no members, has no
  instances or dispatch slots, and cannot be implemented, cast to or used as a
  value type. No anonymous member lists in bounds.

#### Structural matching

**Design decision (2026-12-13).** Initially use implicit interfaces only as generic
bounds, directly or through named constraints. For each required operation, find one
unambiguous accessible member with the same name and exact parameter and result
types after substitution, including nested nullability. Do not apply argument
conversions, contravariant parameter matching or covariant return matching.

```kotlin
implicit interface Producer<T> { fun produce(): T }

class Kennel { fun produce(): Dog = Dog() }
class Shelter { fun produce(): Animal = Dog() }
```

`Kennel` satisfies `Producer<Dog>`, not `Producer<Animal>`. `Shelter` satisfies
`Producer<Animal>`: returning a dog from its body is legal because the declared
result is `Animal`. Similarly, a method accepting `Animal` does not match a
requirement to accept `Dog`, and a result of `List<String>` does not match
`List<String?>`. Test these mismatches with both inferred and explicit conformance.

Use structural bounds when existing types should work without adapters. Prefer a
nominal interface when matching methods alone would accidentally opt a type into
a contract its author never intended.

#### Explicit conformance is a compile-time promise

```kotlin
implicit interface Printable { fun print() }

class Document { fun print() { ... } }
class Report : Printable { fun print() { ... } }

class Printer<T : Printable> {
    fun execute(value: T) { value.print() }
}
```

Both types work with `Printer`. Removing `Document.print` fails where a use requires
`Document : Printable`. Removing `Report.print` fails at the class declaration even
if no caller uses it as `Printable`. Use the same signature, accessibility and
ambiguity checks in both cases. The spelling of any `override` marker is still open.

**Adding or removing the explicit promise on an otherwise conforming type must
not change runtime semantics.** It must not make a final method virtual, pick a
different overload, introduce boxing, or change type identity or interface dispatch.
Do not use the presence of the declaration as a runtime conformance flag.

Static conformance does not imply static dispatch. In `Printer.execute`, kitc checks
`print` against `Printable`; the [generic dictionary](#generic-dictionaries-and-capabilities)
supplies the resolved operation. A final member can use a direct call, a virtual member
must honor the receiver's override, and a struct can use an [unboxed constrained call](../language/structs.md#5-reified-generics-and-constrained-calls).
No runtime member-name search is needed. Whether to allow variables of type
`Printable`, heterogeneous `List<Printable>` collections or `is` and `as` checks
against implicit interfaces remains open.

**Acceptance:** compile the same conforming type with and without the explicit promise.
Check the same selected member, derived override and unboxed struct behavior in both
versions. Then remove the member and verify the different diagnostic sites, including
an explicitly conforming type with no uses.

#### Composition

```kotlin
constraint PrintableEntity = Entity & Printable & NonNull
constraint OrderedKey<T> = NonNull & Comparable<T>
constraint Summable<T> = Addition<T> & AdditiveIdentity<T>
```

For `T : PrintableEntity`, require `T` to be `Entity` or a subclass, satisfy the
implicit `Printable` interface and meet the [non-null bound](../language/nullability.md#generic-bounds-and-map-absence).
For `K : OrderedKey<K>`, require the nominal `Comparable<K>` contract. Substitute
arguments, expand named requirements and reject cycles or incompatible base classes.
Code using a constraint can call the members its constituent contracts guarantee.
The named constraint adds neither a dispatch layer nor a new overload discriminator.

For generic math, put C#-style static operations on the constituent interfaces.
`Summable<T>` can require addition and an additive identity. A sum over empty input
needs `T.zero()` with no receiver, resolved through the dictionary or a direct call.
`static fun zero(): T` is illustrative; the spelling and whether particular numeric
interfaces should permit structural conformance remain open.

## 4. Memory: allocate less, then collect concurrently

### One managed ABI

Use one argument and result classifier for primitives, references, structs, tuples,
optionals, error results, future tagged unions and byrefs. Base it on the closed
representation, GC roots and lifetime rules. Sharing a calling convention does not
make errors and unions the same language feature. Use the same classification for
all call forms, precompiled code, JIT tiers and shape compatibility checks. Register
limits and when to use caller-owned return storage remain [open](../language/structs.md#6-internal-calling-convention-and-jit).

### Value types and byrefs

kit follows C#: classes, `struct`, `readonly struct` and `ref struct`, with the layout from
memory.md. **Byrefs are in** (decided 2026-12-10): `ref` locals, parameters and returns, as in C#.
They make `pts[i].x = 5` mutate in place, and they let `Span<T>` and friends avoid allocations
everywhere.

- **A byref is `(base ref, byte offset)`**, two slots in registers and on the stack, exactly like the
  first two fields of a span. **There are never interior pointers** into the GC heap, so the moving,
  concurrent GC never has to resolve one. Native memory uses a null `base` and an absolute offset.
- **Packed struct locals in T0.** Struct locals use the same packed byte layout as heap fields and
  array elements, so `byref<Point>` is uniform whether it points to a local (`ref.local`), a field
  (`ref.field`), or an array element (`ref.elem`). T2's SSA pass performs scalar replacement (SROA)
  for non-address-taken structs.
- Byrefs follow the ref-struct rules: never stored on the heap, never captured, never boxed. The
  type checker enforces escape rules like C#'s (`scoped`, no returning a byref to a local).
- The JIT may cache `base + offset` as a raw address **between safepoints** only.

### "Allocate less"

- Language: structs, spans, byrefs, `ImmutableArray` / `ReadOnlyArray` (no defensive copies), `StringView`.
- Build time: closed-world **interprocedural escape analysis**. Its per-function summaries
  ("parameter 0 does not escape", "the result is freshly allocated") go into the image for the JIT.
- JIT: escape analysis and scalar replacement on hot paths, helped by those summaries and by
  allocation-site profiles.
- **First closure benchmark:** compare `list.map { it * factor }` with a hand-written
  loop. Inline `map` and the known lambda, pass `factor` directly and eliminate the
  nonescaping environment and indirect call. Noncapturing closures already use
  singletons. Measure allocations and calls separately: the returned list may still
  need storage. Preserve shared mutable captures, evaluation order and exceptions;
  test an escaping closure as a control.

### Function effects: infer first

Start with compiler-inferred facts, not required annotations or a source-level
ownership system. Track whether a call may mutate or retain each argument and
whether its result is fresh or aliases an input. These are independent: a function
can retain a reference without writing through it. Use a guarantee at a virtual
call only if every possible target provides it. Treat unknown behavior conservatively.

Two useful tests for these summaries:

- **Construction:** in [N4](../language/nullability.md#n4-make-non-null-reads-trustworthy), reject
  reads of unset fields and escapes of partially initialized `this`. A helper that
  does not retain `this` might still read an unset field. Require a separate proof
  for that access, or disallow the call during construction.
- **Immutable arrays:** keep snapshot semantics for safe conversions. Start by
  eliding a copy only for a fresh, fully initialized array with no observable
  surviving alias. A read-only alias can still observe an in-place change of array
  kind. Otherwise copy. This is an optimization proposal, not a guarantee provided
  by today's `unsafeFreeze()`.

Consider optional, compiler-checked contracts later if library authors need stable
guarantees. A missed optimization must not change program behavior.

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
| world | closed, lazy materialization | closed, lazy materialization |
| precomputed | nothing beyond the IR | everything in "static facts" below, plus precompiled, prelinked code |
| code | T0 on first call | precompiled T0 for selected code (and T2 for profile-hot code), the rest T0 on first call |
| profile | collected live | an embedded training profile, plus live profiling |
| goal | fast edit-run cycle | fast startup: starts in precompiled code, hot code optimized early |

### Reflection and loading

**Fixed module graph, lazy loading.** The linker knows all declarations. Materialize
runtime descriptors, MethodTables and code as needed. The JIT may generate code for
new instantiations of known definitions. `indy` can bind or relink a typed call site
within the program; changing a mutable target invalidates dependent optimizations.
Neither mechanism loads new modules or adds subclasses to the linked hierarchy.
Hot code replacement is at most a late debugging experiment, not a runtime requirement.

**Metadata first, code on demand.** Aim to cover ordinary application use cases
without general runtime reflection. Reuse exact type and layout information needed
by the JIT and GC. Field names, annotations and visibility are additional metadata,
not something a GC reference map supplies.

- **At compile or link time:** derive typed code for known uses, e.g. generate tuple
  formatting from declared fields instead of parsing names in [Tuple.toString](../../std/Any.k).
  Do not generate a serializer for every linked type.
- **On first use:** `Json.decode<User>` could bind or generate a decoder from the
  exact `User` schema, cache it and let the JIT optimize hot calls. Two types with
  identical storage may need different decoders. Avoid walking metadata on every object.
- **Before tree shaking:** identify the metadata and callable members required by
  generated code, debugging or any supported runtime queries. Keeping a descriptor
  alone does not grant dynamic invocation or bypass visibility. The scope of a public
  reflection API remains open.

### Build facts and stable identities

Keep the structured declaration key stable across builds. Use separate fingerprints
for the exported contract (dependent recompilation), implementation IR (stale code
and profile detection), and code generation inputs (shape, ABI, dependencies and
assumptions). Persist profiles by declaration, exact instantiation, IR hash and site,
never by local MethodTable addresses, body IDs or slot numbers. A private body edit
can invalidate an inlined caller's machine code without invalidating its source module.

What the built image may carry for the JIT:

- **Static facts, computed without running anything:** CHA results (effectively-final classes and
  methods, monomorphic call sites, which become direct calls with no guard and no deopt), the set of
  generic instantiations, prebaked layouts and MethodTables, escape and purity summaries, the call
  graph, pre-interned literals, and tree-shaken code. Later, perhaps, global initializers evaluated
  at build time (as GraalVM native-image does) where they are pure.
- **A training profile** (`kit build --pgo profile`): branch counts, receiver types at call sites,
  hot instantiations, loop trip counts, and allocation-site lifetimes. Drop stale entries
  using the keys above.
- **The running app keeps profiling** (call and loop counts in T0, per-site data in T1), so it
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
may still use an in-code slow path where that is cheaper. Details in [jit.md](../internals/jit.md), "Tiering and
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
- **Preserve nullability in type identity** (refined 2026-12-13). In [D7](ir-v2.md#d7-prefix-types-and-nullability),
  `ref String` is non-null; `opt ref String` uses the same pointer layout (`0` = null).
  `opt $T` adds null to the exact argument type, flattening if it is already nullable.
  Optional primitives and structs use a presence flag and inline payload without boxing.
- **CIL-style structs and spans (2026-12-12).** No `span.*` or `struct.get`/`struct.set` IR ops;
  structs and `Span<T>` build on `byref<T>` (`ref.local`, `ref.field`, `ref.elem`, `ref.add`,
  `ref.load`, `ref.store`), `field.load`, and `box`/`unbox`, with `Span<T>` / `ReadOnlySpan<T>`
  written as regular stdlib `ref struct`s.
- **Orthogonal x86-style binary opcode encoding & compact instructions (2026-12-12).** The flat
  `u8` `(op, type)` opcode list is now a compact base opcode + `Instr::mod` prefix byte (80 base
  opcodes for 220 text spellings, image version 17), and `.kimg` stores a variable-length
  instruction stream (version 18) with LEB128 operands; the text format is unchanged.
  `Instr::site` is gone (deterministic ordinals or a sparse side table; 32-bit `imm32` + constant
  pool for 64-bit literals).
- **`switch`, `trap`, `indy`, and generic virtual/interface methods (2026-12-12).** First-class
  `switch` terminator (dense/sparse integer jumps, as on the JVM alongside `indy`), `invokedynamic`
  call sites (constant/link-time bootstraps + mutable `CallSite`s wired into T2 deopt), and generic
  virtual/interface methods via GVM + call-site ICs.
- **Prune dead C++ frontend compatibility (done 2026-12-12).** `src/front/` is gone; the C++ `Type`
  constructors are non-null, `Class.member` parsing is removed, and the frontend-only notes are dropped.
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
- **Map constraints:** decide whether to require [non-null keys and values](../language/nullability.md#generic-bounds-and-map-absence)
  and how to migrate existing callers. The bound is independent of reference storage.
- **Revisit `Any` last.** Keep today's reference bound for now. After settling constraints,
  boxing and reflection, decide which operations belong on a common reference base
  versus capabilities available to all types, and how equality across different
  closed collection types should work.

## 8. Order of work

1. **IR v2 core** ([ir-v2.md](ir-v2.md)): next restore [exact runtime nullability](../language/nullability.md)
   (N1–N3), [link structured declarations](modules.md#structured-linking) (L1–L4), then
   [share code by type shape](../internals/jit.md#shape-based-generic-code-sharing) using exact generic
   dictionaries in the existing JIT and precompiler. Enforce initialization (N4), adopt
   prefix types and `opt.*` (D7), add generic virtual/interface methods and `indy`, then
   finish P4–P6 (CIL-style structs & byrefs with packed locals, pure-stdlib spans, source
   positions, checked arithmetic) and settle the **error model**.
2. **Whole-program build passes**: establish metadata and generated-code roots before
   tree shaking. Use unguarded devirtualization only for proven single targets.
   Add `.klib` interface metadata in `module.kimg`.
3. **Green threads & C interop**: per-Task native stacks (or `g0` system stack switch), safepoint
   polls at calls/loop back-edges, `spawn` + channels, `external fun` with asmjit call stubs.
4. **Optimizing T2 backend & PGO**: once P4/errors/green-thread ABIs are fixed, build the direct
   SSA-to-LIR backend (cross-block register allocation, safepoint stackmaps, escape analysis / SROA,
   inlining guarded virtual calls, vectorization) and embedded training profiles (`kit build --pgo`).
5. **GC stages 2–5 (§4)**: region heap, then concurrent mark (and concurrent relocation /
   generations on top).
