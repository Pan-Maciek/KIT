# kit roadmap

The single place for project status and the order of work. Subsystem docs hold the design and
specs; this page says what is shipped, what is open, and what comes next.

**Difficulty:** Easy = a day or two; Medium = days to a week; Hard = weeks; Very Hard =
multi-month / architectural.

## Shipped

- **IR & image:** typed register IR with base-opcode + modifier encoding, compact `.kimg`
  bytecode (format version 35), `switch`/`trap`, closures, unboxed optionals, generic IR and
  generic virtual/trait methods, per-instruction source positions in stack traces, self-contained
  executables ([ir.md](internals/ir.md), [image.md](internals/image.md)).
- **Self-hosted compiler & modules:** unified `kit` executable verified by a fixed-point
  bootstrap; `kit.toml` projects, `.klib` bundles, `std` as a module, modules M1–M5 and structured
  linking L1–L4, link-time DCE of functions/globals/trait methods, `@Test` runner
  ([modules.md](design/modules.md)).
- **Objects & traits:** final classes, stateless `trait`/`sealed trait`
  and selector-colored O(1) dispatch, `by` delegation, `constructor fun` + object literals with the
  no-`this` construction rule, `object` declarations and immortal enums (O1 + O2), inline fields
  Phase 1 including inline `String`, compact 8-byte header with weak identity
  ([traits-and-composition.md](design/traits-and-composition.md),
  [construction.md](design/construction.md), [objects.md](design/objects.md),
  [inline-fields.md](design/inline-fields.md), [object-model.md](design/object-model.md)).
- **Type system:** exact runtime nullability N1–N4, unsigned and sized integers, width integers
  (`UInt3`), numeric enums/flags and packed layouts (numeric N1–N5), `Char`,
  `ImmutableArray`/`ReadOnlyArray`, structs with sequential/explicit layouts and generic structs,
  `ref var` locals ([reference.md](language/reference.md),
  [nullability.md](language/nullability.md), [numeric-types.md](design/numeric-types.md)).
- **Errors:** error values and error sets, `E!T`, `try`/`catch` forms, `rdx` error channel, and
  zero-happy-path-cost exceptions (E1–E6, [errors.md](design/errors.md)).
- **Effects P1a:** inferred effects, `kit query effects`, `getter-writes`
  ([effects.md](internals/effects.md)).
- **C interop stages 1–2b, 3a:** `@C`, `@Intrinsic`, static libraries, `NativeBuffer`,
  `NativePtr`, `NativeHandle` (adopt/release), `sizeOf`/`alignOf` ([c-interop.md](design/c-interop.md)).
- **Runtime & JIT:** generational parallel stop-the-world GC (GC v2, [memory.md](internals/memory.md));
  tiered x86-64 JIT T0–T2 with OSR, deopt, guarded devirtualization, nested inlining, SSA with
  value numbering, LICM, null/bounds-check elision, precompiled T0 and generic code sharing
  ([jit.md](internals/jit.md), [jit-optimizations.md](internals/jit-optimizations.md)).
- **Tooling:** `kit fmt` (+`--fix`), `kit lsp` (v1, v2 and most of v3), `kit doc`, `kit query`,
  `kit refactor`, `kit todos`, VS Code extension with Test Explorer, Zed wiring, `kit.console`
  command-line library ([tooling.md](design/tooling.md), [console.md](design/console.md)).
- **Repository structure:** JIT split into real translation units, compiler split by
  responsibility, verification moved into Kit, IR linking separated, subsystem READMEs, doc-link
  and compiler-manifest checks ([tools/check_docs.py](../tools/check_docs.py)).

---

## Design track

Open designs, ordered by leverage and dependencies. Settle each before building on it.

| # | Design | State | Unblocks | Docs |
|---|---|---|---|---|
| 1 | **Construction follow-ups:** verifier construction rule, `lateinit` as an IR field kind, fill-at-creation array constructors (`Array.fill`/`resize`/`of`), drop `defaultValue<T>()` from collections. Construction cycles are an open question. | Agreed, not started | Removes null checks on non-null fields | [construction.md](design/construction.md) |
| 2 | **Scoped types & arenas — allocate less (current focus):** first scoped classes and structs with lexical escape rules, then reusable arena regions and inferred region arguments. Later: `ref` params, borrowed views (`Span<T>`) | Draft | Less GC allocation, `Span<T>`/`StringView`, self-hosted JIT | [lifetimes.md](design/lifetimes.md), [allocators.md](design/allocators.md), [context.md](design/context.md), [spans.md](design/spans.md) |
| 3 | **Equality & value classes:** `Equals<T>`, `Hashable`, conditional array `==` (remove `equals`/`hashCode` from `Any`), value classes, weak references | Draft | Flattening, generic equality | [equality.md](design/equality.md), [object-model.md](design/object-model.md) |
| 4 | **Constraints & generic math:** named constraints, implicit interfaces, `NonNull`, `Map` key/value bounds, static trait members | Direction decided, syntax illustrative | #3, std collections | [constraints.md](design/constraints.md), [nullability.md](language/nullability.md) |
| 5 | **Struct traits & boxed-mutation policy:** unboxed constrained `call.t`, defensive copies on boxes, `readonly struct`, tuple → `readonly struct` | Planned | Generic code over structs | [structs.md](design/structs.md) |
| 6 | **Rest of the JIT-in-Kit foundations:** contracts/purity, no-managed-allocation effect, host encoder with caller-owned output | Draft | Self-hosted JIT | [self-hosted-jit.md](design/self-hosted-jit.md), [proofs.md](design/proofs.md) |
| 7 | **`indy` & reflection/metadata scope:** `CallSite` bootstrap protocol, which metadata survives tree shaking | Partial design | Metadata-root passes | [ir.md planned extensions](internals/ir.md) |
| 8 | **Native pointers:** typed single-object pointers, managed owners with synchronous `free()`, scoped native arrays | Draft | C interop later slices | [pointers.md](design/pointers.md) |
| 9 | **Live sessions:** a long-lived compiler with cheap program branches, live scripts, probes, branch comparison and training runs for PGO. First step: a daemon with simple incremental compilation behind the CLI | Proposal | Interactive work for people and agents | [live-sessions.md](design/live-sessions.md) |
| 10 | **Agent workflow:** fast landings with related tests only, a background checker for `main`, faster rebuilds | Proposal | Many agents working at once | [agent-workflow.md](design/agent-workflow.md) |
| — | **Deferred to the future GC work:** ZGC stages 2–5 and compressed references. They conflict (colored pointers vs 32-bit refs) and are decided together then. | Proposals | — | [design.md](design/design.md#gc-a-zgc-style-collector), [compressed-refs.md](design/compressed-refs.md) |
| — | Not designed yet: tagged unions / general union types; function references `::foo`, labels and non-local returns, local functions; `finally`/`defer`, error-return traces, storable `E!T`; remote deps, lockfiles, bundle signing | — | — | [errors.md §6](design/errors.md), [modules.md](design/modules.md) |

---

## Implementation track

Ordered so ready work compounds without being invalidated by upcoming designs.

### Wave 1 — ready now

1. **Struct safety** ([structs.md](design/structs.md)): audit generic storage
   (`allocArray<T>`/`defaultValue<T>` with reference-bearing structs in `List`/`Set`/`Map`), and a
   caller-owned result temporary for large or GC-bearing struct returns. *Medium.*
2. **Compiler representation cleanups** (from a December 2026 review of `compiler/`). Done:
   structured IR types in lowering, operator metadata on `BinaryOp`, sealed member-call targets,
   shared primitive and width metadata, enum-based visibility/layout/effect flags, diagnostic
   dedup sets, one `desugared` link on `Expr`, a shared built-in property table (`BuiltinProp`),
   and `ArrayKind.entries`-derived array-kind lookups. Remaining, roughly in order of payoff:
   1. A registry of well-known std declarations instead of name + `isStdlib` lookups.
   2. Derive the remaining primitive tables (reserved names, generated op-table spelling) from
      `SemTypeKind.entries` / `TypeKind.entries`.
   3. Typed modifiers and declaration sites in the parser: replace `DeclMods` bools, the
      string modifier ladder and the duplicated soft-keyword lists in `ParserCursor`/`Lexer`/
      `Completion` with `DeclSite` (`TopLevel`/`Member`) and a `Modifier` lookup.
   4. A generic AST child walker.
   5. Lookup indexes in sema, lowering, image writer and linker: overload lists in
      `MemberLookup`, nullability twins, `topKey`/overload caches, cached IR signatures,
      per-class field maps and vtable/field lookup in the image writer and linker.
3. **Independent compiler projects:** extract common semantics, compiler IR, frontend, image,
   tooling and CLI projects; keep the assembler independent
   ([self-hosted-jit.md §5](design/self-hosted-jit.md)). *Medium.*

### Wave 2 — toolchain

4. **Link-time DCE** for unused types and individual overloads. *Medium.*
5. **`.kimg` interface metadata, interface hash & dev-mode IR cache:** type-check `.klib`
   dependencies from `module.kimg`, cache unchanged modules in `kit run`. *Medium–Hard.*
6. **`import ... from <module>`** for cross-module name ambiguities. *Easy–Medium.*
7. **Numeric N6:** `kit query layout`, JSON and graphical LSP layout hover. *Medium.*
8. **Tooling polish:** incremental/cached analysis in `kit lsp`, Marketplace publishing,
   interactive console input (`prompt`, `confirm`, `select`, `password`). *Easy–Medium each.*
9. **Repository hygiene:** document critical invariants beside the code that enforces them;
   extend [change recipes](changes.md); check dependency boundaries; warn about unusually large
   files; record naming/placement conventions in [AGENTS.md](../AGENTS.md). *Easy.*

### Wave 3 — JIT & runtime systems

10. **Cheap and medium SSA optimizations** — the Planned list in
    [jit-optimizations.md](internals/jit-optimizations.md). Measure first: a benchmark set
    (self-compile, collection loops, trait and closure calls, `Int?`), counts of why bodies are
    rejected from inlining or SSA, and an OSR live-in coverage check. Then `array.len` CSE, wide
    registers in SSA, guarded trait/closure inlining as a CFG diamond with load elimination, range
    facts, and loop work. *Easy–Hard per entry.*
11. **Observability O1:** structured JIT report, `--perf-map`, live `--heap-summary`
    ([observability.md](design/observability.md)). *Easy–Medium.*
12. **Green threads (N:1):** per-task stacks, safepoint polls at calls and back-edges, `spawn` +
    channels; coordinate task context with Design #2 (inferred regions). *Hard.*
13. **C interop later slices:** structs by value, narrow ints, variadics, callbacks, buffer
    slices and ownership transfer ([c-interop.md](design/c-interop.md)); dynamic linking deferred.
    *Medium–Very Hard.*

### Wave 4 — blocked

| Work | Waits on | Docs |
|---|---|---|
| Value classes, weak references, objects O3 (1-byte enum/nullable flattening) | Design #3 | [object-model.md](design/object-model.md), [objects.md](design/objects.md) |
| Inline fields Phases 2–4 (span views, fixed-size arrays, transitive inline) | Designs #2, #3 | [inline-fields.md](design/inline-fields.md) |
| Scoped types, arenas, `ref` params, `Span<T>`, `StringView`; struct traits, `readonly struct` | Design #2; Designs #4, #5 | [lifetimes.md](design/lifetimes.md), [spans.md](design/spans.md) |
| Classes and dispatch slots saved in the image (types, literals and code are) | — | [image.md §3](internals/image.md#3-future) |
| Metadata-root passes | Design #7 | [ir.md](internals/ir.md) |
| Observability O2–O4 (`.kprof`, `.kheap`, `kit debug`), `kit build --pgo` | O1; green threads for full debugging | [observability.md](design/observability.md) |
| Cross-block register allocation, escape analysis, vectorization, struct SROA | Green threads | [jit-optimizations.md](internals/jit-optimizations.md) |
| ZGC stages 2–5 (regions → concurrent mark → concurrent relocation → generations), tearing prevention | Safepoint polls | [design.md](design/design.md), [object-model.md](design/object-model.md) |
| 4-byte object header | Design pass | [object-model.md](design/object-model.md) |
| M:N scheduler, epoll I/O, static musl runtime | Green threads | — |

### End of track — delayed

14. **Checked arithmetic:** `checked(expr)` / `checked { }` and an overflow-checking IR modifier
    bit across all tiers. Delayed from Wave 1 to the end of the implementation track. *Medium.*

## Open questions

Cross-cutting questions without a single owning doc. Per-design questions stay in each doc.

- **Construction cycles:** how two objects that refer to each other are built without `this` in
  initializers ([construction.md](design/construction.md)).
- **`Any`:** revisit it last, after constraints, boxing and reflection. Decide which operations belong on
  a common reference base and which are capabilities of every type.
- **Union types:** a separate feature from errors, if ever. Errors are not unions.
- **Struct ABI:** register limits, and when large structs use caller-owned return storage
  ([structs.md §6](design/structs.md#6-internal-calling-convention-and-jit)).
- **Reflection scope:** which metadata is public beyond what the GC and JIT need. **Precompiled code
  selection:** what `kit build` precompiles beyond "everything reachable".
- **Optimizer ideas, not planned:** closed-world escape summaries in the image, build-time evaluation of
  pure global initializers, immutable-array snapshot copy elision, a non-null `ArrayList`
  specialization, and hot code replacement as a debugging experiment.
- **Naming clashes to resolve before implementing:** `Span` (already the source-location struct in
  `compiler/syntax/SourceText.kit`) and `Arena` (already the runtime MethodTable arena)
  ([spans.md](design/spans.md), [allocators.md](design/allocators.md)).
- **Native ownership:** whether `NativeHandle.adopt` should keep accepting any `NativePtr`
  ([pointers.md](design/pointers.md)).

## Self-hosted JIT milestones

After Designs #2 and #6, follow the [delivery plan](design/self-hosted-jit.md). A reordering based on
measurements is [proposed](design/jit-in-kit-plan.md):

1. Build the [Kit assembler](design/assembler.md) and baseline it against C++ using T0
   precompilation, covering the whole JIT including cold paths.
2. Add non-speculative T2 precompilation; port the optimizing tiers and compare with C++.
3. Produce host-native AOT objects; verify bootstrap and fixed points before retiring the C++ JIT
   and AsmJit.
4. Long term: a freestanding JIT with explicit runtime imports; a collector in Kit after that.
