# kit — repository guide

Toy language: Kotlin-like syntax, C#-like runtime, register-based non-SSA IR (`.kir`), source files `.k`.
See `README.md` (goals, roadmap) and `docs/internals/ir.md` (IR spec).

Start with the [language quick reference](docs/language/reference.md) for `.k` syntax and
semantics, [change recipes](docs/changes.md) for a specific feature, or the
[architecture](docs/architecture.md) for the pipeline. Update the relevant recipe
when moving responsibility. Keep the rules here; CLAUDE.md imports this file.

## Working in this tree

- Source syntax lives in `compiler/syntax/`; `kit` compiles `.k` files and inspects `.kimg` images (`tools/kitc-gen.sh` and `bootstrap/kit.kimg` manage the binary bootstrap seed).
- The compiler is a project: `compiler/kit.toml` compiles every `.k` file under `compiler/` and
  depends on `driver/`, so new files need no registration. Never hand-edit `bootstrap/kit.kimg`.
- Put regressions beside related cases in `tests/<subsystem>/`. Build `kit_tests` and
  run `build/kit_tests NAME_FRAGMENT` for a focused check. CTest filters select
  whole shards or integration tests, not individual C++ cases.

## Rules

- **Commit every turn.** At the end of every turn that changed files in this repo, commit all changes
  to the current branch (no new branches, no pushing) with a short message describing what changed and why.
  Do not commit build outputs (`build*/` is ignored). Skip the commit only if nothing changed.
- Keep both builds green before committing: run `tools/check.sh`. It auto-selects a tier from
  changed files (docs-only skips builds/tests; `.k`-only runs full Debug + fast ASan smoke;
  C++ test-only runs Debug + ASan unit shards; `src/`/`CMakeLists.txt` runs full Debug + full ASan)
  and caches passing test results by content hash. Use `--full` (force full Debug + ASan),
  `--no-cache` (ignore cached results), `--bootstrap` (also run `kitc-next` and `kitc-promote`),
  and `--fast` / `-R REGEX` for mid-turn iteration.
- **Self-hosted `.k` compiler and unified `kit` (`compiler/kit.toml`).** `kit` is a unified
  self-hosted executable (`kitrt` + precompiled `kit.kimg` with bundled `Resources`): it is built
  from the `compiler/kit.toml` project (with `driver/`) using `bootstrap/kit.kimg` (via
  `kitrt --image bootstrap/kit.kimg`), and cross-checked with `self_host_bootstrap` (fixed-point
  `.kimg` check). There is no interpreter: all code runs compiled, and the VM tests compare
  behaviour with the records in `tests/expected/vm` (`KIT_UPDATE_OUTCOMES=1 build/kit_tests`
  rewrites them; review the diff).
  `compiler/` also contains `driver/src/*.k` (kit.toml projects, `.klib` bundles; tests in `driver/test`).
  When adding a language feature used by `compiler/` or `driver/src/*.k`, promote a new bootstrap
  seed first (`make kitc-next && make kitc-promote`) before using the new syntax there.
