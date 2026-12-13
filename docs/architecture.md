# How Kit runs a program

For a specific change, start with [change recipes](changes.md). The boundaries
below are responsibilities, not separate Kit packages.

## From source to a verified module

1. [The CLI](../src/cli/main.cpp) selects the command and input format.
   [compile.cpp](../src/cli/compile.cpp) runs the embedded compiler for `.k`
   inputs. It does not implement Kit syntax.
2. [kitc](../compiler/entry/Main.k) drives `compiler/syntax/` (tokens and AST),
   `compiler/sema/` (symbols, types and checked bodies) and `compiler/lowering/`
   (IR). [Language reference](language/language.md).
3. For projects, [the driver](../driver/src/Project.k) discovers dependencies.
   [ProjectBuild.k](../compiler/entry/ProjectBuild.k) emits module part images
   and a link plan. The native host links and verifies them.
   [Module design](design/modules.md).
4. `compiler/image/` encodes `IrModule` directly into binary `.kimg` modules on
   the main path (`--emit-kir` emits textual `.kir` for `kit ir` / debugging).
   The native [image loader](../src/image/image.cpp) reads them into the
   [module model](../src/ir/ir.h), and [verification](../src/ir/verifier.cpp)
   checks the [IR contract](internals/ir.md). Direct `.kir` inputs use the
   native [parser](../src/ir/parser.cpp) and skip the Kit front end.

## Execution and packaging

- `src/vm/` manages calls, dispatch, tasks, globals and natives. `src/runtime/`
  owns object layout and garbage collection. See [memory](internals/memory.md).
- `src/jit/` compiles code for x86-64. The register-based IR is not SSA; the
  optimizer builds its own [SSA view](../src/jit/ssa.cpp). See the
  [JIT](internals/jit.md) and [optimization catalog](internals/jit-optimizations.md).
- `src/image/` saves and loads [binary images](internals/image.md). Standalone
  executables combine a runtime ([kitrt](../src/cli/kitrt.cpp)) with an image.

## Building the compiler itself

`kit_boot` runs the checked-in seed. [The build script](../cmake/build_kitc.cmake)
uses [ordered compiler inputs](../compiler/sources.txt) plus driver sources to
produce `kitc.kimg`, embedded in `kit`. The [bootstrap test](../tests/bootstrap.cmake)
checks successive compiler generations for a fixed point. A seed promotion is a
separate operation; see [repository rules](../AGENTS.md).
