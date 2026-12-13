# Self-hosted Kit compiler

`kitc` is the sole `.k` front end. The native host in `src/cli/compile.cpp`
invokes its embedded image; it does not implement Kit syntax. See the
[language reference](../docs/language/language.md) and
[pipeline overview](../docs/architecture.md).

## Where behavior lives

| Path | Responsibility |
|---|---|
| `entry/Main.k` | Command-line compilation, diagnostics, emitted `.kimg` / `.kir`, and `javap` dump |
| `entry/ProjectBuild.k` | Project module parts and link plans |
| `syntax/` | Lexer, AST and parser for `.k` source |
| `sema/` | Symbols, types, flow facts, bodies and overload selection |
| `lowering/` | Checked-body lowering, declaration metadata and textual KIR |
| `image/` | Binary module `.kimg` encoder, reader, and `javap`-style printer (`ImageWriter.k`, `ImageReader.k`, `ImagePrinter.k`, generated `OpTable.k`) |
| `Diag.k` | Source diagnostics shared by the phases |

`../driver/src/` supplies project and bundle support and is appended to kitc
separately. `sources.txt` lists the compiler inputs in build order; add new
compiler files there, not directly to CMake.

## Invariants

- Semantic analysis chooses types, visibility and overloads before lowering.
  Lowering preserves those choices in open signatures and generic type
  arguments; the linker and runtime do not repeat source overload resolution.
- The checked-in `../bootstrap/kitc.kimg` is a generated binary seed. Never edit it by
  hand, and do not use new language syntax in compiler or driver sources until
  a seed that supports it has been promoted.
- Keep diagnostics at the phase that has the source context. Native IR
  verification and binary image loading are separate responsibilities under
  `../src/ir/` and `../src/image/`.

## Focused checks

```sh
cmake --build build --target kit kit_tests -j
build/kit_tests front_                         # source-language cases
build/kit_tests front_overload                 # narrower example
ctest --test-dir build -R self_host_bootstrap --output-on-failure
```

Use the [change recipes](../docs/changes.md) to select a narrower feature
test. Run `tools/check.sh` before committing; compiler changes must preserve
the self-host fixed point.
