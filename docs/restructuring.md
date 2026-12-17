# Repository restructuring plan

Goal: a contributor or agent can find the owner of a behavior, its contract and
a focused test without reading an entire subsystem. Split by responsibility,
not to hit a line count.

**Next: remaining Phase 4 invariants and recipes, then Phase 5 checks.** Phases 1,
2 and 3 are complete. Recommended order was 1 → 4 → 2 → 3 → 5; keep the navigation
guides and recipes current as ownership moves.

## Completed groundwork

- [x] Organize compiler sources by phase, CLI code under `src/cli/`, and tests by subsystem.
- [x] Use one [compiler manifest](../compiler/kit.toml) across builds and bootstrap.
- [x] Extract generic inference, overload checks, binary operator rules, program lowering,
  signatures, struct lowering and equality dispatch.
- [x] Split JIT emission by responsibility within one translation unit.
- [x] Add [agent guidance](../AGENTS.md), [architecture](architecture.md) and [change recipes](changes.md).

## Phase 1 — JIT compilation boundaries

- [x] Replace the 14 handwritten `.inc` fragments under `src/jit/` with private headers
  and independently compiled `.cpp` files. Start with `jit_internal.h` and
  `codegen/body_compiler.h`. Keep shared templates visible to their callers.
- [x] Separate lifecycle management, runtime helpers and code generation. Make
  dependencies explicit without exposing implementation details through `jit.h`.
- [x] Register the sources in CMake. Verify a clean build and confirm that editing
  one emitter recompiles its object without rebuilding unrelated emitters.

Phase 1 uses a HotSpot-inspired split: `share/` holds portable JIT logic,
`cpu/x64/` holds instruction emission, `os/` holds operating-system services, and
`os_cpu/` holds code that needs both. [`cmake/jit_platform.cmake`](../cmake/jit_platform.cmake)
selects exactly one `(os, arch)` backend at configure time and rejects unsupported
targets. See the [JIT README](../src/jit/README.md) for the file map.

## Phase 2 — Compiler responsibilities

Keep scope, flow and emission state with explicit owners. Extract one operation
at a time without making private state public just to move code.

- [x] `compiler/sema/SemaBody.k`: expression checking, calls, lambdas and statements. Split into
  `SemaExpr.k`, `SemaStmt.k`, `SemaCalls.k`, `SemaMemberCalls.k`, `SemaLambda.k` and others, all
  under the `BodyChecker` owner.
- [x] `compiler/lowering/Lower.k`: expressions, closures, builtins and control flow. `FnLowerer`
  delegates to `LowerExpr.k`, `LowerClosure.k`, `LowerBuiltins.k`, `LowerControlFlow.k` and the
  other `Lower*.k` helpers, which emit through `FnEmitter.k`.
- [x] `compiler/sema/Sema.k`: declarations, inheritance and generic instantiation. Split into
  `SemaDecls.k`, `SemaInheritance.k` and `SemaGenerics.k`.
- [x] `compiler/syntax/Parser.k`: declaration, statement and expression parsing. Split into
  `ParserDecl.k`, `ParserClass.k`, `ParserStmt.k`, `ParserExpr.k` and `ParserType.k`; `Parser.k`
  keeps the entry point (`parse`).

## Phase 3 — Native IR and runtime

- [x] Review `src/ir/ir.h` for coupling between IR representation and linking. Linking moved
  to [`src/ir/link.{h,cpp}`](../src/ir/link.h) (`link_module`), so `ir.h` holds only the
  representation and its lookups.
- [x] Move verification into Kit, split by category ([compiler/verify](../compiler/verify)).
- [x] Separate image reading and writing (`src/image/` is reader-only; writing lives in `compiler/image/`).
- [x] Clarify ownership between the VM and runtime. GC roots are described by
  [`src/runtime/roots.h`](../src/runtime/roots.h) (`RootRegistry`, and the move-only RAII
  `RootRegistration` that unregisters on destruction). The VM registers its tasks and globals
  through it; `src/runtime/` has no includes from `src/vm/`.

## Phase 4 — Navigation

- [x] Add short READMEs in [compiler](../compiler/README.md), [IR](../src/ir/README.md),
  [JIT](../src/jit/README.md), [runtime](../src/runtime/README.md) and [tests](../tests/README.md).
  Cover entry points, ownership, invariants and focused checks; link to existing specs.
- [ ] Document critical invariants beside the code that enforces them.
- [ ] Extend [change recipes](changes.md) with cross-subsystem examples as they arise.

## Phase 5 — Prevent regression

- [x] Automate local documentation link checks and compiler manifest completeness checks
  ([tools/check_docs.py](../tools/check_docs.py), CTest `docs_and_manifest`, the docs-only tier of
  `tools/check.sh`, and the tracked git pre-commit hook in [`.githooks/`](../.githooks/pre-commit);
  enable hooks once per clone with `make hooks` / `tools/install-git-hooks.sh`).
- [ ] Check dependency boundaries once they are documented.
- [ ] Warn about unusually large files without imposing a hard size limit.
- [ ] Record naming, placement and file-extension conventions in the repository guidance.

## Finishing each step

Keep structural changes separate from behavior changes. Update affected paths,
recipes and this checklist. Run focused tests and `tools/check.sh` before committing;
confirm `self_host_bootstrap` passes for compiler changes. Follow the
[bootstrap rules](../AGENTS.md) before adopting new language features.
