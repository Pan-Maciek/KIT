# kit — notes for Claude

Toy language: Kotlin-like syntax, C#-like runtime, register-based non-SSA IR (`.kir`), source files `.k`.
See `README.md` (goals, roadmap) and `docs/ir.md` (IR spec).

## Rules

- **Commit every turn.** At the end of every turn that changed files in this repo, commit all changes
  to the current branch (no new branches, no pushing) with a short message describing what changed and why.
  Do not commit build outputs (`build*/` is ignored). Skip the commit only if nothing changed.
- Keep both builds green before committing: run `tools/check.sh` (builds and tests `build` and the
  sanitizer tree `build-asan`, printing only failures and totals). Add `--bootstrap` to also run
  `kitc-next` and `kitc-promote`; `--fast` and `-R REGEX` are for iterating.
- **Self-hosted `.k` compiler (`compiler/*.k`).** `kitc` is the sole `.k` front end: it is
  built from `compiler/*.k` using `bootstrap/kitc.kir` (via `kit_boot`), embedded into `kit`
  (`src/compile.cpp`), and cross-checked with `self_host_bootstrap` (fixed-point `.kir`/`.kimg`
  check). There is no interpreter: all code runs compiled, and the VM tests compare behaviour
  with the records in `tests/expected/vm` (`KIT_UPDATE_OUTCOMES=1 build/kit_tests` rewrites them;
  review the diff).
  kitc also contains `driver/src/*.k` (kit.toml projects, `.klib` bundles; tests in `driver/test`).
  When adding a language feature used by `compiler/*.k` or `driver/src/*.k`, promote a new bootstrap
  seed first (`make kitc-next && make kitc-promote`) before using the new syntax there.
