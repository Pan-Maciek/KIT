# kit — notes for Claude

Toy language: Kotlin-like syntax, C#-like runtime, register-based non-SSA IR (`.kir`), source files `.k`.
See `README.md` (goals, roadmap) and `docs/ir.md` (IR spec).

## Rules

- **Commit every turn.** At the end of every turn that changed files in this repo, commit all changes
  to the current branch (no new branches, no pushing) with a short message describing what changed and why.
  Do not commit build outputs (`build*/` is ignored). Skip the commit only if nothing changed.
- Keep both builds green before committing:
  `cmake --build build -j && ctest --test-dir build` and the sanitizer build in `build-asan`.
