# Self-hosted Kit compiler

`kitc` is the sole `.kit` front end. It runs as the self-hosted image embedded in
`src/cli/kitrt.cpp`, whose native host does not implement Kit syntax. See the
[language reference](../docs/language/reference.md) and
[pipeline overview](../docs/architecture.md).

## Where behavior lives

| Path | Responsibility |
|---|---|
| `entry/Main.kit` | Command-line compilation, diagnostics, emitted `.kimg` / `.kir`, and `kit ir inspect` dump |
| `entry/ProjectBuild.kit` | Project module parts and link plans |
| `project/` | `kit.toml` manifests, dependencies, source discovery and `.klib` bundles |
| `collections/` | Compiler-local insertion-ordered collections shared across phases (`IndexMap`, `IndexTable`, `MultiMap`) |
| `syntax/` | Lexer and AST; the parser entry point is `Parser.kit` (`parse`), with declarations, classes, statements, expressions and types in `Parser{Decl,Class,Stmt,Expr,Type}.kit` |
| `sema/` | Symbols, types, flow facts, bodies and overload selection. `Sema.kit` (`Checker`) covers declarations, inheritance and generics; `SemaBody.kit` (`BodyChecker`) is the entry point for bodies, with the `Sema*.kit` helpers beneath it |
| `lowering/` | Reachability, type conversion and checked-body lowering. `Lower.kit` (`FnLowerer`) dispatches to the `Lower*.kit` helpers, which emit through `FnEmitter.kit`; `ProgramLowering.kit` assembles the module |
| `ir/` | Typed declarations and function bodies (`IrModule.kit`), types and call targets (`IrType.kit`), instructions (`IrInstr.kit`) and textual KIR (`IrPrinter.kit`) |
| `image/` | Binary module `.kimg` encoder, reader, and `javap`-style printer (`ImageWriter.kit`, `ImageReader.kit`, `ImagePrinter.kit`, generated `OpTable.kit`) |
| `Diag.kit` | Source diagnostics shared by the phases |

`kit.toml` makes this directory the app module `kit`; it compiles every `.kit`
file under it, including the project and bundle loader in `project/`.

## Invariants

- Semantic analysis chooses types, visibility and overloads before lowering.
  Lowering preserves those choices in open signatures and generic type
  arguments; the linker and runtime do not repeat source overload resolution.
- The checked-in `../bootstrap/kit.kimg` is a generated binary seed. Never edit it by
  hand, and do not use new language syntax in compiler sources until
  a seed that supports it has been promoted.
- Keep diagnostics at the phase that has the source context. IR verification
  is Kit code in `verify/`, effect inference for tooling (`kit query`, image inspection) is
  `effects/`, and the image encoder is `image/`. The native
  `../src/ir/` and `../src/image/` only load and link images for the runtime.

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
