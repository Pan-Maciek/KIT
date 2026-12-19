# kit roadmap

The single prioritized backlog for kit: what is already done, what needs design
first, and what is ready to implement now. Detailed specifications and subsystem
checklists stay in their own documents (linked below); this page owns the order
of work.

## Shipped foundation

- **IR & binary image:** typed register IR with orthogonal base-opcode + modifier
  encoding, compact variable-length `.kimg` bytecode stream, `switch`/`trap`,
  closures, unboxed optionals (`opt.*`), generic IR, generic virtual/interface
  methods, and self-contained executables ([ir.md](internals/ir.md),
  [image.md](internals/image.md)); per-instruction source positions in the IR and
  image, shown in stack traces ([ir.md](internals/ir.md#source-positions)).
- **Self-hosted compiler & modules:** unified `kit` executable (`compiler/` +
  `driver/` + `kitrt`) verified by 2-stage fixed-point bootstrap; `kit.toml`
  projects, `.klib` bundles, `std` as a module, structured linking (L1–L4), and
  `@Test` runner ([language.md](language/language.md),
  [modules.md](design/modules.md)).
- **Type system & structs:** exact runtime nullability (N1–N4), unsigned
  primitives, `Char`, `ImmutableArray`/`ReadOnlyArray`, structs with sequential
  and explicit layouts, reference fields, generic structs, `Point?` / `T?`,
  `ValueLayout` descriptors, and verified box links
  ([nullability.md](language/nullability.md), [structs.md](language/structs.md)).
- **Error model:** error values (`error object`/`error class`, root `Error`,
  structural Zig-style error sets, `E!T`/`!T`, error-set polymorphism
  `error E = {}`, `try`/`try?`/`try!`/`try ... catch`, `std/kit/collection/Result.kit`,
  error-polymorphic `List` HOFs, dedicated `rdx` return channel) and
  zero-happy-path-cost exceptions (`throw`, `try { } catch`, cold handler
  tables, stack traces, catchable runtime faults, `std/kit/core/Exception.kit`;
  [errors.md](design/errors.md)).
- **Runtime & JIT:** compact 8-byte object header with offset-based `MethodTable`
  arena and weak identity (no `identityHash`/`hash.ref`,
  [object-model.md](design/object-model.md)); generational parallel stop-the-world
  GC (GC v2, [memory.md](internals/memory.md)); tiered x86-64 JIT (T0/T1/T2, OSR,
  deopt, guarded devirtualization, branch pruning, small-call inlining, in-memory
  SSA with constant folding and null/bounds-check elision, precompiled T0, and
  generic code sharing, [jit.md](internals/jit.md),
  [jit-optimizations.md](internals/jit-optimizations.md)).

---

## Design track

Open designs, ordered by leverage and dependencies. Settle each before
implementing features that depend on it.

1. ~~**Object model: 8-byte header & identity**~~ **Done** ([object-model.md](design/object-model.md))
   — compact 8-byte header, offset-based `MethodTable` arena, and weak identity
   (`identityHash`/`hash.ref` removed) are implemented. Remaining items from
   that doc: `Equatable`/`Hashable` (with Design #3), value classes (with
   Design #2), and weak references (Wave 4).
2. **Object construction, traits & inline fields**
   ([object-construction.md](design/object-construction.md),
   [traits-and-composition.md](design/traits-and-composition.md),
   [inline-fields.md](design/inline-fields.md))
   — replace classic class inheritance (`open`/`abstract`/`sealed class`, `interface`) with
   stateful `trait` / `sealed trait` (uniform-offset aligned, O(1) selector-colored dispatch),
   `by` delegation (traits & zero-allocation `struct` property delegates), and `private inline val`
   flat array storage, keeping compact class syntax alongside constructor functions, object
   literals, readonly/initialization proofs, and value classes. Traits, `by` delegation, inline
   fields Phase 1 (including inline `String`), constructor functions, object literals, verifier
   readonly/definite-init proofs, and removal of class inheritance/vtables/`call.virt`
   are done; what remains here is value classes (plus open trait questions and inline fields
   Phases 2–4), and [initialization.md](design/initialization.md): a verifier construction rule,
   `lateinit` as an IR field kind, and fill-at-creation array constructors.
3. **Constraints** ([design.md §3](design/design.md#named-constraints-and-generic-math),
   [nullability.md](language/nullability.md#generic-bounds-and-map-absence)) —
   `constraint`, `implicit interface`, `NonNull`, `Map` key/value bounds, and
   `static` interface members for generic math.
4. **Struct interfaces, boxed mutation policy & byrefs**
   ([structs.md §4–§5, §7](language/structs.md#4-boxing-verified-metadata-ordinary-ir-operations))
   — unboxed constrained `call.t`, defensive-copy policy on boxes, `ref`/`inout`
   parameters, `readonly struct` and [scoped types](design/lifetimes.md) with lexical escape rules.
   *Unblocks `Span<T>`, `StringView`, and tuple → `readonly struct` migration.*
5. **`indy` & reflection/metadata scope**
   ([design.md §5](design/design.md#reflection-and-loading),
   [ir-v2.md D8](design/ir-v2.md#d8-switch-trap-indy-and-generic-virtualinterface-methods-decided-2026-12-12))
   — `CallSite` / bootstrap protocol and which metadata/members survive tree
   shaking. *Unblocks whole-program CHA and metadata-root passes.*
6. ~~**Error model**~~ **Done** ([errors.md](design/errors.md)) —
   `error object`/`error class`, root `Error`, structural Zig-style error sets,
   `E!T`/`!T`, error-set polymorphism, `try`/`try?`/`try!`/`try ... catch`,
   `std/kit/collection/Result.kit`, dedicated `rdx` error-return channel, and zero-cost
   exceptions (`throw`, `try { } catch`, stack traces, catchable runtime faults,
   `std/kit/core/Exception.kit`). Implemented (Phases E1–E6); unblocks freezing the
   optimizing T2 ABI. Deferred: `finally`/`defer`, debug error return traces,
   and first-class storable `E!T`.
7. **Developer & agent tooling** ([tooling.md](design/tooling.md)) —
   zero-copy `SourceText`/`Span` + opt-in lexer trivia, `std/kit/json/Json.kit`, zero-config
   LLM-token-efficient `kit fmt` (with `--fix`), integrated `kit lsp`, `kit doc` +
   semantic search/modify CLI, and VS Code Marketplace extension (with Test Explorer).
8. **Runtime observability, profiling & debugging** ([observability.md](design/observability.md)) —
   unified `.kprof` profile artifact (shared with future `--pgo`), CPU sampling +
   exact method timing & per-method memory allocation, structured JIT code &
   optimization inspection (`--perf-map`, runtime capture + offline tier inspect),
   precise heap histograms & `.kheap` dumps (dominators, retaining paths, leak diff),
   and agent-capable `kit debug` (DAP + scriptable JSON mode; Wave 1 #2 source
   positions are done).
9. **Singleton objects (`object`), immortal enums & compact flattening** ([objects.md](design/objects.md)) —
   top-level Kotlin-style `object` declarations unified with `error object` and `enum class`
   (immortal `ImmutableArray<E>` for `E.entries`), IR-level `class ... immortal N [init F]`,
   `const.obj` and `const.entries`, load-time contiguous immortal storage (with `RootRegistry`
   rooting for ref-bearing classes), JIT constant-address inlining and pointer-compare `is`/`as`,
   and Phase 2 zero-byte (`Foo`) / 1-byte (`Foo?`, `Enum`, `Enum?`) storage flattening in arrays,
   fields, structs, and captures. O1 (IR, runtime, JIT) and O2 (language) are done; O3 (flattening) is open.
10. **Language foundations for a JIT written in Kit**
    ([design draft](design/self-hosted-jit.md)) — design these before porting the JIT.
    1. Follow the [scoped types implementation plan](design/scoped-plan.md) with #3–4.
       Start with [lexical lifetimes](design/lifetimes.md), then GC-visible
       frames, [reusable arenas](design/allocators.md) and [inferred region arguments](design/context.md).
    2. Coordinate inherited task context with green threads and a checked
       no-managed-allocation effect with [effects](design/proofs.md).
    3. Follow the [numeric types design](design/numeric-types.md) and
       [implementation plan](design/numeric-plan.md). `Byte` is `UInt8`, and
       local integer widths wrap. Add numeric enums and flags, then packed
       layouts and graphical layout inspection.
    4. Exercise these decisions on a host x86-64 encoder with caller-owned output.
       Defer the exact VM interface until the lifetime rules are clear.

---

## Implementation track (already designed)

Ordered so ready work compounds without being invalidated by upcoming designs.

### Wave 1 — High-ROI foundations (ready now)

1. ~~**JIT Phase 1 restructuring**~~ **Done**
   ([restructuring.md](restructuring.md#phase-1--jit-compilation-boundaries))
   — replaced the 14 `src/jit/*.inc` fragments with real `.cpp`/`.h` translation
   units.
2. ~~**Source positions in IR & `.kimg`**~~ **Done**
   ([ir.md](internals/ir.md#source-positions), [ir-v2.md P6](design/ir-v2.md#phases)) —
   compact file/line/column side table (image version 32), used by stack traces and
   available to later PGO.
3. **Struct safety fixes** ([structs.md §6–§7](language/structs.md#6-internal-calling-convention-and-jit)):
   - Generic storage audit (`allocArray<T>` / `defaultValue<T>` in `List`, `Set`,
     `Map` with reference-bearing structs).
   - Caller-owned result temporary for large or GC-bearing struct returns
     (removes the fragile popped-window convention before green threads).
4. **D7 KIR prefix-type syntax** ([ir-v2.md D7](design/ir-v2.md#d7-prefix-types-and-nullability))
   — migrate KIR parser, printer, and kitc to `ref String`, `opt $T`, `$T`.

**Independent compiler project split** ([project boundaries](design/self-hosted-jit.md#5-projects-and-runtime-boundary)).
Extract common semantics, compiler IR, frontend, image, tooling and CLI projects.
Keep the assembler independent and JIT representations private. Validate the
bootstrap and dependency graph as each project moves. This can start before AOT.

### Wave 2 — Toolchain & heap hygiene

5. **Link-time dead-code elimination** ([modules.md M5](design/modules.md#5-implementation-plan))
   — standalone builds prune unreachable functions, globals and trait methods
   across modules. Extend this to unused types and individual overloads.
6. **`.kimg` interface metadata, interface hash & dev-mode IR cache**
   ([modules.md §4](design/modules.md#4-library-bundle-klib-initial-format-chosen-by-claude-may-change))
   — type-check `.klib` dependencies from `module.kimg` instead of bundled
   `src/`, and cache unchanged modules in `kit run`.
7. **`import ... from <module>`** ([modules.md §2](design/modules.md#namespaces-and-identity))
   — resolve cross-module name ambiguities.
8. ~~**Inline `String` bytes into `StringObject`**~~ **Done** ([inline-fields.md](design/inline-fields.md),
   [ir-v2.md P5](design/ir-v2.md#phases),
   [design.md §4](design/design.md#gc-a-zgc-style-collector)) — `private inline val` array fields
   removed the extra `ImmutableArray<UByte>` indirection and the trailing NUL, and with them the
   last `load_ref` GC barrier exception (`StringObject::c_str()`).
9. **Checked arithmetic** ([ir-v2.md P6](design/ir-v2.md#phases)) —
   `checked(expr)` / `checked { }` and overflow-checking IR modifier bit.

### Wave 3 — JIT quick wins & runtime systems

10. **Cheap & medium SSA optimizations** ([jit-optimizations.md](internals/jit-optimizations.md#planned))
    — compare fusion, redundant write-through elimination, wider bounds-check
    ranges, CSE / redundant loads, LICM, type-test elimination, null profiles,
    inlining guarded virtual calls, and struct SROA (`ref.local` → `ref.field`).
11. **Green threads (N:1)** ([design.md §8](design/design.md#8-order-of-work)) —
    per-Task native stacks (or `g0` switch), safepoint polls at calls and loop
    back-edges, `spawn` + channels. Coordinate task context with Design #10.
12. **C interop (`@C`, `@Intrinsic`, `external fun`)** ([c-interop.md](design/c-interop.md)) —
    Stages 1–2b and 3a are done (static C libraries, asmjit C-ABI stubs, JIT intrinsics,
    `NativeBuffer`/`NativePtr`/`NativeHandle`, C struct layout); later slices (structs by value,
    callbacks, ownership transfer, dynamic linking) remain.
    - Follow the [native pointer design](design/pointers.md) and
      [implementation plan](design/pointers-plan.md) for typed single-object access.
    - Add managed owners with synchronous `free()` and exactly-once fallback
      cleanup outside GC pauses. Validate alias and borrow races before exposing
      scoped native arrays.
13. ~~**Compiler restructuring (Phase 2)**~~ **Done**
    ([restructuring.md](restructuring.md#phase-2--compiler-responsibilities))
    — `SemaBody.kit`, `Lower.kit`, `Sema.kit`, and `Parser.kit` split by responsibility.

### Wave 4 — Blocked on designs (wait to avoid rework)

| Work | Waits on | Reference |
|---|---|---|
| Weak references, prebaked MethodTables & mmap-able image | Wave 2 inline `String` bytes (weak refs still need design) | [object-model.md](design/object-model.md), [image.md §3](internals/image.md#3-future-an-mmap-able-image) |
| Whole-program CHA & metadata roots | Design #5 (`indy` & reflection metadata) | [design.md §5](design/design.md#reflection-and-loading) |
| Struct interfaces, `ref` params, `readonly struct`, scoped types, `Span<T>`, `StringView`, tuple migration | Designs #3, #4 and #10 | [scoped plan](design/scoped-plan.md), [structs.md](language/structs.md), [ir-v2.md P4–P5](design/ir-v2.md#phases) |
| Full T2 backend (cross-block regalloc, escape analysis, vectorization) & `--pgo` | Wave 3 green threads (Design #6 ABI is done) | [jit-optimizations.md](internals/jit-optimizations.md#large) |
| ZGC stages 2–5 (regions → concurrent mark → concurrent relocation → generations) | Wave 2 inline `String` + Wave 3 safepoint polls | [design.md §4](design/design.md#gc-a-zgc-style-collector) |
| M:N scheduler, epoll I/O, static musl runtime, restructuring Phases 4 & 5 | Later | [status.md](status.md), [restructuring.md](restructuring.md) |

### Numeric types and binary layouts

The [N1–N6 plan](design/numeric-plan.md) can progress alongside scoped types.

1. Introduce canonical names and verify bootstrap compatibility.
2. Implement constrained widths and numeric enums with unnamed values handled by `else`.
3. Define both endian mappings before lowering packed fields and `@BitOffset` overlays.
4. Share layout data between `kit query layout`, JSON and graphical LSP hover.
   Check the diagrams against actual bytes before using packed records in the JIT.

### Self-hosted JIT milestones

After Design #10, use the [delivery and bootstrap plan](design/self-hosted-jit.md#6-delivery-and-bootstrap).
These milestones build on the waves above. Only host code generation is in scope.

1. Develop the [Kit assembler](design/assembler.md) and baseline against C++
   using existing T0 precompilation. Follow the [encoder plan](design/assembler-plan.md)
   for instruction tests, fixups and fixed-capacity scratch recovery.
   Validate complete coverage of the JIT itself, including cold paths.
2. Add non-speculative T2 precompilation. Port optimizing tiers and compare behavior
   with C++. Reuse Design #8 profiles for optional training when PGO is available.
3. Produce host-native AOT objects. Verify historical bootstrap, seed promotion
   and fixed points before retiring the C++ JIT and remaining AsmJit dependencies.
4. Long term, make the JIT freestanding with explicit runtime imports and scratch
   storage. Revisit a collector written in Kit separately after that milestone.
