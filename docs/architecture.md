# How Kit runs a program

For a specific change, start with [change recipes](changes.md). The boundaries
below are responsibilities, not separate Kit packages.

## From source to a verified module

1. The unified self-hosted [CLI](../compiler/entry/Main.kit) (`kit`) runs inside
   [kitrt](../src/cli/kitrt.cpp), which loads the appended `kit.kimg` (with precompiled x86-64
   code and bundled `std/kit/**/*.kit`, `std/test/*.kit`, and `std.kimg` in its `Resources` section).
   `kit compile` provides the low-level compiler/linker/packager plumbing.
2. [Main.kit](../compiler/entry/Main.kit) drives `compiler/frontend/syntax/` (tokens and AST),
   `compiler/frontend/sema/` (symbols, types and checked bodies) and `compiler/frontend/lowering/`
   (checked bodies to [typed IR](../compiler/ir)). The front-end files are listed below; the language is in the
   [language reference](language/reference.md).
3. For projects, [the project loader](../compiler/tooling/project/Project.kit) discovers dependencies.
   [ProjectBuild.kit](../compiler/entry/ProjectBuild.kit) compiles module parts in memory
   (or emits a link plan under `kit compile --project`). [Module design](design/modules.md).
4. `compiler/image/` encodes `IrModule` into binary `.kimg` modules, links parts
   ([ImageLinker.kit](../compiler/image/ImageLinker.kit)), inlines tiny functions into their callers
   when the image will be run or packaged ([Inliner.kit](../compiler/image/Inliner.kit)), verifies the [IR contract](internals/ir.md) (`compiler/image/verify/`, over the
   resolved lookups of `ImageIndex.kit`), and packages standalone executables (`Exe.kit`). `kit compile --emit-kir` emits textual IR for
   debugging. `compiler/image/effects/` infers per-function effect summaries of a verified image for
   `kit query` and `kit ir inspect --effects`; the runtime and JIT do not use it. The native [image loader](../src/image/image.cpp) reads verified images into the
   [module model](../src/ir/ir.h).

   The **image linker** combines parts and checks module visibility at build time. It shares
   image declarations and reference lookups with the verifier. The **runtime linker**
   ([link_module](../src/ir/link.cpp)) resolves one loaded image into runtime indices,
   dispatch slots and box links. With precompiled code it links each function when it is first used. Standalone programs
   depend on the runtime model and the image format, independently of compiler types.

## Front-end components

`compiler/` is the self-hosted `.kit` compiler. It runs inside the [kitrt host](../src/cli/kitrt.cpp).
Per-construct entry points are in [change recipes](changes.md).

| Path | Contents |
|------|----------|
| `compiler/*/kit.toml` | the compiler's projects and their dependencies ([compiler/README.md](../compiler/README.md)) |
| `compiler/common/Diag.kit` | source positions and error collection |
| `compiler/common/collections/` | compiler-local insertion-ordered collections (`IndexMap`, `IndexTable`, `MultiMap`) |
| `compiler/frontend/syntax/Lexer.kit` | tokens with source positions, UTF-8 string escapes, and a "newline before" flag |
| `compiler/frontend/syntax/Ast.kit` | AST: `Expr`, `Stmt`, `FunDecl`, `ClassDecl`, `File` |
| `compiler/frontend/syntax/AstWalk.kit` | `forEachChild` over syntax nodes, for passes that only care about some kinds |
| `compiler/frontend/syntax/Parser.kit` | parser entry point (`parse`) and shared parser state |
| `compiler/frontend/syntax/ParserDecl.kit`, `ParserClass.kit`, `ParserModifiers.kit` | declarations, class, trait, object and struct bodies, and modifiers |
| `compiler/frontend/syntax/ParserStmt.kit` | statements |
| `compiler/frontend/syntax/ParserExpr.kit` | Pratt parsing for binary operators, primaries, lambdas and object literals |
| `compiler/frontend/syntax/ParserType.kit`, `ParserCursor.kit`, `ParserLookahead.kit` | type syntax, token cursor and lookahead |
| `compiler/frontend/sema/Types.kit` | semantic types (primitives, `String`, classes, arrays, generics, `T?`, `Null`) |
| `compiler/frontend/sema/TypeContext.kit`, `TypeSearch.kit`, `TypeMatcher.kit` | type interning, signature searches and structural matching |
| `compiler/frontend/sema/Symbols.kit`, `ErrorSets.kit`, `Program.kit` | declaration symbols, function error sets and program state |
| `compiler/frontend/sema/Sema.kit` | the `Checker`: declarations, types and generics |
| `compiler/frontend/sema/SemaDecls.kit`, `SemaInheritance.kit`, `SemaGenerics.kit` | declarations, trait members and generic instantiation |
| `compiler/frontend/sema/SemaConstructors.kit`, `SemaStructLayout.kit`, `PackedLayout.kit` | constructor functions and object literals; struct and packed layout |
| `compiler/frontend/sema/SemaContext.kit` | active type environment, diagnostic suppression, instantiation depth and saved body state |
| `compiler/frontend/sema/SemaBody.kit` | type checking of bodies and initializers, calls and flow-sensitive smart casts (`BodyChecker`) |
| `compiler/frontend/sema/SemaExpr.kit`, `SemaStmt.kit`, `SemaCalls.kit`, `SemaMemberCalls.kit` | expressions (including templates and tuples), statements (including lambdas and destructuring), calls and member calls, under `BodyChecker` |
| `compiler/frontend/sema/SemaFlow.kit` | per-body state: scopes, loops and smart-cast facts |
| `compiler/frontend/sema/SemaBinaryOps.kit` | binary operand compatibility and result types |
| `compiler/frontend/sema/SemaMembers.kit` | member lookup (`MemberLookup`, `methodsNamed`) |
| `compiler/frontend/sema/SemaTables.kit` | the checker's declaration tables and instance bookkeeping |
| `compiler/frontend/sema/GenericCall.kit` | argument checking order and overload selection |
| `compiler/frontend/sema/GenericTypeInference.kit` | unification of signature patterns with actual and expected types |
| `compiler/frontend/sema/OverloadResolution.kit` | applicability, specificity and candidate signatures |
| `compiler/frontend/sema/OverloadReturnCheck.kit` | return shapes shared by overloads |
| `compiler/frontend/lowering/DeclarationMetadata.kit` | module and declaration visibility metadata |
| `compiler/ir/IrModule.kit` | IR declarations and function bodies |
| `compiler/frontend/lowering/Lower.kit` | `FnLowerer`: lowers function bodies, constructors and initializers through the helpers below |
| `compiler/frontend/typed/TypedTree.kit` | the typed tree that lowering reads ([design](design/typed-tree.md)) |
| `compiler/frontend/typed/TypedTree.kit`, `compiler/frontend/lowering/LowerTyped.kit` | the typed nodes the checker builds, and their lowering |
| `compiler/frontend/lowering/FnEmitter.kit` | per-function instruction emission shared by the helpers |
| `compiler/frontend/lowering/LowerExpr.kit`, `LowerOps.kit` | unary and binary expressions, operator spellings, literal immediates, and equality (`genEqualTo`) |
| `compiler/frontend/lowering/LowerAccess.kit`, `LowerPlaces.kit`, `LowerAssign.kit` | member and index reads, assignable places (including `__kit_cell<T>` boxes for captured mutable locals), assignment |
| `compiler/frontend/lowering/LowerCalls.kit`, `LowerBuiltins.kit` | calls and compiler builtins |
| `compiler/frontend/lowering/LowerControlFlow.kit` | conditions, `if`, `when`, loops, `break`/`continue` |
| `compiler/frontend/lowering/LowerClosure.kit` | lambda lifting (`ClosureLowering.genLambda`) and closure calls |
| `compiler/frontend/lowering/LowerObjects.kit`, `LowerImmortal.kit` | object literals and constructor functions; immortal (object and enum) classes |
| `compiler/frontend/lowering/ProgramLowering.kit` | module assembly, declarations, global initializers and function emission |
| `compiler/frontend/lowering/OpenSignatures.kit` | open generic signatures and call references |
| `compiler/frontend/lowering/StructLowering.kit` | struct boxes, equality and hashing |
| `compiler/frontend/lowering/EqualityLowering.kit` | equality dispatch and virtual method references |
| `compiler/entry/Main.kit` | CLI entry (`kit`) |
| `bootstrap/kit.kimg` | checked-in binary seed that builds the `compiler/` project (see [AGENTS.md](../AGENTS.md)) |

### Lowering strategies

The [IR spec](internals/ir.md) defines what lowering may emit. Here is how the compiler uses it:

- **Classes and methods.** Each class becomes an IR `class` whose fields are its properties in source order.
  A method `m` lowers to a direct function `C.m(%this: ref<C>, ...)`. Source identifiers cannot contain `.`,
  so these names never collide with top-level functions. Primary constructors and `constructor fun`s
  build the object with one object literal (`LowerObjects.kit`).
- **Nullability.** Sema handles smart casts, which are flow-sensitive, and the IR does not. Wherever a
  nullable register flows into a non-null slot, lowering re-types it with `nonnull`, which cannot trap
  there. `x!!` is also a `nonnull`, and that one can trap. Safe-call chains branch to one shared
  null/elvis block. Optional primitives, structs and unbounded `T?` use the `opt.*` ops.
- **Registers.** Each parameter and local gets its own register, named after the variable. A shadowed
  name gets a suffix (`%x.1`). Expression temporaries (`%t.N`) come from a per-type pool and are freed
  at the end of the statement. `Unit` and `Nothing` values have no register.
- **Evaluation order** is left to right. An operand is copied to a temporary only when a later operand of
  the same expression can assign it (`x + x++`). A literal right operand becomes an immediate.
- **Conditions** lower to jumping code. `&&`, `||`, `!` and range checks in conditions become branches,
  never `and.bool`/`or.bool`. `if`/`when` used as an expression write the result (or the target
  variable) at the end of each branch.
- **`for` range loops** evaluate their bounds once and keep a hidden `last` register. The loop tests
  `i == last` before stepping, so `0..Int.MAX_VALUE` cannot overflow. A `step` rounds `last` to the last
  element the loop actually reaches. `for (x in arr)` reads `array.len` once.
- **Unreachable code** after `return`/`break`/`continue` goes into a fresh block, so every block ends in
  a terminator. Blocks keep their emission order, so the IR reads top to bottom.
- **Verification.** `compile()` always verifies its output. A verifier error is an internal compiler
  error, and the tests assert that it never happens.

## Execution and packaging

- `src/vm/` manages calls, dispatch, tasks, globals, natives (including `kit.rt.precompile` and
  `kit.rt.runImage`), and `src/runtime/` owns object layout and garbage collection. See
  [memory](internals/memory.md).
- `jit/` (Kit) makes the tier 0 code of every program, and `src/jit/` (C++) hosts it and makes the higher tiers,
  for x86-64. The register-based IR is not SSA; the
  optimizer builds its own [SSA view](../src/jit/ssa.cpp). See the
  [JIT](internals/jit.md) and [optimization catalog](internals/jit-optimizations.md).
- `src/image/` provides the read-only [binary image](internals/image.md) loader and executable
  footer reader (`map_embedded_image`). Standalone executables combine the runtime
  ([kitrt](../src/cli/kitrt.cpp) with the precompiled [Kit JIT](internals/jit.md#who-makes-tier-0-code)) with a
  precompiled `.kimg` and `KITEXE` footer.

## Building the compiler itself

`kitrt --image bootstrap/kit.kimg` runs the checked-in seed. [The build script](../cmake/build_kit.cmake)
compiles the [compiler project](../compiler/kit.toml) (including `compiler/tooling/project/`) to produce `std.kimg`,
`kit.kimg`, the runtime with the Kit JIT (`kitrt-jit`, from `jit/host`) and the unified `kit` executable. The [bootstrap test](../tests/bootstrap.cmake)
checks successive compiler generations for a fixed point (`kit1.kimg == kit2.kimg`). A seed
promotion is a separate operation; see [repository rules](../AGENTS.md).
Local iteration timing, SHA-keyed artifact caches, and verified-compiler receipts are
maintained by [tools/iterate.py](../tools/iterate.py).
