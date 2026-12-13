# kit

**kit** (Kotlin + JIT) is a toy programming language for tinkering. Its syntax is mostly Kotlin-like
and its runtime model is CLR-like. The plan is tiered execution: a baseline JIT, then an
optimizing JIT with PGO, plus a precise, moving, generational GC. Source files will use
the `.k` extension.

Right now kit has the **IR** (a typed, register-based, non-SSA generic IR with a text form,
`.kir`), a verifier, a baseline JIT (`x86-64`) that runs all code, and a first runtime
heap: classes, arrays and strings with a precise, moving, generational parallel GC. See
[docs/ir.md](docs/ir.md); the planned object model and GC are in [docs/memory.md](docs/memory.md).
The self-hosted `.k` compiler (`compiler/*.k`, `kitc`) compiles top-level functions, classes
(inheritance, virtual/interface dispatch, generics, properties, `init` blocks), strings, `println`,
primitive and reference arrays, and Kotlin null safety (`T?`, `?.`, `?:`, `!!`, smart casts) to
IR; see [docs/language.md](docs/language.md). `kit build` turns a program into a **self-contained
executable**: the kit runtime (`kitrt`: no compiler or verifier) with a binary module image appended; see
[docs/image.md](docs/image.md).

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

The self-hosted compiler (`compiler/*.k`) is bootstrapped from `bootstrap/kitc.kir` during the CMake
build via `kit_boot` and embedded directly into `kit` (`build/kitc.kimg`). std is a module: kitc is
linked from a std part and a compiler part, and the new kitc compiles std once more into
`build/std.kimg`, which is also embedded and linked into every `.k` program. You can also override
which compiler image/IR is used via `KIT_KITC` (std is then compiled by that kitc):

```sh
KIT_KITC=$PWD/stage/current/kitc.kimg ./build/kit run examples/fib.k 20
```

## Run

```sh
./build/kit run examples/fib.kir 20               # calls main(20)   -> 6765
./build/kit run examples/fib.kir --entry fib 30   # calls fib(30)    -> 832040
./build/kit check examples/*.kir                  # parse + verify
./build/kit fmt examples/sum.kir                  # print canonical IR
./build/kit run examples/binary_trees.kir 16      # GC benchmark
./build/kit run --gc-stress --gc-stats examples/linked_list.kir 1000
./build/kit run examples/hello.k                  # Hello, kit!
./build/kit run examples/primes.k 10000           # .k source is compiled first -> 1229
./build/kit run examples/linked_list.k 100000     # classes + null safety + GC
./build/kit run examples/binary_trees.k 10        # classes + GC benchmark in .k
./build/kit run examples/sort.k 1000              # Array<Int> + Array<Long>
./build/kit ir examples/gcd.k                     # print the IR lowered from .k source
KIT_JIT_DUMP=fib ./build/kit run examples/fib.kir 5   # print compiled code
```

## Projects (kit.toml)

```sh
./build/kit run tests/data/projects/app             # a kit.toml project + its path dependencies
./build/kit run --with-tests tests/data/projects/metrics-core --entry metrics.registryTest
./build/kit build tests/data/projects/metrics-core -o metrics-core.klib   # a library bundle (zip)
```

See [docs/modules.md](docs/modules.md) for modules, packages and the manifest format.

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

See [docs/language.md](docs/language.md#tests).

## Build executables

```sh
./build/kit build examples/fib.k -o fib          # fib = kit runtime + module image
./fib 30                                          # runs main(30) -> 832040; needs no other files
KIT_GC_STRESS=1 KIT_GC_STATS=1 ./fib 20           # GC options come from the environment
./build/kit build --image-only examples/fib.k -o fib.kimg   # just the image, for debugging:
./build/kit run fib.kimg 30                       #   run it
./build/kit fmt fib.kimg                          #   or print the IR inside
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

```
src/ir/      types, opcode table (ops.def), IR data structures, builder,
             lexer, parser, printer, verifier
src/runtime/ object layout, MethodTables, the GC heap and handles
src/vm/      the VM: values, Tasks, instantiation, dispatch, globals and natives
src/jit/     baseline JIT compiler and runtime stubs (asmjit, x86-64)
src/compile.*  embedded self-hosted compiler driver (runs kitc.kimg via kitcore)
compiler/    the self-hosted .k compiler ("kitc"), written in .k
driver/      kit.toml projects and .klib bundles, written in .k and built into kitc
bootstrap/   checked-in text-IR seed (kitc.kir) used to bootstrap kitc at build time
src/image/   binary module image (save/load) and self-contained executables
src/main.cpp kit CLI (and minimal KIT_BOOT runner)
src/kitrt.cpp runtime of built executables, embedded into kit
tests/       self-contained test runner and tests
examples/    sample .kir and .k programs
docs/ir.md   IR specification
docs/memory.md  object model, layout and GC (implemented parts marked)
docs/language.md  the .k language subset and how it lowers to IR
docs/overloading.md  function overloading: resolution, return types, symbol names
docs/image.md  module image format, executable footer and startup
docs/design.md execution model: IR v2, generics, GC direction, run modes
docs/modules.md  modules, packages and libraries (design only)
docs/jit.md    baseline JIT: design and phases (J1–J3 done, on by default)
docs/jit-optimizations.md  catalog of JIT optimizations: done, and planned
```

## Design goals

The execution model (what the JIT is for, IR v2, reified generics, the ZGC-style GC, and the
two run modes) is in [docs/design.md](docs/design.md).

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
- **Opt-in C interop** (like Go's `CGO_ENABLED`). By default builds are static with no `dlopen`.
  Code that declares `external fun` gets a dynamic-glibc runtime, and the call stubs are generated
  with asmjit.
- **Green threads** (goroutine-style `spawn` + channels, with no `suspend` function coloring).
  They start N:1 on a single OS thread. Execution state already lives in `Task`s
  (`src/vm/task.h`), and the GC will walk every Task's frames.

## Roadmap

1. **IR** (done): typed register IR, text format, verifier (and a first interpreter, since removed)
2. **Binary module image + `kit build`** (done): self-contained executables (runtime + appended
   image, [docs/image.md](docs/image.md)). Still to do: an mmap-able image with layouts,
   MethodTables and string literals pre-baked at build time
3. **Front end for `.k`** (done): self-hosted (`compiler/*.k`, embedded `kitc.kimg`, bootstrapped
   from `bootstrap/kitc.kir` and verified with the 2-stage fixed-point bootstrap test). The
   legacy C++ front end (`src/front/`) has been removed.
4. **Objects + GC** (partly done): classes, arrays and strings, and a precise, moving, generational,
   parallel stop-the-world collector like the JVM's Parallel GC ([docs/memory.md](docs/memory.md) §5)
5. **IR v2** (in progress): generic IR, nullable refs, closures and a first slice of structs
   and byrefs. **Next in [P3.5](docs/ir-v2.md#phases):** restore [exact runtime nullability](docs/nullability.md)
   (N1–N3), [link structured declarations](docs/modules.md#structured-linking) (L1–L3 done, L4 next),
   then [share generic code by type shape](docs/jit.md#shape-based-generic-code-sharing)
   in the JIT and `kit build`, before [prefix types and nullability](docs/ir-v2.md#d7-prefix-types-and-nullability)
   and generic virtual methods.
6. **Baseline JIT** with [asmjit](https://github.com/asmjit/asmjit) (phases J1–J3 done; the only
   way code runs, compiled on first call, with call/loop counters, OSR, and a profiling tier): inline allocation/dispatch/type
   checks, intra-block GP register cache, fused branches, and loop-header OSR ([docs/jit.md](docs/jit.md))
7. **Green threads**: `spawn` + channels on one OS thread, preempting at safepoint polls
8. **C interop**: `external fun`, asmjit call stubs, opt-in dynamic build
9. **GC toward ZGC**: region heap, then concurrent mark, concurrent relocation with colored
   pointers, then generations again on top of it ([docs/design.md](docs/design.md) §4)
10. **Execution tiers** ([docs/jit.md](docs/jit.md), "Plan: the tiers"): T0 template code with
    counters, T1 profiling (done), guarded speculation with deoptimization (done: direct calls for
    monomorphic sites, pruned branches), then the optimizing T2 (SSA built from the IR,
    inlining, specialization), with an embedded training profile
    (`kit build --pgo`) and build-time closed-world facts (CHA, escape summaries, instantiations)
11. Later: optimized code cached in the image, M:N scheduler, epoll-based I/O,
    a fully static musl runtime
12. Later: **self-hosted build tooling.** What turns IR into an executable (today the C++ `kit build`:
    `.kir` parsing and verification, image serialization, executable packaging, and later the
    ahead-of-time precompilation of methods into the image) is to be written in kit too, like kitc
