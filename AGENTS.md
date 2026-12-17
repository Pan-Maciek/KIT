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

## Tooling

`./build/kit --help` lists the CLI. `kit query`, `kit doc`, `kit refactor`, `kit fmt`, and `kit lsp` are built for
agents and editors; query/refactor commands accept `--path P` (project, `.k` file, or directory; default `.`) and
`--json` (use `--json` for structured output).

- **Navigation:** `kit query symbols [FILTER]` (or `--path FILE.k` for an outline), `def`, `refs`, `callers`,
  `impls`, `type`, with a `FILE:LINE:COL` or symbol name target. Prefer these to grep for definitions, references,
  and types.
- **Diagnostics:** `kit query diagnostics [--path P] [--json]` prints errors and analysis warnings with codes
  (`redundant-not-null`, `redundant-cast`, `redundant-safe-call`, `unused-import`, `unused-variable`) without
  editing; it exits 1 only for errors. `kit check` does not run analysis, so it reports no warnings.
- **Docs:** `kit doc [--all] [--json] [--path P] QUERY` shows signatures and doc comments for std and project
  symbols.
- **Edits:** `kit refactor rename|organize-imports|stub-trait ... [--check] [--diff] [--json]` validates edits
  with the parser and checker before writing; `--check`/`--diff` only preview. `kit fmt [--check|--diff|--fix]`
  formats; `--fix` (also `--fix --diff` to preview) applies the same safe semantic fixes as the diagnostics.
- **Tests/editors:** `kit test --list --json` and `kit test --json` are machine-readable; `kit lsp --stdio`
  publishes the same diagnostics and powers the editor extensions.
- **Iteration speed:** `tools/iterate.py` is both a CLI and an importable Python module
  (`import iterate`). It records every timed step in a local SQLite DB (`report`, `expected`,
  `expected-map`) and caches compiled images/executables/results by SHA-256 (`kit_command`,
  `kit run|build|check|test`, or `tools/iterate.py kit ...`), keyed by the exact input bytes,
  compiler binary, flags and environment. It also archives verified compiler binaries with a
  per-commit receipt (`archive-compiler`, `verified`, `restore-compiler`); `check.sh` and
  `kitc-gen.sh next` write those receipts and restore a matching verified compiler instead of
  rebuilding. State is local only, under `$(git rev-parse --git-common-dir)/kit-iterate`
  (override `KIT_ITERATE_DIR`). Use `tools/iterate.py report` to spot slowdowns and
  `tools/iterate.py kit ...` for cached runs; `KIT_ITERATE_NO_CACHE=1` or `--no-cache` bypasses
  cache reads. Agents should import helpers from `tools/iterate.py` rather than shelling out
  when they need timings or cache paths.

## Rules

- **Commit every turn.** At the end of every turn that changed files in this repo, commit all changes
  to the current branch (no new branches, no pushing) with a short message describing what changed and why.
  Do not commit build outputs (`build*/` is ignored). Skip the commit only if nothing changed.
- **Use focused Debug tests per iteration.** Rebuild the relevant target and run
  `build/kit_tests NAME_FRAGMENT` or a targeted Debug integration test. Skip ASan during iteration.
  Run `tools/check.sh` **once per batch of changes**, at the end before committing. Group related
  changes into one batch. **Skip dedicated GC-stress runs by default.** Use `--full` for changes
  to the collector, GC roots or barriers, or when the user requests stress coverage. To run
  a single stress case, use `--fast -R 'NAME'` with its exact CTest name.
  Wait for long checks to finish without repeatedly polling their logs.
  The script auto-selects a tier from
  changed files (docs-only skips builds/tests; `.k`-only runs Debug + fast ASan smoke;
  C++ test-only runs Debug + ASan unit shards; `src/`/`CMakeLists.txt` runs Debug + ASan)
  and caches passing test results by content hash. Use `--full` (force full Debug + ASan including GC stress),
  `--no-cache` (ignore cached results), `--bootstrap` (also run `kitc-next` and `kitc-promote`),
  and `--fast -R REGEX` for a focused Debug CTest run.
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
