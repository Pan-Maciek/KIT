# Where to make a change

Run commands from the repository root after `cmake --build build --target kit kit_tests`.
Use [the pipeline](architecture.md) for context and [AGENTS.md](../AGENTS.md)
for full checks. Keep entries keyed to symbols rather than line numbers.

## Kit syntax and diagnostics

Start with [the lexer](../compiler/syntax/Lexer.k), [AST](../compiler/syntax/Ast.k)
and [parser](../compiler/syntax/Parser.k). The parser is split by construct:
[declarations](../compiler/syntax/ParserDecl.k), [classes](../compiler/syntax/ParserClass.k),
[statements](../compiler/syntax/ParserStmt.k), [expressions](../compiler/syntax/ParserExpr.k) and
[types](../compiler/syntax/ParserType.k), with the rest in `compiler/syntax/Parser*.k`.
Diagnostics use [Diag.k](../compiler/Diag.k).
Check [language semantics](language/language.md) and add successful and rejected
examples under [tests/compiler](../tests/compiler/). `build/kit_tests front_`
runs the source-language cases. Put new rejected-source (diagnostic) cases in
[tests/diagnostics](../tests/diagnostics/) as `assertRejects(source, message)`; run them with
`ctest --test-dir build -R '^diagnostics$'`.

## Operator functions

[SemaOperators](../compiler/sema/SemaOperators.k) has the allowed names (`checkOperatorDecl`)
and turns each use into a `MemberCallExpr` on an already checked receiver, which the AST node keeps
(`opCall`, `getCall`, `setCall`); `TempExpr` stands for an operand that lowering evaluates once.
A bare `CallExpr` keeps its resolution in `target: CallTarget?` (`CallDirect`, `CallBuiltin`,
closures, `CallOperator`) in [Ast.k](../compiler/syntax/Ast.k); lowering matches on that in
[LowerCalls.k](../compiler/lowering/LowerCalls.k).
Compound assignment is in [SemaAssign](../compiler/sema/SemaAssign.k) and
[LowerAssign](../compiler/lowering/LowerAssign.k). A new field holding a call needs a walk in
[Reachability.k](../compiler/lowering/Reachability.k), whose `walk(Expr)` and `walk(Stmt)` are exhaustive `when`s
with no `else`: a new Expr kind fails to compile until it is listed (leaf kinds get an explicit empty arm), and
`collectAssigned` in [SemaFlow.k](../compiler/sema/SemaFlow.k) is exhaustive the same way. Run `build/kit_tests front_operator`.

## Overloads and generics

[Checker.methodsNamed](../compiler/sema/Sema.k) delegates to
[MemberLookup.methodsNamed](../compiler/sema/SemaMembers.k), which collects methods.
[GenericCall.chooseOverload](../compiler/sema/GenericCall.k) checks visibility,
arguments and ambiguity; [OverloadResolution](../compiler/sema/OverloadResolution.k)
owns `applicable`, `fits` and signature formatting.
[GenericTypeInference](../compiler/sema/GenericTypeInference.k) matches type patterns;
[OverloadReturnCheck](../compiler/sema/OverloadReturnCheck.k) checks return shapes across declarations.
See [overloading](language/overloading.md), [module cases](../tests/compiler/modules.cpp)
and [generic runtime cases](../tests/integration/generics.cpp).
Run `build/kit_tests front_overload` and `build/kit test tests/data/overloading/Overloads.k`.

## Traits

Design: [traits and composition](design/traits-and-composition.md), stages 2A and 2B; stage 2E-1 removed classic
class inheritance (`open`/`abstract`/`sealed class`, `interface`, `super`) from the Kit frontend and lowering, and
stage 2E-2 removed class vtables, `call.virt`/`call.virt.try` and class `parent`/`overrides` from the IR, linker, runtime,
JIT, VM and verifier. An IR `interface` is the lowering of a trait; only it has `vdecls`, `link_dispatch` colors its slots
(`call.iface` is one indexed load), and `MethodTable::parent_off` remains only for closures and arrays. The opcode slots of
`call.virt`/`call.virt.try` stay as `retired.*` so image opcode numbers (and the bootstrap seed) do not move; the reader
rejects them, and a class with a parent, overrides or virtual declarations is `corrupt` (the verifier says so too:
[VerifyModule.k](../compiler/verify/VerifyModule.k)). Hand-written KIR/JIT tests use `interface` + `iface`/`implement` +
`call.iface`.
`trait` and `sealed trait` are parsed by `parseTrait` ([ParserClass.k](../compiler/syntax/ParserClass.k));
`protected` is a modifier ([ParserModifiers.k](../compiler/syntax/ParserModifiers.k)). A `val`/`var` trait parameter
(`trait T(val x: Int)`) is desugared by `parseTraitParams` into the plain parameter plus the stored field `val x: T = x`
(`addTraitParamField`). A property is desugared by
the parser into a `PropertyDecl` plus accessor methods `get$x` and `set$x` (`FunDecl.isAccessor`; those of a private
or protected trait field are `get$Trait$x`), so abstract and computed properties, default `get()`s, overrides and
dispatch are the machinery of methods. The `PropSym` of such a property has a `getter` and `setter`:
`PlaceLowering.emitFieldLoad` / `emitFieldStore` call them (`call.iface` for a trait's) instead of touching a field.
`Declarations.declareTraitParts` makes a trait's `T::$fields` (stores the initial values of its stored fields
through the setter slots) and `T::$init` (its `init` blocks), checked by `BodyChecker.checkTraitRole` and lowered
by `FnLowerer.lowerTraitRole`; the classes call them in `FnLowerer.lowerInitBody` with the arguments of
`ClassSym.traitArgs`. In [SemaInheritance.k](../compiler/sema/SemaInheritance.k) `synthesizeTraitMembers` gives a
class its own `PropSym` for each stored field of its traits (`fromTrait`) and the generated accessors
(`FunSym.accessorProp`, lowered by `lowerGeneratedAccessor`, kinds `traitGetter` and `traitSetter`) for a stored
property that implements a trait's abstract one. `final fun` of a trait has no slot (`emitMethodCall` calls it
directly); `protected` is checked by `NameChecker.checkFunAccess` / `checkPropAccess` and `chooseOverload`.
Run `build/kit_tests front_traits` ([tests/compiler/traits.cpp](../tests/compiler/traits.cpp)).

`by` (stage 2B): `: T by field` is `SuperTypeEntry.delegate` ([ParserClass.k](../compiler/syntax/ParserClass.k)
`parseSupertypes`), kept as `ClassSym.delegations`; `Inheritance.resolveDelegations` checks the field and fills
`ClassSym.delegatedVia` (the delegated trait and those it extends, which `isDelegated` tells to the field, parameter and
`init` code that skips them), and `synthesizeDelegates` adds a forwarder `FunSym` (`delegateProp`, `delegateTarget`) for
every slot of those traits that the class does not declare; `FnLowerer.lowerDelegateForward` emits its body (a slot call on
the field). `val x by D` is desugared by `parseDelegatedProperty` into the field `$x$delegate` and a computed property with
accessors calling `getValue()` and `setValue(v)`, so the stage-2A property machinery does the rest; a missing type is
`BodyChecker.ensureType` taking the getter's (and the `set(v)` parameter of a `var`, `ParamDecl.inferred`, its).
Run `build/kit_tests front_delegation` ([tests/compiler/delegation.cpp](../tests/compiler/delegation.cpp)).

Dispatch and layout (stage 2C): `color_selectors` ([link.cpp](../src/ir/link.cpp)) colors the interface slots,
`TypeTable::make_class` allocates `MethodTable::dispatch_ids` and `Vm::dispatch` fills it; `BodyCompiler::emit_call`
([calls.cpp](../src/jit/cpu/x64/calls.cpp)) reads it by `CallInfo::color`. `TypeTable::trait_prefix_fields` and
`compute_class_layout(..., leading)` put the stored fields of a class's first field-bearing trait first, and
`JitImpl::find_uniform_accessors` ([lifecycle.cpp](../src/jit/share/lifecycle.cpp)) lets `emit_uniform_accessor` compile
the accessors that all implementors store at one offset as field loads and stores. Bump `kCodeVersion` when generated code
or the offsets it reads change. Run `build/kit_tests trait_dispatch` ([tests/jit/trait_dispatch.cpp](../tests/jit/trait_dispatch.cpp)).

## Smart casts and nullability

Trace [flow facts](../compiler/sema/SemaFlow.k) into
[body checking](../compiler/sema/SemaBody.k). For runtime type identity, check
[type lowering](../compiler/lowering/LowerTypes.k) and [layout](../src/runtime/layout.cpp).
See [nullability](language/nullability.md). Run `build/kit_tests front_smart_casts`
and `build/kit_tests front_exact_nullability`.

## Lambdas and captures

Follow `parseLambda` ([ParserExpr.k](../compiler/syntax/ParserExpr.k)) → `checkLambda`
([SemaLambda.k](../compiler/sema/SemaLambda.k)) → [ClosureLowering.genLambda](../compiler/lowering/LowerClosure.k),
which `FnLowerer` in [Lower.k](../compiler/lowering/Lower.k) calls for each lambda expression.
[ProgramLowering](../compiler/lowering/ProgramLowering.k) names and emits the module's
cell class for captured mutable locals.
Test syntax and boxing with `build/kit_tests front_lambda`. For changes to capture
layout or execution also check [lambda runtime tests](../tests/language/LambdasTest.k) and
[closure integration tests](../tests/integration/closures.cpp).

## Error values

The model is in [the design](design/errors.md). Declarations are parsed by
`parseErrorDecl` ([ParserDecl.k](../compiler/syntax/ParserDecl.k)) and `parseErrorClass`
([ParserClass.k](../compiler/syntax/ParserClass.k)), fallible result types by `parseReturnType`
([ParserType.k](../compiler/syntax/ParserType.k)) and `try` forms by `parseTry`
([ParserExpr.k](../compiler/syntax/ParserExpr.k)). The root type is
[std/kit/core/Error.k](../std/kit/core/Error.k); an error set is a `ClassType` of it listing its members
([Types.k](../compiler/sema/Types.k)).
[ErrorChecker](../compiler/sema/SemaErrors.k) owns `try` / `catch`, returns on the error
channel, override compatibility and `!T`: checks against an inferred set are deferred
until every body is checked. [ErrorLowering](../compiler/lowering/LowerErrors.k) emits the
`.try` calls and the tests against errors. Run `build/kit_tests errors_`.

An error parameter (`error E`) is never a `ParamType`: a use of it is such a `ClassType` with
`E` in `errorParams`, so it erases to `Error` and has no IR type parameter
(`runtimeTypeArgs`, `irTypeParams`). Whatever stands in its place stays a set even when it is
one error or `{}` (`TypeContext.erasedUnion`), so that slots typed by `E` keep the IR type
`Error`; a value read from a one-error set is cast back to the class (`Expr.adaptFrom`).
A signature that mentions `E` stays fallible in the IR when `E` is `{}`: `canReturnError`
tells the lowering to trap on the error edge instead of needing a `try`. Function values
that differ only in the error channel get a forwarding closure
([LowerAdapt.k](../compiler/lowering/LowerAdapt.k)). Lambda error sets and `E` are inferred in
[GenericCall](../compiler/sema/GenericCall.k).

In `std`, the higher-order methods of [List](../std/kit/collection/List.k) take `(T) -> E!R`, in the interface
and in `ArrayList`'s overrides alike. [Result](../std/kit/collection/Result.k) is built with what the bootstrap
seed accepts: a `default` value may not be passed to a constructor, so `resultErr` defaults the
whole struct and writes the error, and its `equals` and `hashCode` never read a failure's value.
Run `build/kit_tests errors_std`.

## Exceptions

`throw` and `try { } catch (e: T) { }` ([language](language/language.md), [design](design/errors.md)):
parsed in [ParserExpr.k](../compiler/syntax/ParserExpr.k), checked in
[SemaExceptions.k](../compiler/sema/SemaExceptions.k) and lowered in
[LowerExceptions.k](../compiler/lowering/LowerExceptions.k) to `throw` and handler tables
([IR](internals/ir.md#exceptions), [JIT](internals/jit.md#exceptions)). The classes are in
[std/kit/core/Exception.k](../std/kit/core/Exception.k). The runtime makes those of faults by name and fills their
`message` and `stackTrace` itself, without running a constructor, so a fault class must not need
other state; a native says which one its failure is through `NativeContext::fault`. `try!` throws
in [LowerErrors.k](../compiler/lowering/LowerErrors.k). A handler table entry is `ExceptionHandler`
([ir.h](../src/ir/ir.h)), `IrHandler` ([IrModule.k](../compiler/ir/IrModule.k)) and `ImgHandler`
([ImageReader.k](../compiler/image/ImageReader.k)). The unwinder is
[exceptions.cpp](../src/jit/share/exceptions.cpp); exceptional edges are followed in
[analysis.cpp](../src/jit/share/analysis.cpp) and
[VerifyFunction.k](../compiler/verify/VerifyFunction.k). A pass that rewrites blocks or registers has to
rewrite the table too, or skip functions that have one (the [inliner](../src/jit/inliner.cpp) and
[SSA](../src/jit/ssa.cpp) skip them).
Run `build/kit_tests exceptions`, which covers the source forms, faults, the JIT and images, and
`ctest --test-dir build -R verifier`.

## Constructor functions and object literals

`constructor fun`s and `Person { name = n, age }` ([design](design/object-construction.md)). Parsing: the soft
keyword in [ParserModifiers](../compiler/syntax/ParserModifiers.k) (`DeclMods.isConstructor`, `@FieldOffset`);
[ParserClass](../compiler/syntax/ParserClass.k) sets `ClassDecl.hasConstructorFuns`, treats an init-less body field
as a `PropertyDecl.isLiteralField` and lifts a struct's body fields to `decl.params`; `Parser.ctorClass` makes
`C { ... }` an `ObjectLitExpr` inside a constructor function of `C` ([ParserExpr](../compiler/syntax/ParserExpr.k),
`parseObjectLit`), and `Box<Int>.of(..)` a `TypeRefExpr` (`typeArgsThenDotCall` in
[ParserLookahead](../compiler/syntax/ParserLookahead.k)). Declaration:
[Declarations.declareConstructorFun](../compiler/sema/SemaDecls.k) fills `ClassSym.ctorFuns` / `ctorFunsByName`
(such a class has no `ctor`: audit uses of `c.ctor`). Checking:
[ConstructorChecker](../compiler/sema/SemaConstructors.k) resolves `Foo(..)`, `Foo.of(..)`, `Box<Int>.of(..)`
(`resolveClassRef`, `chooseCtorFun`, hooked from `CallChecker.checkCall` and `MemberCallChecker.checkMemberCall`)
and checks literals, trait defaults and the `inline` field forms (`checkObjectLit`);
`BodyChecker.checkDefaults` types the fields' initializers without `this`. Lowering:
[ObjectLowering](../compiler/lowering/LowerObjects.k) (operands first, then `new`/`new.inline`, `field.store`s, the
inline fill, trait `init`s), `CallLowering.genStaticCall`, `Reachability` in [Reachability.k](../compiler/lowering/Reachability.k).
Tests: `build/kit_tests construction`.

## Inline array fields

`private inline val a = Array<T>(n)` (primitive `T`, also `ImmutableArray`) stores the elements in the object
itself ([design](design/inline-fields.md), [IR](internals/ir.md#inline-array-fields)). The modifier is parsed in
[ParserModifiers](../compiler/syntax/ParserModifiers.k) (`DeclMods.isInline`, `PropertyDecl.isInline`);
[Declarations.checkInlineClass](../compiler/sema/SemaDecls.k) checks the class shape and the property type,
[BodyChecker.checkInlineInit](../compiler/sema/SemaBody.k) the initializer (constructor parameters only: the
`BodyScopes.banThis` flag catches `this`), and `noteInlineRef`/`allowInlineRef` reject every use except
`.size`, `.lastIndex`, `[i]`, `for` and `.indices`. Lowering: `FnLowerer.lowerCtor` evaluates the length and
emits `new.inline`, `lowerInlineFill` runs the lambda, `FnLowerer.inlineOwner` makes the access sites
(LowerAccess, LowerAssign, LowerControlFlow) emit `field.array.*`. Image and verifier: the field flag byte in
[ClassSection](../compiler/image/ClassSection.k) and [ImageReader](../compiler/image/ImageReader.k),
[VerifyInstr](../compiler/verify/VerifyInstr.k), [VerifyModule](../compiler/verify/VerifyModule.k). Runtime:
`MethodTable::inline_len_off` and `object_size` ([object.h](../src/runtime/object.h)), `make_class`
([layout.cpp](../src/runtime/layout.cpp)), `Heap::alloc_inline`, the JIT's `emit_new_inline` and
parameterized array access ([heap.cpp](../src/jit/cpu/x64/heap.cpp)). Run `build/kit_tests inline_array`.

## Immortal classes

`class C immortal N [init F]`, `const.obj` and `const.entries` ([design](design/objects.md),
[IR](internals/ir.md#immortal-classes)). `ClassInfo::immortal_count` / `immortal_init` /
`immortal_init_index` ([ir.h](../src/ir/ir.h)) are resolved by `link_module` ([link.cpp](../src/ir/link.cpp))
and [Linker.k](../compiler/image/Linker.k); the Kit side is `IrClass.immortalCount` / `immortalInit`,
`IrConstObj` / `IrConstEntries` and `ImgClass`. `const.obj` has shape New and keeps its instance index in
`Instr::a` (`ImgInstr.a`), which is not a register: a pass that rewrites operands by shape leaves it alone.
The verifier rules are `verifyImmortalClass` ([VerifyModule.k](../compiler/verify/VerifyModule.k)),
`verifyImmortalOp` ([VerifyInstr.k](../compiler/verify/VerifyInstr.k)) and `checkReadonlyStore` /
`addReceiverTrack` ([VerifyFunction.k](../compiler/verify/VerifyFunction.k)).

`object`, `error object` and `enum class` are the source forms. Parsing is `ClassParser.parseObject`
([ParserClass.k](../compiler/syntax/ParserClass.k)). In sema `ClassSym.immortalCount` ([Types.k](../compiler/sema/Types.k))
says what is immortal; an object's name is a `NameExpr.objectRef` and an entry or `entries` a `MemberExpr.enumRef`;
`Declarations.addObjectMethods` synthesizes `toString` / `hashCode`, `checkEnumReady`
([SemaNameAccess.k](../compiler/sema/SemaNameAccess.k)) rejects entries that are not built yet, and `objectOf`
([SemaBranches.k](../compiler/sema/SemaBranches.k)) finds `when` object cases. Lowering:
[LowerImmortal.k](../compiler/lowering/LowerImmortal.k) (which classes need `__init`, and when fields stay writable),
`FnLowerer.runImmortalInit` / `genObject` / `genEnumRef` ([Lower.k](../compiler/lowering/Lower.k)); the `ctor` of such
a class is checked but never lowered as a function. Tree shaking (`Reachability` in
[Reachability.k](../compiler/lowering/Reachability.k)) marks the `ctor` with the class, which walks the initializer.
Run `build/kit_tests front_object front_enum`.

At run time ([JIT](internals/jit.md#immortal-instances), [memory](internals/memory.md)): `Vm::load_immortals`,
`immortal_entries`, `prepare_immortal` and `load_reachable` ([vm.cpp](../src/vm/vm.cpp));
`Heap::alloc_immortal_instances` ([heap.cpp](../src/runtime/heap.cpp)); `const_immortal` / `immortal_check`
([heap.cpp](../src/jit/cpu/x64/heap.cpp)), `singleton_target` ([branches.cpp](../src/jit/cpu/x64/branches.cpp)) and
the direct call in `emit_call` ([calls.cpp](../src/jit/cpu/x64/calls.cpp)); `h_immortal_init`
([runtime_helpers.cpp](../src/jit/share/runtime_helpers.cpp)); `immortal_receiver` / `abandon_inits`
([jit_internal.h](../src/jit/share/jit_internal.h); anything new that cuts frames must call the latter); purity and
identity folding in [ssa.cpp](../src/jit/ssa.cpp). Storage flattening (design §6) is not implemented.
Run `build/kit_tests immortal` (also with `KIT_GC_STRESS=1`; [tests/jit/immortal.cpp](../tests/jit/immortal.cpp))
and `ctest --test-dir build -R verifier`.

## Instructions and serialization

Check the [IR spec](internals/ir.md) and [opcode table](../src/ir/ops.def).
Check [verification](../compiler/verify) with its [cases](../tests/verify), [image loading](../src/image/image.cpp)
and [opcode dispatch](../src/jit/cpu/x64/dispatch.cpp). For source emission check the lowering split: `Lower.k` (dispatch and `FnLowerer`),
`LowerExpr.k`, `LowerBuiltins.k`, `LowerControlFlow.k`, `LowerClosure.k`, and the other
`Lower*.k` helpers, which emit through `FnEmitter.k`. Register types are `IrType`
([IrType.k](../compiler/ir/IrType.k)); `irTypeOf` in [LowerTypes.k](../compiler/lowering/LowerTypes.k)
caches on `SemType.irCache`, and `FnEmitter` keys its pools by `IrType` (predicates are methods
on the sealed type). Instruction opcodes are `IrOpInfo` ([IrInstr.k](../compiler/ir/IrInstr.k));
prefer the factories in [IrOps.k](../compiler/ir/IrOps.k) (`irOp`, `irStorageOp`, `irTryOp`,
`irConvertOp`) over mnemonic strings. Run `build/kit_tests opcode_spellings` and
`build/kit_tests roundtrip`, then exercise the operation in `tests/jit/`. Check
[image compatibility](internals/image.md) before changing serialized fields or opcode numbers.

Update the [register read rules](../src/jit/share/reads.h) for new operand shapes.
The inliner, liveness analysis and SSA share these rules.

For new terminators update [for_each_successor](../src/ir/successors.h) and
[VerifyFunction.k](../compiler/verify/VerifyFunction.k). Visit every edge, including repeated
targets. SSA deduplicates destinations separately. For edge-specific definitions such as
[fallible calls](internals/ir.md#error-values), check `edge_def` in
[analysis](../src/jit/share/analysis.h) and SSA lowering in [ssa.cpp](../src/jit/ssa.cpp).

Adding an opcode or spelling also changes the binary encoder's table: run
`python3 tools/gen_op_table.py` to rewrite `compiler/image/OpTable.k` (the
`op_table_generated` test fails otherwise), and `build/kit_tests image_optable`.

Changing the binary `.kimg` format requires updating the Kit writer in
[compiler/image](../compiler/image), the C++ reader in
[image.cpp](../src/image/image.cpp), the Kit reader and printer
([ImageReader.k](../compiler/image/ImageReader.k),
[ImagePrinter.k](../compiler/image/ImagePrinter.k)), and the image tests
(`build/kit_tests image_`, which includes `kit ir inspect` output).

## Source positions and stack traces

See [the IR spec](internals/ir.md#source-positions). The compiler sets `FnEmitter.loc` while
lowering ([Lower.k](../compiler/lowering/Lower.k)); every emitted instruction gets it. File names
come from `sourceDisplayName` ([ProgramSource.k](../compiler/sema/ProgramSource.k)).
[FunctionBuilder.k](../compiler/image/FunctionBuilder.k) turns spans into marks,
[SectionCommon.k](../compiler/image/SectionCommon.k) encodes them (also for the linker), and
[image.cpp](../src/image/image.cpp) and [ImageReader.k](../compiler/image/ImageReader.k) decode
them. A pass that rewrites blocks appends with `Block::append`
([inliner.cpp](../src/jit/inliner.cpp), [ssa.cpp](../src/jit/ssa.cpp)). Traces are printed by
`append_trace` in [lifecycle.cpp](../src/jit/share/lifecycle.cpp), from `Frame::pc`, which compiled
code leaves at the instruction calling out or faulting.
Run `build/kit_tests source_positions` and the `language` and `unified_cli` CTests.

## JIT optimization and garbage collection

The JIT is split into independently compiled files under
[src/jit](../src/jit/README.md):

- [share/](../src/jit/share/) — portable code. Start with
  [lifecycle.cpp](../src/jit/share/lifecycle.cpp) for tiering, installation and deoptimization,
  [runtime_helpers.cpp](../src/jit/share/runtime_helpers.cpp) for VM calls, and
  [analysis.cpp](../src/jit/share/analysis.cpp) for data flow (liveness, loop headers) and body analysis.
  Private state is in [jit_internal.h](../src/jit/share/jit_internal.h).
- [cpu/x64/](../src/jit/cpu/x64/) — x86-64 emission. Shared emitter state is in
  [body_compiler.h](../src/jit/cpu/x64/body_compiler.h), and register conventions in
  [abi_x64.h](../src/jit/cpu/x64/abi_x64.h). Follow `BodyCompiler::emit` in
  [dispatch.cpp](../src/jit/cpu/x64/dispatch.cpp) to the relevant implementation:
  - [arithmetic.cpp](../src/jit/cpu/x64/arithmetic.cpp) and [branches.cpp](../src/jit/cpu/x64/branches.cpp) — numeric operations, comparisons and control flow.
  - [registers.cpp](../src/jit/cpu/x64/registers.cpp) — register caching and loop pinning.
  - [frames.cpp](../src/jit/cpu/x64/frames.cpp) and [calls.cpp](../src/jit/cpu/x64/calls.cpp) — frame setup, profiling, deoptimization and call conventions.
  - [heap.cpp](../src/jit/cpu/x64/heap.cpp) and [wide.cpp](../src/jit/cpu/x64/wide.cpp) — allocations, field and array access, structs and byrefs.
- [os/](../src/jit/os/) — operating-system services (`posix/`, `linux/`, `macos/`).
- [os_cpu/](../src/jit/os_cpu/) — code that depends on both OS and CPU, such as the
  System V x64 stubs in `sysv_x64/`, and `linux_x64/` and `macos_x64/`.

[cmake/jit_platform.cmake](../cmake/jit_platform.cmake) selects only the sources for the
configured `(os, arch)` target. Each file is its own translation unit, so a change to
one emitter should recompile only that file.

When extending loop-invariant code motion in [ssa.cpp](../src/jit/ssa.cpp), update both
`hoist_invariants` and `restore_invariants`. An OSR entry skips the preheader and must
reconstruct its results before the frame changes. Test both entry paths with
`build/kit_tests jit_ssa_loop_invariants`.
Run `build/kit_tests jit_tier_up` or pick a case in [tests/jit](../tests/jit/).
For allocations and roots check [heap](../src/runtime/heap.cpp), [memory rules](internals/memory.md)
and `tests/runtime/`. Repeat the relevant test with `KIT_GC_STRESS=1`.

## Project builds and linking

For manifests and bundles start in [driver/src](../driver/src/).
For module plans see [ProjectBuild.k](../compiler/entry/ProjectBuild.k);
for visibility and module lines see [DeclarationMetadata.k](../compiler/lowering/DeclarationMetadata.k).
Native runtime linking lives in `link_module` in [link.cpp](../src/ir/link.cpp), while
build-time module linking lives in [Linker.k](../compiler/image/Linker.k).
For standalone executables, [TreeShake.k](../compiler/image/TreeShake.k) prunes functions,
lazy globals and trait slots before precompilation. When adding a function reference to image metadata or a new kind of
call, update its reachability walk and the regression in [unified_cli.cmake](../tests/unified_cli.cmake).
Run `build/kit test driver` and `ctest --test-dir build -R 'project|bundle' --output-on-failure`.
Preserve [fixture paths](../tests/data/projects/) used by the driver tests.

For project C archives, [Manifest.k](../driver/src/Manifest.k) resolves the ordered paths.
[NativeBindings.k](../compiler/cli/NativeBindings.k) emits C prototypes and the symbol table
from the linked image. The verifier and emitter share [CAbi.k](../compiler/ir/CAbi.k).
Keep the signature codes in sync with [bindings.h](../src/native/bindings.h). Exercise each new
code in [native_project.sh](../tests/native_project.sh) so the runtime checks the emitted signature.
[NativeLink.k](../compiler/cli/NativeLink.k) invokes the bundled or host toolchain with the artifacts
staged by CMake’s `kit_link_files` target. Edit the ordered `link.inputs` manifest in
[stage-llvm.sh](../tools/stage-llvm.sh) to change the sysroot files staged and passed to LLD.
The CLI inserts project objects and archives at `@project`. The linked child resumes from a `.kimg` and a private
JSON request. Update both the sender and `resumeNative` in [Commands.k](../compiler/cli/Commands.k)
when adding run/build/test options that affect execution. Never reload project sources in the child.
Run `ctest --test-dir build -R c_interop`.

## Developer tooling (fmt, lsp, doc, query, refactor)

Design: [developer tooling](design/tooling.md).

- **Add or change a `kit` subcommand.** The command line is a `kit.console` tree built by `buildKitApp()` in
  [Main.k](../compiler/entry/Main.k) from standalone command values: `Command("x", "...").args(...).action { m -> ... }`
  (a group is `Command("g", "...").subcommand(child)...`). Declare each command as a public top-level `val`
  (`xCmd`; not named like its body function) in [RegisterCore.k](../compiler/cli/RegisterCore.k),
  [RegisterQuery.k](../compiler/cli/RegisterQuery.k) or [RegisterTools.k](../compiler/cli/RegisterTools.k), with its
  arguments (`flag`, `option`, `positional`) as private top-level vals of that file (or a small function returning a
  `Command` when it needs locals), and list the value in `buildKitApp()` in the order `kit --help` should show. Top-level
  initialisation is lazy per file and a cycle is a runtime error, so command vals use argument vals and body functions
  only, and the direction stays Main.k -> Register*.k -> bodies. Put the body in a function that takes the parsed
  values (Commands.k, QueryCommand.k, ...). Help, `--version`, `--color`,
  usage errors and did-you-mean come from the library, so there is no hand-written usage text; add an `.example(...)`
  instead. A value parser with its own error uses `InvalidValue(text, expected)`. `kit compile ...` and
  `kit FILE.k` bypass the tree (`runCompileCommand`). Shell completion (`kit completions bash|zsh|fish`, the
  hidden `kit __complete -- WORDS...`) is generated from the same tree by `.completions()` in `buildKitApp()`, so a
  new command is completed with no extra code; give each argument the right value hint: `.hint(ValueHint.File)` (or
  `Dir`) for paths, `.choices(arrayOf(...))` for a fixed set (a `choiceValue(names, values)` parser exposes its names
  by itself), `.complete { prefix -> ArrayList<String> }` for values only the program can list (runs through
  `kit __complete`, so keep it fast), and nothing for free text. The generators are
  [Completion.k](../std/kit/console/Completion.k) (model and `completeWords`), `CompletionBash.k`,
  `CompletionZsh.k` and `CompletionFish.k`.
- **Positions and trivia.** `SourceText`, `Span` and `TextSlice` are in [Diag.k](../compiler/Diag.k).
  [Lexer.k](../compiler/syntax/Lexer.k) collects comments and blank lines (`Trivia`, `LexResult`) only when asked.
  The tools' JSON is [std/kit/json/Json.k](../std/kit/json/Json.k); standard input, flushing and the working directory are natives in
  [natives.cpp](../src/vm/natives.cpp) declared in [std/kit/io/IO.k](../std/kit/io/IO.k).
- **Formatter.** `kit fmt` and `--fix`: the printer is in [compiler/fmt](../compiler/fmt/), the command in
  [FmtCommand.k](../compiler/cli/FmtCommand.k).
- **Semantic snapshot, fixes and refactoring.** [compiler/analysis](../compiler/analysis/): `AnalysisIndex`,
  `AnalysisBuilder`, `AnalysisQueries`, `AnalysisNavigation` (highlights, folds, call hierarchy; its caller helpers also
  back `kit query callers`), `Completion`, `Rename`, `CodeActions` and `DocComment`. The checker records
  into it only when `Checker.analysis` ([Sema.k](../compiler/sema/Sema.k)) is set, so compiling does not pay for it.
  Editor features and CLI commands should answer from this index rather than walk the AST again.
- **Language server.** `kit lsp`: `Server`, `HandlersV2`, `Workspace`, `Transport` and `Uri` in
  [compiler/lsp](../compiler/lsp/), started by [LspCommand.k](../compiler/cli/LspCommand.k). A new request is
  advertised in `lspInitialize` (`Server.k`) and dispatched in `request` (`Server.k`) or `lspRequestV2` (`HandlersV2.k`).
  `tools/lsp_bench.py` times edits, saves and bursts against a real `kit lsp`. Completion callables and
  auto-import edits are built in `Completion.k` (`CompletionCandidate.callParams`/`importEdit`) and turned
  into snippets in `lspCompletion`; parameter-name hints come from `callArgs` in `AnalysisFile`
  (recorded by `AnalysisBuilder.arguments`, resolved in `analysisHints`); type hierarchy is in
  `AnalysisNavigation.k`.
- **Documentation and semantic CLI.** `kit doc` is [DocCommand.k](../compiler/cli/DocCommand.k) and the semantic
  search and edit commands [QueryCommand.k](../compiler/cli/QueryCommand.k), both in [compiler/cli](../compiler/cli/); usage text and the shared
  subcommands are in [Commands.k](../compiler/cli/Commands.k). `kit query diagnostics` prints errors and the analysis
  warnings (redundant `!!`/casts/safe calls, unused imports and variables) with codes and locations, without editing;
  the warnings come from `AnalysisBuilder` and `CodeActions` in [compiler/analysis](../compiler/analysis/).
  A `// kit:ignore-diagnostics` comment among a file's leading blank/`//` lines (fixtures that are broken on
  purpose, benchmarks) makes `kit query diagnostics` skip that file and `kit fmt --fix` apply no semantic fixes to
  it (`semanticIgnoresDiagnostics` / `textIgnoresDiagnostics` in `QueryCommand.k`); it does not affect `kit check`
  or the LSP.
- **TODOs.** `TODO()` / `TODO(reason)` are plain std functions in [Panic.k](../std/kit/core/Panic.k) returning
  `Nothing`. `kit todos` (`runTodos`, `todosOutcome` in [QueryCommand.k](../compiler/cli/QueryCommand.k)) lists the
  references of those definitions from the `AnalysisIndex` (resolution, not text), plus `TODO: text` entries of the
  lexer's comment trivia (`todoCommentSites`; string literals never match). Test:
  `toolingCheckTodos` in [DocQueryTest.k](../tests/tooling/DocQueryTest.k).
- **Editors.** [editors/vscode](../editors/vscode/README.md) and [editors/zed](../editors/zed/README.md). VS Code
  depends on the output of `kit test --list --json` and `kit test --json`, on the CodeLens commands `kit.runFile`
  and `kit.runTest` with arguments `[uri, name]` (`lspCodeLenses`), and on `file:line:col: error: message` lines
  (`$kit`); change them together.

Run `ctest --test-dir build -R '^(tooling|unified_cli)$'` for [Kit tooling tests](../tests/tooling) and CLI integration.
The LSP protocol tests use [fixture projects](../tests/data/lsp) for workspace discovery and apply editor changes in memory.
The `verifier` test compiles
`compiler/` without `entry/`, `cli/` and `lsp/` (`KIT_VERIFY_SOURCES` in [CMakeLists.txt](../CMakeLists.txt)), so
code in `analysis/`, `fmt/` and `sema/` (including [ProgramSource.k](../compiler/sema/ProgramSource.k))
must not depend on those directories or on `driver/`.
Source display names live in `ProgramSource.k` (`sourceDisplayName`).

## Change the standard library

Place a source under the path matching its package. For example, `kit.collection`
lives in [std/kit/collection](../std/kit/collection). The library is still one
module. Import each package explicitly. The test library lives in `std/test/`.

[The CMake helper](../cmake/stdlib.cmake) and [bootstrap script](../tools/kitc-gen.sh)
discover sources recursively and preserve each relative path in the executable.
There is no source list to update. Keep the two paths in sync so the compiler
sees the same source order when it rebuilds itself. Add API tests in
[tests/kit](../tests/kit) and run `ctest --test-dir build -R 'kit_std_|self_host_bootstrap|unified_cli'`.

`List.map`/`filter` return `List`, `List` has defaults over `size`/`get`, `MutableList` adds
`addAll`/`remove`/`pop`, `Deque`/`MutableDeque`/`ArrayDeque` add O(1) end operations,
`PriorityQueue` is a comparator-ordered binary heap, and `Map`/`Set` expose
`forEach`/`any`/`all`/`none` (plus `MapEntry`, `entries`, `containsValue`, `MutableMap.getOrPut`
and `hashSetOf`). `String` has `trim`, `split` and `splitWhitespace`; `kit.core` has numeric
`min`/`max` and bit counts on `Int`/`Long` (delegated by `UInt`/`ULong`). Bit counts and
`Double` bit conversions use bundled C functions in [bundled.c](../src/native/bundled.c).
Legacy bootstrap handlers in `src/vm/natives.cpp` call the same functions.
`kit.console` (`std/kit/console/`: `Term.k` natives, `Style.k`, `ColorPolicy.k`, `Stream.k`,
and the command-line layer `Arg.k`, `Matches.k`, `Command.k`, `Values.k`, `Suggest.k`, `Parse.k`,
`Help.k`, `Run.k`, `Completion.k` and its three generators `CompletionBash.k`, `CompletionZsh.k`,
`CompletionFish.k`) follows [the console design](design/console.md); `Style`/`ColorPolicy` are pure
and must not depend on `Stream.k`, whose `out`/`err` top-level vals read the environment lazily.
Keep file dependencies one-directional (top-level initialisation is lazy per file and a cycle is a
runtime error): the model (`Arg`, `Matches`, `Command`) knows nothing of `Parse`, `Help` or `Run`
at initialisation, and the argument id counter lives alone in `ArgIds.k`. JSON array/object internals are encapsulated behind read-only
`items`/`entries` views. Std API declarations use `///` doc comments.

## Change the IR or image layout

Keep the typed model in [compiler/ir](../compiler/ir). Add instruction shapes in
[IrInstr.k](../compiler/ir/IrInstr.k) and update the [binary encoder](../compiler/image/InstrEncoder.k).
Keep conversions from checked types in [LowerTypes.k](../compiler/lowering/LowerTypes.k)
and source tree shaking in [Reachability.k](../compiler/lowering/Reachability.k).
The checker and lowering share [interface method resolution](../compiler/sema/InterfaceMethods.k).

For layout changes, update the [format](internals/image.md), Kit writer and
[reader](../compiler/image/ImageReader.k), and [native loader](../src/image/image.cpp)
together. Keep version 1 reserved for the stable format. Regenerate the seed with a compiler
that can read the previous seed and emit the new layout before removing any
temporary migration code. Run `build/kit_tests image_` and the
`self_host_bootstrap` test.
