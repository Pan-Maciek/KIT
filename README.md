# kit

A small language and VM designed together — **batteries included**.

Kotlin-inspired syntax (`.kit`). Exact types and nullability at runtime. Reified
generics with shared code that the JIT can specialize. Structs and byrefs to
keep pressure off the GC. Closed-world programs that ship as one executable.
Compiler, runtime, formatter, LSP, docs, and semantic tools in a single `kit`
binary.

```mermaid
flowchart LR
  source[".kit source"] --> kit["kit compiler"]
  kit --> kir["IR / .kimg"]
  kir --> jit["tiered x86-64 JIT"]
  jit --> heap["GC heap"]
  kit --> exe["self-contained exe"]
  exe --> jit
```

---

## Try it

Assumes `kit` is on your `PATH`. Full file: [`examples/readme.kit`](examples/readme.kit).

```kotlin
// Split a restaurant bill. Amounts are cents; leftover pennies go first.
import kit.core.*
import kit.io.*

struct Money(val cents: Int) {
    fun format(): String {
        val frac = cents % 100
        val pad = if (frac < 10) "0" else ""
        return "${cents / 100}.$pad$frac"
    }
}

error object NoGuests

fun split(total: Money, names: Array<String>): NoGuests!Array<Money> {
    if (names.size == 0) return NoGuests
    val base = total.cents / names.size
    val rem = total.cents % names.size
    return Array<Money>(names.size) { i ->
        Money(base + if (i < rem) 1 else 0)
    }
}

fun main(args: Array<String>) {
    val cents = if (args.size > 0) try? parseInt(args[0]) else null
    if (cents == null || cents < 0 || args.size < 2) {
        eprintln("usage: readme CENTS NAME...")
        exitProcess(1)
        return
    }

    val names = Array<String>(args.size - 1) { args[it + 1] }
    val shares = try? split(Money(cents), names)   // error -> null
    if (shares == null) {
        eprintln("need at least one name")
        exitProcess(1)
        return
    }

    for (i in names.indices) println("${names[i]}: ${shares[i].format()}")
}
```

```sh
kit run examples/readme.kit 1000 Ada Ben Cy        # Ada: 3.34  Ben: 3.33  Cy: 3.33
kit compile --emit-kir examples/readme.kit         # peek at lowered IR
kit build examples/readme.kit -o readme && ./readme 1000 Ada Ben Cy
```

---

## Commands

```sh
kit run examples/linked_list.kit 100000            # generics + null safety + GC
kit check examples/*.kit
kit build examples/wc.kit -o wc

kit new app hello                                  # kit.toml + src/ + test/
kit new console greeter                            # app with kit.console commands, completions, tests
kit test tests/data/projects/metrics-core
kit build tests/data/projects/metrics-core -o metrics-core.klib
```

```kotlin
@Test
fun adds() {
    assertThat(1 + 1).isEqualTo(2)
}
```

`kit --help` lists every command. More programs are in `examples/`.

### Build from source

This repo stores `bootstrap/**` (including the seed `bootstrap/kit.kimg`) in
[Git LFS](https://git-lfs.com). Run `git lfs install` once per machine, and `git lfs pull` if you cloned
before installing it. Without the real files, the bootstrap build fails.

The JIT targets Linux x86-64. Apple silicon runs it under Rosetta 2. Building needs C++23 and CMake 3.28+.

```sh
make debug                                       # configures/builds the Debug tree under build/
export PATH="$PWD/build:$PATH"                   # then use `kit` as above
ctest --test-dir build                           # or: kit_tests [filter]
```

`make debug` and `tools/build.sh` cap build parallelism using available memory; avoid bare
`cmake --build ... -j`, which can overwhelm the machine. For a focused build (for example only the
test runner), use `tools/build.sh debug --target kit_tests`.

An ordinary `make debug`/`make release` rebuilds the compiler and tests from the existing bootstrap
seed; it does not advance the seed. `make kitc-next` builds and verifies the next self-hosted
generation under `build/stage/`, `make kitc-promote` updates `bootstrap/kit.kimg` when a seed
change is intended, and `make kitc-seed` recreates the current generation from the checked-in seed
(`make kitc-next` does this automatically when the generation is missing or its image format
version differs from the seed). Failed candidates keep their logs under
`build/stage/failed-N/logs/`. See [bootstrap recovery](AGENTS.md#bootstrap-recovery) for details,
including why `tools/check.sh --bootstrap` is much slower than a normal check.

Build options and the development workflow are in [AGENTS.md](AGENTS.md).

---

## Documentation

| Doc | Read it for |
|-----|-------------|
| [docs/language/reference.md](docs/language/reference.md) | Language syntax and semantics |
| [docs/language/stdlib.md](docs/language/stdlib.md) | Standard library packages |
| [docs/architecture.md](docs/architecture.md) | How a program goes from source to execution |
| [docs/roadmap.md](docs/roadmap.md) | What has shipped and what is planned |
| [Kit design review](docs/design/assumptions-review.md) | Design assumptions, precedents, measured tradeoffs and research priorities |
| [docs/design/language-runtime-comparison.md](docs/design/language-runtime-comparison.md) | How Kit's language and runtime compare with other performance-oriented languages |
| [docs/changes.md](docs/changes.md) | Where to make a change |

---

## Layout

| Path | Role |
|------|------|
| [`compiler/`](compiler/README.md) | Self-hosted compiler, project loader, linker, verifier, packaging, CLI |
| [`src/`](src/runtime/README.md) | Native runtime (`kitrt`), image loader, VM, GC, [JIT](src/jit/README.md) |
| `jit/` | The JIT being ported to Kit, as modules independent of the compiler: [`asm-x64`](jit/asm-x64), [`core`](jit/core) and the [`precompile`](jit/precompile) driver |
| `std/kit/`, `std/test/` | Standard library and test support (`std-test` module) |
| [`tests/`](tests/README.md) | Suites and fixtures |
| `examples/` | Runnable programs |
| [`editors/`](editors/zed/README.md) | VS Code and Zed extensions, and a tree-sitter grammar |
| `docs/` | Language, IR, design, roadmap |

Also: [IR README](src/ir/README.md).
