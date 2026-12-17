# kit

**kit** (Kotlin + JIT) is a toy programming language for tinkering. Its syntax is mostly Kotlin-like
and its runtime model is CLR-like. The plan is tiered execution: a baseline JIT, then an
optimizing JIT with PGO, plus a precise, moving, generational GC. Source files will use
the `.k` extension.

Right now kit has the **IR** (a typed, register-based, non-SSA generic IR with a text form,
`.kir`), a verifier, a baseline JIT (`x86-64`) that runs all code, and a first runtime
heap: classes, arrays and strings with a precise, moving, generational parallel GC. See
[docs/internals/ir.md](docs/internals/ir.md); the planned object model and GC are in [docs/internals/memory.md](docs/internals/memory.md).
The self-hosted `.k` compiler (`compiler/`, `kitc`) compiles top-level functions, classes
(inheritance, virtual/interface dispatch, generics, properties, `init` blocks), strings, `println`,
primitive and reference arrays, and Kotlin null safety (`T?`, `?.`, `?:`, `!!`, smart casts) to
IR; see [docs/language/language.md](docs/language/language.md). `kit build` turns a program into a **self-contained
executable**: the kit runtime (`kitrt`: no compiler or verifier) with a binary module image appended; see
[docs/internals/image.md](docs/internals/image.md).

```
fun fib(%n: i32): i32
  regs %c: bool, %a: i32, %b: i32, %t: i32
entry:
  %c = lt.i32 %n, 2
  br %c, base, rec
base:
  ret %n
rec:
  %t = sub.i32 %n, 1
  %a = call fib(%t)
  %t = sub.i32 %n, 2
  %b = call fib(%t)
  %a = add.i32 %a, %b
  ret %a
end
```

## Build

Requirements: C++23 compiler (tested with g++ 15.2), CMake 3.28 or newer, and Linux x86-64.
On Apple silicon the JIT (x86-64 only) runs under Rosetta 2: CMake defaults to an x86_64 build there
(`CMAKE_OSX_ARCHITECTURES=arm64` builds a native tree that compiles but cannot run programs), and `kitrt` is
ad-hoc signed so the executables `kit build` produces are not killed by macOS.
The first configure downloads [asmjit](https://github.com/asmjit/asmjit) at a pinned commit
(`KIT_ASMJIT_COMMIT` in `CMakeLists.txt`) and links it statically.

For projects with [static C archives](docs/design/c-interop.md#native-toolchain-distribution),
the default Linux x86-64 glibc build bundles Clang and LLD when both are available.
Use `-DKIT_BUNDLE_LLVM=ON` to require them, optionally setting `KIT_CLANG` and `KIT_LLD`
to absolute executable paths. Use `OFF` for host tools. Keep `build/kit-native/` beside
`build/kit` when moving the compiler for native projects. On Ubuntu 26.04 amd64,
[fetch pinned LLVM inputs](docs/design/c-interop.md#pinned-ubuntu-build-inputs)
without installing Clang or LLD system-wide.

```sh
cmake -S . -B build                    # Debug by default
cmake --build build -j
ctest --test-dir build                 # or: ./build/kit_tests [name-filter]

# ASan + UBSan
cmake -S . -B build-asan -DKIT_SANITIZE=ON
cmake --build build-asan -j && ctest --test-dir build-asan
```

Options: `KIT_SANITIZE` (ASan+UBSan), `KIT_WERROR` (treat warnings as errors) and
`KIT_STATIC_RUNTIME` (default ON: link libstdc++/libgcc statically into `kit` and `kitrt`, so `kit` and every
executable it builds depend only on glibc; not applied with `KIT_SANITIZE`).

The self-hosted `.k` compiler, linker, verifier, and CLI (`compiler/`) are bootstrapped from
`bootstrap/kit.kimg` during the CMake build via `kitrt --image` into the unified self-hosted
`build/kit` executable (`kitrt` + precompiled `kit.kimg` with bundled `std/**/*.k`, `std-test/*.k`,
and `std.kimg` in its `Resources` section). You can override which `.kimg` `kit` or `kitrt` runs
via `KIT_IMAGE`:

```sh
KIT_IMAGE=$PWD/build/kit.kimg ./build/kitrt run examples/fib.k 20
```

## Iterating

`tools/iterate.py` (backed by the `tools/iterate/` package) tracks local timings and caches
compiled artifacts by SHA-256, and is importable from Python (`import iterate`; see
`tools/iterate/__init__.py` for the public API):

```sh
tools/iterate.py kit run examples/fib.k 20   # first run compiles, repeats reuse the executable
tools/iterate.py kit check compiler          # caches compiler check output
tools/iterate.py kit test tests/language      # caches passing test runs
tools/iterate.py report                      # speeds, medians, expected times, slowdown flags
tools/iterate.py expected --kind kit --name "kit run examples/fib.k"
tools/iterate.py verified                    # locally archived verified compiler receipts
tools/iterate.py restore-compiler            # restore the verified compiler for these sources
```

State is local to this checkout (`git common dir/kit-iterate`, or `KIT_ITERATE_DIR`): the timing
database, content-addressed blobs, cached results, and retained verified compiler binaries
(`kit`, `kit.kimg`, `std.kimg`, `kitrt`). `KIT_ITERATE_NO_CACHE=1` bypasses cache reads.
`tools/check.sh` and `tools/kitc-gen.sh next` record timings and write verified-compiler
receipts; `make iterate-report|verified|stats|prune` wrap the common commands.

## Run

```sh
./build/kit run examples/wc.k -- README.md examples/wc.k  # per-file counts and totals
./build/kit run examples/split_bill.k 1000 Ada Ben Cy    # split 10.00 without losing a cent
./build/kit run examples/fib.k 20                 # calls main(20)   -> 6765
./build/kit run examples/fib.k --entry fibLong 90 # calls fibLong(90) -> 2880067194370816120
./build/kit check examples/*.k                    # compile + verify
./build/kit run examples/primes.k 10000           # .k source is compiled first -> 1229
./build/kit run examples/linked_list.k 100000     # generic fold + null safety + GC
./build/kit run --gc-stress --gc-stats examples/linked_list.k 1000
./build/kit run examples/binary_trees.k 10        # classes + GC benchmark in .k
./build/kit run examples/sort.k 1000              # stateful closure + insertion sort
./build/kit compile --emit-kir examples/split_bill.k     # print the IR lowered from .k source
KIT_JIT_DUMP=fib ./build/kit run examples/fib.k 5   # print compiled code
```

## Projects (kit.toml)

```sh
./build/kit new app hello                           # hello/ with kit.toml, src/ and test/ (or: new lib)
./build/kit run tests/data/projects/app             # a kit.toml project + its path dependencies
(cd tests/data/projects/app && ../../../../build/kit run)  # run, build and check default to "."
./build/kit build tests/data/projects/app           # without -o: ./demo-app, named after the module
./build/kit check compiler                          # the compiler is a project too
./build/kit run --with-tests tests/data/projects/metrics-core --entry metrics.registryTest
./build/kit build tests/data/projects/metrics-core -o metrics-core.klib   # a library bundle (zip)
```

See [docs/design/modules.md](docs/design/modules.md) for modules, packages and the manifest format.

## Tests

```sh
./build/kit test tests/data/projects/metrics-core      # @Test functions of a project (default: .)
./build/kit test tests/data/testrunner/Passing.k       # or of .k files
./build/kit test tests/data/testrunner/Failing.k --filter still
```

```kotlin
@Test
fun adds() {
    assertThat(1 + 1).isEqualTo(2)
}
```

See [docs/language/language.md](docs/language/language.md#tests).

## Build executables

```sh
./build/kit build examples/fib.k -o fib          # fib = kit runtime + module image
./fib 30                                          # runs main(30) -> 832040; needs no other files
KIT_GC_STRESS=1 KIT_GC_STATS=1 ./fib 20           # GC options come from the environment
./build/kit build --image-only examples/fib.k -o fib.kimg   # just the image, for debugging:
./build/kit run fib.kimg 30                       #   run it
./build/kit ir inspect -c fib.kimg                #   or print what is inside
```

A built executable passes its arguments to `main` (converted like `kit run` does), prints a
non-void result, and exits with 0, or 1 and a message on stderr. GC settings come from the
environment variables `KIT_GC_STRESS=1`, `KIT_GC_STATS=1`, `KIT_HEAP_SIZE` and `KIT_MAX_HEAP`.

GC options for `kit run`: `--gc-stress` (collect at every allocation; the environment variable
`KIT_GC_STRESS=1` does the same for every heap, including the unit tests), `--gc-stats`, `--log gc,jit` (or `KIT_LOG`: a line per collection and compilation on stderr),
`--heap-size BYTES` (initial young generation) and `--max-heap BYTES` (the whole heap).
`KIT_GC_THREADS=N` sets the number of GC threads and `KIT_GC_VERIFY=1` checks the heap before
each collection.

## Layout

Start with the [architecture](docs/architecture.md) for the compilation and
execution pipeline, or [change recipes](docs/changes.md) to find the implementation,
contract and focused tests for a feature. [AGENTS.md](AGENTS.md) covers repository
rules and bootstrap constraints. The [restructuring plan](docs/restructuring.md)
tracks the remaining work on code organization and navigation.

- `compiler/` — Kit sources: syntax, semantic analysis, lowering, linking, verification, packaging and CLI entry points.
- `driver/` — projects and bundles, built into `kit`.
- `src/` — native runtime (`kitrt`), read-only image loader, VM, GC and JIT.
- `std/kit/`, `std-test/` — standard library grouped by package (packages `kit.core`, `kit.collection`, `kit.text`, `kit.io`, `kit.json`) and test support (`kit.test`). Import the packages used.
- `tests/`, `examples/` — subsystem suites, fixtures and runnable programs.
- `docs/` — [language](docs/language/language.md), [IR](docs/internals/ir.md)
  and [design notes](docs/design/design.md).

Subsystem guides: [compiler](compiler/README.md), [IR](src/ir/README.md),
[JIT](src/jit/README.md), [runtime](src/runtime/README.md) and [tests](tests/README.md).

## Design goals

The execution model (what the JIT is for, IR v2, reified generics, the ZGC-style GC, and the
two run modes) is in [docs/design/design.md](docs/design/design.md).

- **The JIT only speeds up hot paths.** It is not there for portability. The IR is a high-level
  compiler IR that keeps the user's intent (virtual calls, generics, closures, nullability,
  immutability) so that a profile-guided JIT can optimize it. Everything the build can compute or
  profile ahead of time ships in the image for the JIT.
- **Allocate less, collect concurrently.** C#-style structs, spans and byrefs keep allocations off
  the heap. The GC is heading toward a ZGC-style design: region-based, concurrent, with load barriers.
- **Reified generics.** Preserve exact type identity. Share baseline machine code for compatible
  reference instantiations; specialize only when the profile shows a hot, profitable case.
- **Self-contained executables** (Go-like). `kit build app.k -o app` copies the kit runtime and
  appends the compiled module image, so the output is a single file with the JIT built in. The
  world is closed (no dynamic class loading), which allows class-hierarchy devirtualization
  without deoptimization, dead-code removal at build time, precomputed object layouts, and
  optionally an embedded PGO profile (`--pgo`).
- **Opt-in C interop.** Static C libraries come first, declared in the project manifest and called
  through `extern fun` with `@C("symbol")`; JIT-recognized pseudo functions use
  `@Intrinsic("name")`. Call stubs are generated with asmjit. Dynamic linking/`dlopen` is deferred;
  default builds do not need a dynamic loader. See `docs/design/c-interop.md`.
- **Green threads** (goroutine-style `spawn` + channels, with no `suspend` function coloring).
  They start N:1 on a single OS thread. Execution state already lives in `Task`s
  (`src/vm/task.h`), and the GC will walk every Task's frames.

## Roadmap

See [docs/roadmap.md](docs/roadmap.md) for the consolidated, prioritized backlog (design track and
implementation waves). High-level milestones:

1. **IR** (done): typed register IR, text format, verifier (and a first interpreter, since removed)
2. **Binary module image + `kit build`** (done): self-contained executables (runtime + appended
   image, [docs/internals/image.md](docs/internals/image.md)). Still to do: an mmap-able image with layouts,
   MethodTables and string literals pre-baked at build time
3. **Front end for `.k`** (done): self-hosted (`compiler/`, unified `kit` executable bootstrapped
   from `bootstrap/kit.kimg` and verified with the 2-stage fixed-point bootstrap test). The
   legacy C++ front end (`src/front/`) and C++ CLI/driver (`src/cli/main.cpp`, `src/cli/compile.cpp`)
   have been removed.
4. **Objects + GC** (partly done): classes, arrays and strings, and a precise, moving, generational,
   parallel stop-the-world collector like the JVM's Parallel GC ([docs/internals/memory.md](docs/internals/memory.md) §5)
5. **IR v2** (in progress): generic IR, nullable refs, closures, `switch`/`trap`, generic
   virtual/interface methods, unboxed optionals (`Int?`, `Point?`, `T?`), and structs (including
   reference fields and generic structs). Done in [P3.5](docs/design/ir-v2.md#phases):
   [exact runtime nullability](docs/language/nullability.md) (N1–N4),
   [structured linking](docs/design/modules.md#structured-linking) (L1–L4), and
   [generic code sharing](docs/internals/jit.md#shared-generic-code). **Next:**
   [D7 KIR prefix-type syntax](docs/design/ir-v2.md#d7-prefix-types-and-nullability),
   `indy`, and remaining [P4](docs/design/ir-v2.md#phases) struct/byref features (interfaces,
   `ref` parameters, `readonly`/`ref struct`).
6. **Baseline JIT** with [asmjit](https://github.com/asmjit/asmjit) (phases J1–J3 done; the only
   way code runs, compiled on first call, with call/loop counters, OSR, and a profiling tier): inline allocation/dispatch/type
   checks, intra-block GP register cache, fused branches, and loop-header OSR ([docs/internals/jit.md](docs/internals/jit.md))
7. **Green threads**: `spawn` + channels on one OS thread, preempting at safepoint polls
8. **C interop**: `external fun`, asmjit call stubs, opt-in dynamic build
9. **GC toward ZGC**: region heap, then concurrent mark, concurrent relocation with colored
   pointers, then generations again on top of it ([docs/design/design.md](docs/design/design.md) §4)
10. **Execution tiers** ([docs/internals/jit.md](docs/internals/jit.md), "Plan: the tiers"): T0 template code with
    counters, T1 profiling (done), guarded speculation with deoptimization (done: direct calls for
    monomorphic sites, pruned branches), in-memory SSA with constant folding and null/bounds-check
    elision (done, [docs/internals/jit-optimizations.md](docs/internals/jit-optimizations.md)),
    then the remaining optimizing T2 work (cross-block register allocation, guarded-call inlining,
    escape analysis/SROA), with an embedded training profile (`kit build --pgo`) and build-time
    closed-world facts (CHA, escape summaries, instantiations)
11. Later: optimized code cached in the image, M:N scheduler, epoll-based I/O,
    a fully static musl runtime
12. **Self-hosted build tooling** (done): linking, IR verification, image serialization,
    executable packaging, ahead-of-time precompilation, and the `kit` CLI are all written in Kit
    under `compiler/`, unified into a single self-hosted `kit` executable (`kitrt` + `kit.kimg`).
