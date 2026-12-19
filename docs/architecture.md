# How Kit runs a program

For a specific change, start with [change recipes](changes.md). The boundaries
below are responsibilities, not separate Kit packages.

## From source to a verified module

1. The unified self-hosted [CLI](../compiler/entry/Main.kit) (`kit`) runs inside
   [kitrt](../src/cli/kitrt.cpp), which loads the appended `kit.kimg` (with precompiled x86-64
   code and bundled `std/kit/**/*.kit`, `std/test/*.kit`, and `std.kimg` in its `Resources` section).
   `kit compile` provides the low-level compiler/linker/packager plumbing.
2. [Main.kit](../compiler/entry/Main.kit) drives `compiler/syntax/` (tokens and AST),
   `compiler/sema/` (symbols, types and checked bodies) and `compiler/lowering/`
   (checked bodies to [typed IR](../compiler/ir)). [Language reference](language/language.md).
3. For projects, [the driver](../driver/src/Project.kit) discovers dependencies.
   [ProjectBuild.kit](../compiler/entry/ProjectBuild.kit) compiles module parts in memory
   (or emits a link plan under `kit compile --project`). [Module design](design/modules.md).
4. `compiler/image/` encodes `IrModule` into binary `.kimg` modules, links parts
   (`Linker.kit`), verifies the [IR contract](internals/ir.md) (`compiler/verify/`, over the
   resolved lookups of `ImageIndex.kit`), and packages standalone executables (`Exe.kit`). `kit compile --emit-kir` emits textual IR for
   debugging. `compiler/effects/` infers per-function effect summaries of a verified image for
   `kit query` and `kit ir inspect --effects`; the runtime and JIT do not use it. The native [image loader](../src/image/image.cpp) reads verified images into the
   [module model](../src/ir/ir.h).

## Execution and packaging

- `src/vm/` manages calls, dispatch, tasks, globals, natives (including `kit.rt.precompile` and
  `kit.rt.runImage`), and `src/runtime/` owns object layout and garbage collection. See
  [memory](internals/memory.md).
- `src/jit/` compiles code for x86-64. The register-based IR is not SSA; the
  optimizer builds its own [SSA view](../src/jit/ssa.cpp). See the
  [JIT](internals/jit.md) and [optimization catalog](internals/jit-optimizations.md).
- `src/image/` provides the read-only [binary image](internals/image.md) loader and executable
  footer reader (`read_embedded_image`). Standalone executables combine the bare runtime
  ([kitrt](../src/cli/kitrt.cpp)) with a precompiled `.kimg` and `KITEXE` footer.

## Building the compiler itself

`kitrt --image bootstrap/kit.kimg` runs the checked-in seed. [The build script](../cmake/build_kit.cmake)
compiles the [compiler project](../compiler/kit.toml) and its `driver` dependency to produce `std.kimg`,
`kit.kimg`, and the unified `kit` executable. The [bootstrap test](../tests/bootstrap.cmake)
checks successive compiler generations for a fixed point (`kit1.kimg == kit2.kimg`). A seed
promotion is a separate operation; see [repository rules](../AGENTS.md).
Local iteration timing, SHA-keyed artifact caches, and verified-compiler receipts are
maintained by [tools/iterate.py](../tools/iterate.py).
