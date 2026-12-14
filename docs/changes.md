# Where to make a change

Run commands from the repository root after `cmake --build build --target kit kit_tests`.
Use [the pipeline](architecture.md) for context and [AGENTS.md](../AGENTS.md)
for full checks. Keep entries keyed to symbols rather than line numbers.

## Kit syntax and diagnostics

Start with [the lexer](../compiler/syntax/Lexer.k), [AST](../compiler/syntax/Ast.k)
and [parser](../compiler/syntax/Parser.k). Diagnostics use [Diag.k](../compiler/Diag.k).
Check [language semantics](language/language.md) and add successful and rejected
examples under [tests/compiler](../tests/compiler/). `build/kit_tests front_`
runs the source-language cases.

## Overloads and generics

[Checker.methodsNamed](../compiler/sema/Sema.k) collects methods.
[GenericCall.chooseOverload](../compiler/sema/GenericCall.k) checks visibility,
arguments and ambiguity; [OverloadResolution](../compiler/sema/OverloadResolution.k)
owns `applicable`, `fits` and signature formatting.
[GenericTypeInference](../compiler/sema/GenericTypeInference.k) matches type patterns;
[OverloadReturnCheck](../compiler/sema/OverloadReturnCheck.k) checks return shapes across declarations.
See [overloading](language/overloading.md), [module cases](../tests/compiler/modules.cpp)
and [generic runtime cases](../tests/integration/generics.cpp).
Run `build/kit_tests front_overload` and `build/kit test tests/data/overloading/Overloads.k`.

## Smart casts and nullability

Trace [flow facts](../compiler/sema/SemaFlow.k) into
[body checking](../compiler/sema/SemaBody.k). For runtime type identity, check
[IR types](../compiler/lowering/Ir.k) and [layout](../src/runtime/layout.cpp).
See [nullability](language/nullability.md). Run `build/kit_tests front_smart_casts`
and `build/kit_tests front_exact_nullability`.

## Lambdas and captures

Follow `parseLambda` → `checkLambda` → [FnLowerer.genLambda](../compiler/lowering/Lower.k).
[ProgramLowering](../compiler/lowering/ProgramLowering.k) names and emits the module's
cell class for captured mutable locals.
Test syntax and boxing with `build/kit_tests front_lambda`. For changes to capture
layout or execution also check [closure integration tests](../tests/integration/closures.cpp).

## Instructions and serialization

Check the [IR spec](internals/ir.md) and [opcode table](../src/ir/ops.def).
Check IR parsing in `tests/kir_legacy/`, [verification](../compiler/verify) with its [cases](../tests/verify), [image loading](../src/image/image.cpp)
and [opcode dispatch](../src/jit/codegen/dispatch.inc). For source emission check `Lower.k`.
Run `build/kit_tests opcode_spellings` and `build/kit_tests roundtrip`, then
exercise the operation in `tests/jit/`. Check [image compatibility](internals/image.md)
before changing serialized fields or opcode numbers.

Adding an opcode or spelling also changes the binary encoder's table: run
`python3 tools/gen_op_table.py` to rewrite `compiler/image/OpTable.k` (the
`op_table_generated` test fails otherwise), and `build/kit_tests image_optable`.

Changing the binary `.kimg` format requires updating the Kit writer in
[compiler/image](../compiler/image), the C++ reader in
[image.cpp](../src/image/image.cpp), the Kit reader and printer
([ImageReader.k](../compiler/image/ImageReader.k),
[ImagePrinter.k](../compiler/image/ImagePrinter.k)), and the image tests
(`build/kit_tests image_`, which includes `kit ir inspect` output).

## JIT optimization and garbage collection

[jit.cpp](../src/jit/jit.cpp) includes private fragments in one translation unit.
Start with [BodyCompiler](../src/jit/jit_codegen.inc) for shared state,
[JitImpl](../src/jit/jit_impl_lifecycle.inc) for tiering and installation, or
[runtime entry points](../src/jit/jit_impl_runtime_helpers.inc) for VM calls.
Follow `BodyCompiler::emit` in `src/jit/codegen/dispatch.inc` to the relevant implementation:

- `arithmetic.inc` and `branches.inc` — numeric operations, comparisons and control flow.
- `liveness.inc` and `registers.inc` — data flow, loop pinning and register caching.
- `frames.inc` and `calls.inc` — frame setup, profiling, deoptimization and call conventions.
- `heap.inc` and `wide.inc` — allocations, field and array access, structs and byrefs.

Run `build/kit_tests jit_tier_up` or pick a case in [tests/jit](../tests/jit/).
For allocations and roots check [heap](../src/runtime/heap.cpp), [memory rules](internals/memory.md)
and `tests/runtime/`. Repeat the relevant test with `KIT_GC_STRESS=1`.

## Project builds and linking

For manifests and bundles start in [driver/src](../driver/src/).
For module plans see [ProjectBuild.k](../compiler/entry/ProjectBuild.k);
for visibility and module lines see [DeclarationMetadata.k](../compiler/lowering/DeclarationMetadata.k).
Native runtime linking lives in `Module::link` in [ir.cpp](../src/ir/ir.cpp), while
build-time module linking lives in [Linker.k](../compiler/image/Linker.k).
Run `build/kit test driver` and `ctest --test-dir build -R 'project|bundle' --output-on-failure`.
Preserve [fixture paths](../tests/data/projects/) used by the driver tests.
