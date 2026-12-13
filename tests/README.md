# Tests

Tests are grouped by the subsystem that owns the behavior. Start with the
[change recipes](../docs/changes.md) for the feature you are changing.

## Layout

| Path | Contents |
|---|---|
| `compiler/` | `.k` syntax, semantics, diagnostics and end-to-end source cases |
| `ir/` | KIR parsing, printing, building and verification |
| `runtime/` | Layout, objects, allocation and GC |
| `vm/` | Calls, values and execution behavior |
| `jit/` | Code generation, tiering, SSA, inlining and deoptimization |
| `image/` | Binary image and executable packaging |
| `integration/` | Cross-subsystem generics, linking, closures and structs |
| `data/` | Source, project, bundle and driver fixtures; preserve referenced paths |
| `expected/` | Golden example output and VM outcome records |

`test.h` provides `TEST`, `CHECK`, `CHECK_EQ` and `REQUIRE`; `test_main.cpp`
discovers registered C++ cases. Put a regression beside related cases and use a
subsystem-prefixed name such as `front_...`, `verify_...` or `jit_...`.
New `compiler/*.cpp` and `jit/*.cpp` files are picked up by CMake's glob;
other new C++ test files must be added to `kit_tests` in `../CMakeLists.txt`.

## Focused runs

```sh
cmake --build build --target kit kit_tests -j
build/kit_tests NAME_FRAGMENT       # substring match on C++ test names
build/kit_tests front_smart_casts
build/kit_tests jit_tier_up
ctest --test-dir build -R 'project|bundle' --output-on-failure
```

`kit_tests` selects individual C++ cases; CTest filters select whole shards or
integration tests. The CTest shards run both normally and with `KIT_GC_STRESS=1`.
Use environment switches such as `KIT_SSA=0`, `KIT_INLINE=0` or `KIT_GC_VERIFY=1`
to compare behavior around a specific mechanism.

Outcome-based tests compare results, output, errors and exit codes with
`expected/vm/<test>.txt`. To update a deliberately changed record, run only the
relevant case and review the diff:

```sh
KIT_UPDATE_OUTCOMES=1 build/kit_tests NAME_FRAGMENT
git diff -- tests/expected/vm
```

Before committing, `../tools/check.sh` builds and tests both the Debug and
sanitizer trees. Add `--bootstrap` only when intentionally regenerating and
promoting the compiler seed.
