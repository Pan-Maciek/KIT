# Self-hosted Kit compiler

`kit` is the sole `.kit` front end and its CLI. See the
[language reference](../docs/language/reference.md) and
[pipeline overview](../docs/architecture.md).

## Projects

Each directory with a `kit.toml` is a module: `internal` declarations are private to it, and it
may use only the modules its manifest lists. The dependencies run one way, down this table.

| Project (module) | Directories | Responsibility | Depends on |
|---|---|---|---|
| `.` (`kit`) | `cli/`, `daemon/`, `entry/` | The CLI: command orchestration and the compiler daemon | all below |
| `tooling/` (`kit-tooling`) | `analysis/`, `fmt/`, `lsp/`, `project/` | Editor services, formatting, `kit.toml` projects and bundled resources | frontend, image, ir, common |
| `frontend/` (`kit-frontend`) | `syntax/`, `sema/`, `typed/`, `lowering/` | Source to IR | image, ir, common |
| `image/` (`kit-image`) | `.`, `verify/`, `effects/`, `regions/` | `.kimg` encoding, reading, linking, tree shaking and verification | ir, common |
| `ir/` (`kit-ir`) | | Typed IR: types, instructions, modules and textual KIR | common |
| `common/` (`kit-common`) | `collections/` | Opcode table, primitive types, source positions, diagnostics | std only |

The JIT and its assembler are projects of their own under [`jit/`](../jit/) and depend on none of these.

## Where behavior lives

| Path | Responsibility |
|---|---|
| `entry/Main.kit` | Command-line compilation, diagnostics, emitted `.kimg` / `.kir`, and `kit ir inspect` dump |
| `entry/ProjectBuild.kit` | Project module parts and link plans |
| `tooling/project/` | `kit.toml` manifests, dependencies, source discovery and `.klib` bundles |
| `frontend/syntax/` | Lexer and AST; the parser entry point is `Parser.kit` (`parse`), with declarations, classes, statements, expressions and types in `Parser{Decl,Class,Stmt,Expr,Type}.kit` |
| `frontend/sema/` | Symbols, types, flow facts, bodies and overload selection. `Sema.kit` (`Checker`) covers declarations, inheritance and generics; `SemaBody.kit` (`BodyChecker`) is the entry point for bodies, with the `Sema*.kit` helpers beneath it |
| `frontend/lowering/` | Reachability, type conversion and checked-body lowering. `Lower.kit` (`FnLowerer`) dispatches to the `Lower*.kit` helpers, which emit through `FnEmitter.kit`; `ProgramLowering.kit` assembles the module |
| `ir/` | Typed declarations and function bodies (`IrModule.kit`), types and call targets (`IrType.kit`), instructions (`IrInstr.kit`) and textual KIR (`IrPrinter.kit`) |
| `image/` | Binary module `.kimg` encoder, reader, and `javap`-style printer (`ImageWriter.kit`, `ImageReader.kit`, `ImagePrinter.kit`) |
| `common/OpTable.kit` | Opcodes and type kinds, generated from `src/ir/ops.def` by `tools/gen_op_table.py` |
| `common/Diag.kit` | Source diagnostics shared by the phases |

## Invariants

- Semantic analysis chooses types, visibility and overloads before lowering.
  Lowering preserves those choices in open signatures and generic type
  arguments; the linker and runtime do not repeat source overload resolution.
- The checked-in `../bootstrap/kit.kimg` is a generated binary seed. Never edit it by
  hand, and do not use new language syntax in compiler sources until
  a seed that supports it has been promoted.
- Keep diagnostics at the phase that has the source context. IR verification
  is Kit code in `image/verify/`, effect inference for tooling (`kit query`, image inspection) is
  `image/effects/`, and the image encoder is `image/`. The native
  `../src/ir/` and `../src/image/` only load and link images for the runtime.

## Focused checks

```sh
tools/build.sh debug --target kit_tests
build/kit_tests front_                         # source-language cases
build/kit_tests front_overload                 # narrower example
ctest --test-dir build -R self_host_bootstrap --output-on-failure
```

Use the [change recipes](../docs/changes.md) to select a narrower feature
test. Run `tools/check.sh` before committing; compiler changes must preserve
the self-host fixed point.
