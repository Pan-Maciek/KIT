# kit

A small language and VM designed together — **batteries included**.

Kotlin-inspired syntax (`.kit`). Exact types and nullability at runtime. Reified
generics with shared code that the JIT can specialize. Structs and byrefs to
keep pressure off the GC. Closed-world programs that ship as one executable.
Compiler, runtime, formatter, LSP, docs, and semantic tools in a single `kit`
binary.

> The name started as “Kotlin + JIT.” Today **kit** means the language and its
> toolchain ship as one kit — tools cannot drift from the language.

| | |
|---|---|
| **Language** | [guide](docs/language/language.md) · [reference](docs/language/reference.md) |
| **Internals** | [IR](docs/internals/ir.md) · [memory](docs/internals/memory.md) · [image](docs/internals/image.md) · [JIT](docs/internals/jit.md) |
| **Design** | [execution model](docs/design/design.md) · [tooling](docs/design/tooling.md) · [roadmap](docs/roadmap.md) |
| **Repo** | [architecture](docs/architecture.md) · [change recipes](docs/changes.md) · [AGENTS.md](AGENTS.md) |

```mermaid
flowchart LR
  source[".kit source"] --> kitc["kit compiler"]
  kitc --> kir["IR / .kimg"]
  kir --> jit["tiered x86-64 JIT"]
  jit --> heap["GC heap"]
  kitc --> exe["self-contained exe"]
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

## Language ↔ runtime

Co-design bets — not a feature checklist:

| Bet | Idea |
|-----|------|
| **Exact types** | Reified generics; `List<String>` ≠ `List<String?>`. Nullability is a VM contract. Immutability / readonly are optimizer facts. |
| **Shared generics** | Compatible reference instantiations share one body; the JIT specializes from the concrete types that actually run. |
| **High-level IR** | Virtual calls, generics, and closures stay first-class. Sugar is desugared; meaning is not. |
| **GC by pressure** | Structs, byrefs, spans, inline fields stay off the heap. Collect what remains (today: generational parallel; direction: concurrent / ZGC-style). |
| **Closed world** | No dynamic class loading → CHA, build-time DCE, precomputed layouts. One file embeds `kitrt` + the module image. |
| **Errors by cost** | Expected failures are values (`E!T`); bugs are exceptions. Happy path stays cheap. |
| **Batteries included** | `run` / `build` / `test` / `fmt` / `lsp` / `doc` / `query` / `refactor` share the compiler front end — one binary, zero skew. |

Also planned: opt-in static C (`@C` / `@Intrinsic`) and green threads (`spawn` +
channels, no `async` coloring). See [c-interop](docs/design/c-interop.md),
[design](docs/design/design.md), [status](docs/status.md).

---

## Everyday commands

```sh
kit run examples/linked_list.kit 100000            # generics + null safety + GC
kit run examples/split_bill.kit 1000 Ada Ben Cy
kit check examples/*.kit
kit build examples/wc.kit -o wc

kit new app hello                                # kit.toml + src/ + test/
kit new console greeter                          # app with kit.console commands, completions, tests
kit run tests/data/projects/app
kit check compiler
kit test tests/data/projects/metrics-core
kit build tests/data/projects/metrics-core -o metrics-core.klib
```

```kotlin
@Test
fun adds() {
    assertThat(1 + 1).isEqualTo(2)
}
```

More under `examples/`. Modules: [docs/design/modules.md](docs/design/modules.md).
Tests: [language.md § Tests](docs/language/language.md#tests).
GC flags (`--gc-stress`, `--gc-stats`, heap sizes / `KIT_*`):
[memory.md](docs/internals/memory.md).

---

## Build from source

**Git LFS:** this repo stores `bootstrap/**` (including the seed `bootstrap/kit.kimg`)
in [Git LFS](https://git-lfs.com). Install `git-lfs` and run `git lfs install` once
per machine, then clone or pull as usual. Without it, `bootstrap/kit.kimg` is a small
pointer file and the bootstrap build fails. If you cloned before installing, run
`git lfs pull` to fetch the real files.

**Platform:** Linux x86-64 (primary). Apple silicon runs the JIT under Rosetta 2
(CMake defaults to `x86_64`; a native `arm64` tree builds but cannot run
programs). Needs C++23, CMake 3.28+, and a pinned [asmjit](https://github.com/asmjit/asmjit)
fetch on first configure.

```sh
cmake -S . -B build && cmake --build build -j
export PATH="$PWD/build:$PATH"                   # then use `kit` as above
ctest --test-dir build                           # or: kit_tests [filter]
```

| Option | Role |
|--------|------|
| `KIT_SANITIZE` | ASan + UBSan |
| `KIT_WERROR` | Warnings as errors |
| `KIT_STATIC_RUNTIME` | Default ON on Linux — static libstdc++/libgcc so outputs depend only on glibc |
| `KIT_BUNDLE_LLVM` | Bundle Clang/LLD for [static C archives](docs/design/c-interop.md#native-toolchain-distribution) |

`build/kit` is bootstrapped from `bootstrap/kit.kimg` (`kitrt` + precompiled
`kit.kimg` with bundled std). Override with `KIT_IMAGE` if needed. Local timing
and SHA-keyed caches: `tools/iterate.py`, [AGENTS.md](AGENTS.md).

---

## Layout

| Path | Role |
|------|------|
| [`compiler/`](compiler/README.md) | Self-hosted compiler, linker, verifier, packaging, CLI |
| `driver/` | Projects and `.klib` bundles (built into `kit`) |
| [`src/`](src/runtime/README.md) | Native runtime (`kitrt`), image loader, VM, GC, [JIT](src/jit/README.md) |
| `std/kit/`, `std/test/` | Standard library and test support (`std-test` module) |
| [`tests/`](tests/README.md), `examples/` | Suites, fixtures, runnable programs |
| `docs/` | Language, IR, design, roadmap |

Also: [IR README](src/ir/README.md).
