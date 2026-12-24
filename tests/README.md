# Tests

Tests are grouped by the subsystem that owns the behavior. Start with the
[change recipes](../docs/changes.md) for the feature you are changing.

## Layout

| Path | Contents |
|---|---|
| `compiler/` | `.kit` syntax, semantics, diagnostics and end-to-end source cases |
| `ir/` | Native IR types, constants and UTF-8 validation |
| `tooling/` | Kit tests compiled with the compiler for source text, diagnostics, formatting, docs, queries, refactoring and LSP |
| `project/` | Project-loader tests compiled with `compiler/tooling/project/` (manifests, dependencies and bundles) |
| `diagnostics/` | Compile-error cases written in Kit: `assertRejects(src, message)` / `compileErr(src)` from `DiagHarness.kit` compile a snippet against std and check the diagnostics |
| `verify/` | IR verifier cases, written in Kit |
| `effects/` | Effect inference cases, written in Kit (use the `verify/` harness) |
| `language/` | `@Test` cases for language semantics and std behaviour |
| `runtime/` | Layout, objects, allocation and GC |
| `vm/` | Calls, values and execution behavior |
| `jit/` | Code generation, tiering, SSA, inlining and deoptimization |
| `image/` | Binary image and executable packaging |
| `integration/` | Cross-subsystem generics, linking, closures and structs |
| `data/` | Source, project, bundle and tooling fixtures; preserve referenced paths |
| `expected/` | Golden example output and VM outcome records |

`language/*.kit` files are compiled together in one `kit test` invocation; each
`@Test` starts with fresh globals and `object` state. Consecutive tests share a VM and its
compiled code until one fails, which gives the next a new VM. Use `captureOutput { ... }` from
`kit.test` to assert printed output instead of creating a separate program.

`diagnostics/*.kit` run as the CTest test `diagnostics` (compiler sources + `StdPaths.kit`, from the
repo root), once per `kit test` like `tooling`. Port a C++ `compile_err` / `rejects` case there
instead of adding it to `compiler/*.cpp`.

`test.h` provides `TEST`, `CHECK`, `CHECK_EQ` and `REQUIRE`; `test_main.cpp`
discovers registered C++ cases. Put a regression beside related cases and use a
subsystem-prefixed name such as `front_...` or `jit_...`.
New `compiler/*.cpp` and `jit/*.cpp` files are picked up by CMake's glob;
other new C++ test files must be added to `kit_tests` in `../CMakeLists.txt`.

## Focused runs

```sh
tools/build.sh debug --target kit_tests
build/kit_tests NAME_FRAGMENT       # substring match on C++ test names
build/kit_tests front_smart_casts
ctest --test-dir build -R '^tooling$' --output-on-failure
build/kit_tests jit_tier_up
ctest --test-dir build -R 'project|bundle' --output-on-failure
```

`kit_tests` selects individual C++ cases; CTest filters select whole shards or
integration tests. The CTest shards run both normally and with `KIT_GC_STRESS=1`.
For repeated source/test runs, `tools/iterate.py kit run|test|check ...` caches compiled
artifacts and records timing history (`tools/iterate.py report`).
Use environment switches such as `KIT_SSA=0`, `KIT_INLINE=0` or `KIT_GC_VERIFY=1`
to compare behavior around a specific mechanism.

Outcome-based tests compare results, output, errors and exit codes with
`expected/vm/<test>.txt`. To update a deliberately changed record, run only the
relevant case and review the diff:

```sh
KIT_UPDATE_OUTCOMES=1 build/kit_tests NAME_FRAGMENT
git diff -- tests/expected/vm
```

## Verifier tests

`verify/*.kit` builds invalid IR with the compiler's own `IrModule` classes and runs
the Kit verifier over the encoded image. The CTest test `verifier` compares the
output, every case with its full error list, with `expected/verify.out`. Each
`rejects` case also names a fragment its errors must contain.

To add a case, write a function in the matching `verify/*.kit` file and call it from
that file's `run...` function (`Harness.kit` has the helpers). To record a deliberate
change in output, run from the repository root and review the diff:

```sh
SRC=$(find compiler -name '*.kit' ! -path 'compiler/entry/*' ! -path 'compiler/cli/*' | LC_ALL=C sort)
build/kit run $SRC tests/verify/*.kit > tests/expected/verify.out
git diff -- tests/expected/verify.out
```

`effects/*.kit` runs the same way as the CTest test `effects` (compiler sources, `verify/Harness.kit`
and `effects/*.kit`) against `expected/effects.out`.

Before committing, `../tools/check.sh` builds and tests both the Debug and
sanitizer trees. Add `--bootstrap` only when intentionally regenerating and
promoting the compiler seed.
