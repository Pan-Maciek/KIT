# Repository restructuring plan

Goal: a contributor or agent can find the owner of a behavior, its contract and
a focused test without reading an entire subsystem. Split by responsibility,
not to hit a line count.

**Next: Phase 2 — compiler responsibilities, alongside the remaining Phase 4
invariants.** Phase 1 is complete. Recommended order: 1 → 4 → 2 → 3 → 5. Write the
navigation guides before the deeper compiler work, then keep them current as
ownership moves.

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

- [ ] `compiler/sema/SemaBody.k`: expression checking, calls, lambdas and statements.
- [ ] `compiler/lowering/Lower.k`: expressions, closures, builtins and control flow.
- [ ] `compiler/sema/Sema.k`: declarations, inheritance and generic instantiation.
- [ ] `compiler/syntax/Parser.k`: declaration, statement and expression parsing.

## Phase 3 — Native IR and runtime

- [ ] Review `src/ir/ir.h` for coupling between IR representation and `Module::link`.
- [x] Move verification into Kit, split by category ([compiler/verify](../compiler/verify)).
- [x] Separate image reading and writing (`src/image/` is reader-only; writing lives in `compiler/image/`).
- [ ] Clarify ownership between the VM and runtime, especially around allocation and GC roots.

## Phase 4 — Navigation

- [x] Add short READMEs in [compiler](../compiler/README.md), [IR](../src/ir/README.md),
  [JIT](../src/jit/README.md), [runtime](../src/runtime/README.md) and [tests](../tests/README.md).
  Cover entry points, ownership, invariants and focused checks; link to existing specs.
- [ ] Document critical invariants beside the code that enforces them.
- [ ] Extend [change recipes](changes.md) with cross-subsystem examples as they arise.

## Phase 5 — Prevent regression

- [ ] Automate local documentation link checks and compiler manifest completeness checks.
- [ ] Check dependency boundaries once they are documented.
- [ ] Warn about unusually large files without imposing a hard size limit.
- [ ] Record naming, placement and file-extension conventions in the repository guidance.

## Finishing each step

Keep structural changes separate from behavior changes. Update affected paths,
recipes and this checklist. Run focused tests and `tools/check.sh` before committing;
confirm `self_host_bootstrap` passes for compiler changes. Follow the
[bootstrap rules](../AGENTS.md) before adopting new language features.
