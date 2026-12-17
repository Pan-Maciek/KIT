# Self-hosted Kit compiler

`kitc` is the sole `.k` front end. The native host in `src/cli/compile.cpp`
invokes its embedded image; it does not implement Kit syntax. See the
[language reference](../docs/language/language.md) and
[pipeline overview](../docs/architecture.md).

## Where behavior lives

| Path | Responsibility |
|---|---|
| `entry/Main.k` | Command-line compilation, diagnostics, emitted `.kimg` / `.kir`, and `kit ir inspect` dump |
| `entry/ProjectBuild.k` | Project module parts and link plans |
| `syntax/` | Lexer and AST; the parser entry point is `Parser.k` (`parse`), with declarations, classes, statements, expressions and types in `Parser{Decl,Class,Stmt,Expr,Type}.k` |
| `sema/` | Symbols, types, flow facts, bodies and overload selection. `Sema.k` (`Checker`) covers declarations, inheritance and generics; `SemaBody.k` (`BodyChecker`) is the entry point for bodies, with the `Sema*.k` helpers beneath it |
| `lowering/` | Reachability, type conversion and checked-body lowering. `Lower.k` (`FnLowerer`) dispatches to the `Lower*.k` helpers, which emit through `FnEmitter.k`; `ProgramLowering.k` assembles the module |
| `ir/` | Typed declarations and function bodies (`IrModule.k`), types and call targets (`IrType.k`), instructions (`IrInstr.k`) and textual KIR (`IrPrinter.k`) |
| `image/` | Binary module `.kimg` encoder, reader, and `javap`-style printer (`ImageWriter.k`, `ImageReader.k`, `ImagePrinter.k`, generated `OpTable.k`) |
| `Diag.k` | Source diagnostics shared by the phases |

`kit.toml` makes this directory the app module `kit`; it compiles every `.k`
file under it and depends on `../driver/`, which supplies project and bundle
support.

## Invariants

- Semantic analysis chooses types, visibility and overloads before lowering.
  Lowering preserves those choices in open signatures and generic type
  arguments; the linker and runtime do not repeat source overload resolution.
- The checked-in `../bootstrap/kit.kimg` is a generated binary seed. Never edit it by
  hand, and do not use new language syntax in compiler or driver sources until
  a seed that supports it has been promoted.
- Keep diagnostics at the phase that has the source context. IR verification
  is Kit code in `verify/`, and the image encoder is `image/`. The native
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
