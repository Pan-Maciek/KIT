# kit — repository guide

Toy language: Kotlin-like syntax, C#-like runtime, register-based non-SSA IR (`.kir`), source files `.kit`.
See `README.md` (goals, roadmap) and `docs/internals/ir.md` (IR spec).

Start with the [language quick reference](docs/language/reference.md) for `.kit` syntax and
semantics, [change recipes](docs/changes.md) for a specific feature, or the
[architecture](docs/architecture.md) for the pipeline. Update the relevant recipe
when moving responsibility. Keep the rules here; CLAUDE.md imports this file.

## Working in this tree

- Source syntax lives in `compiler/frontend/syntax/`; `kit` compiles `.kit` files and inspects `.kimg` images (`tools/kitc-gen.sh` and `bootstrap/kit.kimg` manage the binary bootstrap seed).
- The compiler is several projects ([compiler/README.md](compiler/README.md)): `compiler/kit.toml` is the CLI
  and depends on the others. New files need no registration; a declaration used from another project cannot be
  `internal`. Never hand-edit `bootstrap/kit.kimg`.
- Enable the tracked docs/manifest pre-commit hook once per clone with `make hooks`
  (`git config core.hooksPath .githooks`). It runs [tools/check_docs.py](tools/check_docs.py) in
  ~0.15 s on every git commit, regardless of which harness makes the commit.
- Put regressions beside related cases in `tests/<subsystem>/`. Build `kit_tests` and
  run `build/kit_tests NAME_FRAGMENT` for a focused check. CTest filters select
  whole shards or integration tests, not individual C++ cases.

## Build layout and output

Everything generated lives under `build/` (git-ignored): the Debug CMake tree is `build/` itself
(`build/kit`, `build/kit_tests`), `build/release` and `build/asan` are the other trees,
`build/stage/` holds the self-hosted compiler generations (`build/stage/current/kit`), and
`build/logs/` has the full log of every build/check step. `make debug|asan|release` (or
`tools/build.sh TREE`) configures once and builds incrementally.
The build also compiles the Kit JIT (`jit/host`) into `build/kitrt-jit`, the runtime that `kit` and every built
executable carry; `KIT_JIT_KIT=0` uses the C++ tier 0 instead ([jit.md](docs/internals/jit.md#who-makes-tier-0-code)).
The CMake target for the compiler is `kit_exe`; `kit_tests` depends on it, and `build/kit` is its
output, not a target. Use `make debug` or `tools/build.sh debug --target kit_tests`, not
`cmake --build build --target kit`, which can silently do nothing. Check the build's exit status
before running tests: avoid piping build or test commands through `grep`/`head`/`tail` unless
`set -o pipefail` is active, or a failed build can leave you testing a stale binary.

`tools/check.sh`, `tools/kitc-gen.sh` and `tools/build.sh` share `tools/lib/ui.sh`: on a TTY they
show a live spinner with elapsed time; otherwise (agents, CI, pipes) they print one plain line per
step (`ok|FAIL|cached|skip`), a heartbeat every 30 s on long steps, the error excerpt plus log path
on failure, and a final `result: ok|FAILED` line. `KIT_UI=plain|tty` forces a mode. Caches:
`check.sh` skips tests already passed for identical sources, `kitc-gen.sh next` is a no-op while the
current generation matches the sources (`make kitc-next FORCE=1` to rebuild).

## Bootstrap recovery

Ordinary builds (`make debug`, `make release`, `tools/build.sh TREE`) use the checked-in
`bootstrap/kit.kimg` to build the compiler and tests; they do not advance the bootstrap seed.
The self-hosted seed generations live under `build/stage/`:

- `make kitc-next` (`tools/kitc-gen.sh next`) compiles `compiler/` with `build/stage/current` and
  verifies the fixed point, examples and unit suite before making `gen-N` current. It is a no-op
  while the current generation matches the sources (`FORCE=1` or `--force` rebuilds).
- `make kitc-promote` copies the current generation's `kit.kimg` to `bootstrap/kit.kimg`; run it
  only when intentionally advancing the checked-in seed (for example, before using new syntax in
  `compiler/`).
- `make kitc-next` recreates `build/stage/current` from `bootstrap/kit.kimg` automatically when
  it is missing or its image format version differs from the checked-in seed (for example after
  a format bump). `make kitc-seed` forces that reseed from the seed at any other time (for
  example when the seed advanced with syntax the staged compiler cannot parse).
  `make kitc-rollback` switches back to the previous verified generation, and `make kitc-list`
  lists generations and failed candidates.

If `make kitc-next` fails verification, the previous generation stays current and the candidate
plus per-step logs are kept in `build/stage/failed-N/logs/`; inspect the failed step there, fix the
source, and rerun `make kitc-next`. `tools/check.sh --bootstrap` also runs `kitc-next` then
`kitc-promote`, and `--bootstrap` implies `--full --no-cache`, so it is much slower than a normal
`tools/check.sh`; use it only when intentionally advancing and promoting the seed.

## Tooling

`./build/kit --help` lists the CLI. `kit query`, `kit doc`, `kit refactor`, `kit fmt`, and `kit lsp` are built for
agents and editors; query/refactor commands accept `--path P` (project, `.kit` file, or directory; default `.`) and
`--json` (use `--json` for structured output).

- **Daemon (opt-in):** with `KIT_DAEMON=1`, `check`, `query`, `refactor` and `todos` of a project are answered by
  a background process that keeps the checked program in memory, with the same output; `kit daemon status|stop`
  manages it. Do not set it when testing changes to the compiler itself with the `build/kit` you are replacing.
- **Navigation:** `kit query symbols [FILTER]` (or `--path FILE.kit` for an outline), `def`, `refs`, `callers`,
  `impls`, `type`, with a `FILE:LINE:COL` or symbol name target. Prefer these to grep for definitions, references,
  and types.
- **Diagnostics:** `kit query diagnostics [--path P] [--json]` prints errors and analysis warnings with codes
  (`redundant-not-null`, `redundant-cast`, `redundant-safe-call`, `unused-import`, `unused-variable`) without
  editing; it exits 1 only for errors. `kit check` does not run analysis, so it reports no warnings.
- **TODOs:** `kit todos [--path P] [--json]` lists every call of std's `TODO(...)` (`kit.core`, panics with
  "not implemented") and every `TODO: text` entry at the start of a comment line (same as `TODO("text")`) in
  the project's own sources, with its enclosing function.
- **Docs:** `kit doc [--all] [--json] [--path P] QUERY` shows signatures and doc comments for std and project
  symbols.
- **Edits:** `kit refactor rename|organize-imports|stub-trait ... [--check] [--diff] [--json]` validates edits
  with the parser and checker before writing; `--check`/`--diff` only preview. `kit fmt [--check|--diff|--fix]`
  formats; `--fix` (also `--fix --diff` to preview) applies the same safe semantic fixes as the diagnostics.
- **Tests/editors:** `kit test --list --json` and `kit test --json` are machine-readable; `kit lsp --stdio`
  publishes the same diagnostics and powers the editor extensions.
- **Iteration speed:** `tools/iterate.py` is the CLI to the small `tools/iterate/` package.
  Its public API is listed in `tools/iterate/__init__.py` (`import iterate`; use `dir(iterate)`
  or `__all__` rather than reading every module): timing history (`record_run`, `expected_ms`,
  `expected_map`, `report`), SHA-keyed caching (`kit_command`, `run_timed`, `store_blob`,
  `blob_path`, `cache_entry`, `image_path_for`), verified compiler receipts (`archive_compiler`,
  `verified_receipt`, `restore_compiler`, `list_receipts`), hashing (`file_sha`,
  `repo_snapshot_hash`, `compiler_sources_hash`, `build_config_hash`, `compiler_build_key`) and
  maintenance (`cache_stats`, `prune_blobs`). The CLI exposes the same operations plus
  `kit run|build|check|test` with SHA-keyed compiled artifacts and `report`/`expected`/`verified`.
  `check.sh` and `kitc-gen.sh next` record timings, restore a matching verified compiler instead
  of rebuilding, and archive verified compiler binaries per commit. State is local only, under
  `$(git rev-parse --git-common-dir)/kit-iterate` (override `KIT_ITERATE_DIR`);
  `KIT_ITERATE_NO_CACHE=1` or `--no-cache` bypasses cache reads. Prefer importing the public API
  over shelling out when you need timings or cache paths, and avoid reading internal modules
  (`common`, `hashing`, `history`, `store`, `kit`, `compiler`, `cli`) unless changing them.

## Engineering principles

- **Search first.** Check the standard library and relevant project code for an existing
  implementation. Reuse or extend it where practical.
- **Grow the standard library.** When writing new Kit code, ask where else it would be useful.
  If it solves a general problem and fits `std`, add it there with tests and documentation.
- **Turn repeated work into tools.** If you keep making the same mechanical edit or search, check
  `kit query` and `kit refactor` first. If nothing fits, consider adding a command there that does it, with
  tests. Keep it in a separate commit, and mention the idea in your final response if it is too big for the task.
- **Fix tools that get in your way.** If a `kit` command or a script in `tools/` gives a wrong answer, an unclear
  error or unhelpful output, fix it when the cause is clear and the change is small, in a separate commit and with
  a regression test for a bug. Otherwise work around it and report the exact command, its output and what you
  expected.
- **Ask about missing language features.** Explain what's missing and how it affects the task.
  Ask the user for input before adding the feature or committing to a workaround.
- **Keep cleanup local.** Leave code better than you found it by removing duplication and making
  small improvements in code you're already changing. Stop when cleanup starts expanding the task.
- **Fix small incidental bugs** when you understand the cause and can test the fix independently.
  Include a regression test and keep unrelated fixes in separate commits.
- **Report what you find.** Mention incidental fixes, outstanding bugs, remaining duplication,
  and unresolved issues in the final response. Give enough context to find each issue again.
- **Mark temporary code** with a nearby `// TODO:` explaining why it's temporary and what
  should replace it or allow its removal.
- **Keep migrations manageable.** You may remove old APIs of little remaining use when migration
  is straightforward. Update callers in the same change. Discuss breaking changes that require
  widespread edits with the user before starting.

## Rules

- **Commit every turn.** At the end of every turn that changed files in this repo, commit all changes
  to the current branch (no pushing) with a short message describing what changed and why.
  Do not commit build outputs (`build*/` is ignored). Skip the commit only if nothing changed.
- **Land with one command.** Several agents work here at once, so work on your own branch in your own worktree
  (`git worktree add -b NAME PATH main`) and land small, finished commits with [tools/land.py](tools/land.py). It rebases onto
  `main`, runs the suites that [tools/land_suites.toml](tools/land_suites.toml) lists for the changed paths and
  fast-forwards `main`; `--dry-run` shows the suites. You may land once those tests pass. Ask the user first about
  language changes, a new bootstrap seed (`--approved WHY`) and breaking APIs. When you add a folder or a test
  suite, update the table. If a related test was already broken on `main`, fix it or report it.
  See [the workflow](docs/design/agent-workflow.md).
- **Use focused Debug tests per iteration.** Rebuild the relevant target and run
  `build/kit_tests NAME_FRAGMENT` or a targeted Debug integration test. Skip ASan during iteration.
  `tools/land.py` runs the related suites when you land, so the full `tools/check.sh` is only for changes that
  reach everywhere or when the user asks. **Skip dedicated GC-stress runs by default.** Use `--full` for changes
  to the collector, GC roots or barriers, or when the user requests stress coverage. To run
  a single stress case, use `--fast -R 'NAME'` with its exact CTest name.
  Wait for long checks to finish without repeatedly polling their logs.
  The script auto-selects a tier from
  changed files (docs-only skips builds/tests; `.kit`-only runs Debug + fast ASan smoke;
  C++ test-only runs Debug + ASan unit shards; `src/`/`CMakeLists.txt` runs Debug + ASan)
  and caches passing test results by content hash. Use `--full` (force full Debug + ASan including GC stress),
  `--no-cache` (ignore cached results), `--bootstrap` (also run `kitc-next` and `kitc-promote`;
  implies `--full --no-cache` and is much slower), and `--fast -R REGEX` for a focused Debug CTest
  run.
- **Self-hosted `.kit` compiler and unified `kit` (`compiler/kit.toml`).** `kit` is a unified
  self-hosted executable (`kitrt-jit` + precompiled `kit.kimg` with bundled `Resources`): it is built
  from the `compiler/kit.toml` project using `bootstrap/kit.kimg` (via
  `kitrt --image bootstrap/kit.kimg`), and cross-checked with `self_host_bootstrap` (fixed-point
  `.kimg` check). There is no interpreter: all code runs compiled, and the VM tests compare
  behaviour with the records in `tests/expected/vm` (`KIT_UPDATE_OUTCOMES=1 build/kit_tests`
  rewrites them; review the diff).
  `compiler/tooling/project/` holds the project loader: `kit.toml` manifests, dependency resolution, source
  discovery and `.klib` bundles (tests in `tests/project/`). When adding a language feature used by
  `compiler/`, promote a new bootstrap seed first (`make kitc-next && make kitc-promote`) before
  using the new syntax there.
