# kit — notes for Claude

Toy language: Kotlin-like syntax, C#-like runtime, register-based non-SSA IR (`.kir`), source files `.k`.
See `README.md` (goals, roadmap) and `docs/ir.md` (IR spec).

## Rules

- **Commit every turn.** At the end of every turn that changed files in this repo, commit all changes
  to the current branch (no new branches, no pushing) with a short message describing what changed and why.
  Do not commit build outputs (`build*/` is ignored). Skip the commit only if nothing changed.
- Keep both builds green before committing:
  `cmake --build build -j && ctest --test-dir build` and the sanitizer build in `build-asan`.
- **The C++ front end (`src/front/`) is frozen.** New language features go into the self-hosted
  compiler (`compiler/*.k`) only; change `src/front/` only to fix bugs that block building kitc.
  `src/front/` will be deleted once kitc is fast enough (after the baseline JIT) and at parity.
  Parity is tested by the `*_kitc` ctest twins and `kit_tests_kitc` (not in `build-asan`; `KIT_KITC=build/kitc.kimg`
  makes `kit`/`kit_tests` compile `.k` with kitc; see `src/front/kitc.cpp`). Known gaps are in
  `tests/kitc_xfail.txt`: when fixing one in kitc, delete its line (an unexpected pass fails the run).
