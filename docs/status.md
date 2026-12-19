# kit implementation status

Rough planning view of the backlog in [roadmap.md](roadmap.md) and the subsystem design docs.
Percentages are estimates based on the design docs, roadmap, and current code/tests — they are not
measured line counts.

**Difficulty legend:** Very Easy = under an hour; Easy = a day or two; Medium = days to ~a week;
Hard = weeks; Very Hard = multi-month / architectural.

**Stale-doc warning:** some status notes lag the code. For example `constructor fun`/object literals
and the structural readonly proof are implemented in code and documented in [changes.md](changes.md),
but [roadmap.md](roadmap.md) still lists them as remaining. The JIT/compiler restructuring phases
are also marked complete in [restructuring.md](restructuring.md).

## Language, type system, compiler

| Item | Design state | Implementation | Done | Remaining work | Difficulty | Notes |
|---|---|---|---|---|---|---|
| Core language/IR/compiler foundation | Final | Done | 100% | None | — | Shipped |
| Traits & composition (stateful traits, `by`, selector-colored dispatch, inheritance removal) | Draft, mostly settled | Mostly done | ~90% | Resolve override/default-call/diamond/struct-trait open questions; docs sync | Easy–Medium | Stages 2A–2E done |
| Constructor functions & object literals | Final | Done | ~95% | Trait constructor parameters on classes with `constructor fun`s; edge-case tests | Very Easy–Easy | Code + `tests/compiler/construction.cpp`; roadmap is stale |
| Verifier structural readonly / definite-init proof | Final | Removed | — | None | — | Dropped: the verifier keeps only memory-safety checks (byref definite assignment stays); `val` stores are rejected by sema |
| Value classes | Draft | Not started | 0% | Finish design, implement identity-free value classes, later flattening | Hard | `object-model.md` |
| `Equatable` / `Hashable`, remove `equals`/`hashCode` from `Any` | Draft | Not started | 0% | Blocked on constraints design | Hard | `object-model.md` |
| Weak references | Draft | Not started | 0% | Finish design (weak slots, cleanup, maps), implement GC/JIT support | Medium–Hard | `object-model.md §2` |
| Constraints, implicit interfaces, generic math | Decided direction, syntax illustrative | Not started | 0% | `constraint`, `implicit interface`, `NonNull`, static interface members each require design + implementation | Very Hard | `design.md §3`, `nullability.md` |
| Struct traits / satisfying trait bounds / unboxed constrained `call.t` | Planned | Partial (generic `call.t` exists) | ~20% | Struct interfaces, split interface constraints from ref storage, generalize `call.t` | Hard | `structs.md §4–§5` |
| `ref`/`inout` parameters, `readonly struct`, `ref struct`, `scoped` escapes | Decided plan | Partial (`ref var` locals, `ref.*` ops exist) | ~20% | Param/return byrefs, escape rules, readonly/ref structs | Hard | `ir-v2.md P4`, `structs.md` |
| Spans / `StringView` / tuple → `readonly struct` | Planned | Not started | 0% | Build on byrefs; pure stdlib | Hard | Blocked on preceding row |
| Inline fields Phase 1 (dynamic inline arrays, inline `String`) | Final | Done | 100% | None | — | Shipped |
| Inline fields Phases 2–4 (zero-copy span views, fixed-size arrays, transitive inline) | Draft | Not started | 0% | Settle open syntax/semantics questions; implement each phase | Easy–Hard | `inline-fields.md` |
| `object`, immortal enums: O1 IR/runtime/JIT + O2 language | Final | Done | 100% | None | — | Shipped |
| Objects Phase O3 storage flattening (0B/1B/2B storage) | Designed | Not started | 0% | Layout, arrays/fields/structs/captures/byrefs, generic sharing, tests | Hard–Very Hard | `objects.md §6` |
| Checked arithmetic (`checked`, overflow ops) | Designed | Not started | 0% | IR modifier bit, all tiers, parser/sema/lowering | Medium | `ir-v2.md P6` |
| Prefix-type KIR syntax migration (`ref T`, `opt $T`, `$T`) | Designed | Not started | 0% | Parser/printer/kitc migration | Medium | `ir-v2.md D7` |
| `indy` call sites / `CallSite` / reflection-metadata scope | Partial design | Not started | 0% | Bootstrap protocol, linker/JIT support, metadata-root scope | Very Hard | Unblocks CHA + metadata roots |
| Error model E1–E6 | Final | Done | 100% | None | — | Shipped |
| Deferred error features (`finally`/`defer`, debug error-return traces, storable `E!T`) | Deferred design | Not started | 0% | Design + implement later | Medium | `errors.md §6` |
| Error/union-related: tagged unions / general union types | Not designed | Not started | 0% | Full design required | Very Hard / unknown | `structs.md`, `design.md` |
| Function references `::foo`, non-local returns/labels, local functions | Not/partly designed | Not started | 0% | Parser/sema/lowering/closure ABI | Medium | Deferred |
| Generic storage audit + large/GC-bearing struct return temp | Designed | Not started | 0% | Audit std collections, caller-owned result temporary | Medium | Roadmap Wave 1 #3 |
| Struct boxed-mutation policy + alias tests | Open design | Not started | 0% | Decide policy, lock with tests | Medium | `structs.md §4` |
| Nullability N1–N4 | Final | Done | 100% | Init-proof check elimination not planned | — | N1–N4 shipped |

## Runtime, GC, JIT

| Item | Design state | Implementation | Done | Remaining work | Difficulty | Notes |
|---|---|---|---|---|---|---|
| GC v2 (generational parallel stop-the-world) | Final | Done | 100% | None | — | Shipped |
| ZGC stages 2–5 (regions, concurrent mark, concurrent relocation, generational) | Agreed direction | Stage 1 only (GC v2) | ~15–20% | Regions → concurrent mark → colored pointers/relocation → ZGC generations | Very Hard | Needs safepoints/green threads for later stages |
| Compressed references | Proposal, open questions | Not started | 0% | Decide encoding/payoff, then 3 stages | Hard–Very Hard | `compressed-refs.md`, conflicts with ZGC design |
| Prebaked MethodTables + mmap-able image | Future design | Not started | 0% | Prebaked layouts/metadata/image heap/code relocation | Hard | `image.md §3` |
| 4-byte object header | Future option | Not started | 0% | Design + layout/GC/JIT changes | Hard | `object-model.md` |
| Green threads (N:1), safepoint polls, spawn/channels | Designed | Not started | 0% | Per-task stacks, safepoints at calls/back-edges, concurrency runtime | Hard | Roadmap Wave 3 #11 |
| M:N scheduler, epoll I/O, static musl runtime | Future / high level | Not started | 0% | Full designs needed | Very Hard | Later roadmap |
| Tearing prevention / safe publication | Designed | Not started | 0% | Atomic-width flattening, barriers; needed with M:N | Medium–Hard | `object-model.md §4` |
| Tiered JIT T0–T3, OSR, deopt, SSA, basic check elision, inlining | Final | Done | 100% | None | — | Shipped |
| JIT restructuring Phase 1 | Final | Done | 100% | None | — | `restructuring.md` marks complete; roadmap is stale |
| Compiler restructuring Phases 1–3 | Final | Done | 100% | None | — | — |
| Restructuring Phase 4–5 (invariants, recipes, doc-link/manifest checks, conventions) | Planned | Partial | ~35% | Remaining invariants/recipes, dependency boundaries, large-file warnings, conventions | Very Easy–Easy | Doc-link + compiler manifest check done (`tools/check_docs.py`) |
| Cheap/medium SSA optimizations (wider ranges, load CSE, type-test elimination, loop regs, guarded inlining, etc.) | Designed catalog | Partial; some done | ~25–35% of catalog | Remaining entries in `jit-optimizations.md` “Planned” | Easy–Hard | Fine-grained slices |
| Cross-block register allocation, escape analysis, vectorization, `--pgo` | Designed, gated | Not started | 0% | New SSA backend/spill protocol, escape analysis, profile persistence | Very Hard | Blocked on green threads/ABI |
| Struct SSA / SROA / struct inlining | Designed | Not started | 0% | Byref alias rules, GC-aware struct frames, SROA | Very Hard | After struct safety fixes |
| Profile-guided builds (`kit build --pgo`) | Designed, high level | Not started | 0% | Profile format, persistence, T3 precompile | Hard | Also part of observability `.kprof` |

## Tooling, observability, modules, C interop

| Item | Design state | Implementation | Done | Remaining work | Difficulty | Notes |
|---|---|---|---|---|---|---|
| Tooling Phase 0 foundations (`SourceText`/`Span`, trivia, JSON, stdin/flush, parser recovery) | Draft design | Mostly done | ~80–85% | Remaining parser recovery/structural diagnostic polish | Easy–Medium | Many pieces landed with LSP/CLI |
| `kit fmt` + `--fix` | Design draft | Done/substantially done | ~95% | Edge cases/polish only | Very Easy–Easy | CLI exists |
| `kit lsp` v1–v2 | Design draft | Done | ~90% | LSP v3: code actions, CodeLens, go-to-type/impl, workspace symbols, incremental analysis | Medium | Check individual capabilities |
| `kit doc`, semantic query/refactor CLI | Design draft | Done/substantially done | ~95% | Polish, more code actions sharing with `--fix` | Easy | `kit query/doc/refactor` exist |
| VS Code extension + Zed wiring | Draft | Partial | ~40–50% | Marketplace polish, Test Explorer, tasks/matchers, syntax refresh, Zed LSP wiring | Easy–Medium | Scaffolds exist |
| Observability Stage O1 (JIT report, `--perf-map`, live `--heap-summary`) | Draft | Not started | 0% | Structured report + JSON + flags | Easy–Medium | `observability.md` |
| Observability Stage O2 (`.kprof`, CPU/allocation sampling, `kit prof`) | Draft | Not started | 0% | Artifact format, collectors, query CLI | Hard | Shared with `--pgo` |
| Observability Stage O3 (`.kheap`, dominators, `kit heap`) | Draft | Not started | 0% | Snapshot writer/query CLI/export | Hard | — |
| Observability Stage O4 (`kit debug` DAP + agent JSON mode) | Draft | Not started | 0% | Local-var metadata, debug hooks, dual frontends | Very Hard | Depends on safepoints/green threads for full support |
| REPL (`kit repl`) | Deferred | Not started | 0% | Not planned | Easy–Medium | Out of scope for now |
| Modules M1–M5, structured linking L1–L4 | Final | Mostly done | ~90% | Interface metadata from `module.kimg`, interface hash/cache, `import ... from`, DCE extension | Medium | `modules.md §4–§5` |
| `import ... from <module>` | Designed | Not started | 0% | Parser/sema/module resolution + ambiguity tests | Easy–Medium | Wave 2 #7 |
| `.klib` interface from image + interface hash / IR cache | Designed | Not started | 0% | Image visibility/source-type metadata, hash, cache | Medium–Hard | Wave 2 #6 |
| Link-time DCE extension (unused types/overloads) | Designed | Partial (functions/globals/trait methods) | ~60% | Extend pruning; tests | Medium | Wave 2 #5 |
| Module §6 open items (remote deps, lockfiles, global/whole-module imports, bundle signing/deflate, richer test runner) | Not designed | Not started | 0% | Design + implementation per item | Medium–Hard per item | None decided |
| C interop Stages 1–2b + 3a (`@C`, intrinsics, static libs, `NativeBuffer`, `NativePtr`, `NativeHandle`, `sizeOf`/`alignOf`) | Final | Done | ~80% of design doc | — | — | Shipped |
| C interop later slices (structs by value, narrow ints, variadics, callbacks, pointer/typed reads, buffer ownership transfer/slices, direct call marshalling, more intrinsics) | Partial / open | Not started | ~0% | Later stages, some need design; dynamic linking deliberately deferred | Medium–Very Hard | `c-interop.md §8` |
| Docs/roadmap sync (stale completion marks) | — | Done | 100% | None | — | Completed: roadmap #1/#2/#13 and object-construction status updated |

## Quick take

- **Largest remaining core bets:** constraints/generic math, spans/byrefs/readonly structs, value
  classes + storage flattening, ZGC stages 2–5, compressed refs, `indy`/metadata/CHA.
- **Biggest ready-to-build engineering blocks:** observability (O1–O4), green threads, JIT
  optimization backlog, C interop later stages, tooling v3.
- **Smallest complete items right now:** roadmap/doc sync, a restructuring Phase 5 doc-link check,
  or a single narrow JIT/stdlib slice such as remaining `kit fmt`/LSP polish.
