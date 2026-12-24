# Where to make a change

Run commands from the repository root after `make debug` (or
`tools/build.sh debug --target kit_tests` for a focused build). Use
[the pipeline](architecture.md) for context and [AGENTS.md](../AGENTS.md)
for full checks. Keep entries keyed to symbols rather than line numbers.

## Numeric enums and ordering

`ClassParser.parseNumericEnum` reads tags and methods. `NumericEnums.declare` checks signed
and unsigned domains and builds the IR name used by `checkEnumBackings` in the linker.
Keep `numericPattern` in sync with `BranchChecker` coverage and `LowerBuiltins.kit` cast checks.
For layout changes check `SemaStructLayout.kit`, packed construction, array initialization,
`asRef`, `VerifyModule.kit` and `src/image/image.cpp`. Exercise `NumericEnumsTest.kit`,
`NumericEnumsDiagnosticsTest.kit` and the `project_numeric_enums` CTest.

Change the comparison contract in `std/kit/core/Ordering.kit`, `SemaOperators.kit` and
`comparisonValue` in `LowerBuiltins.kit`. Both binary and chained comparisons use it.
Exercise `OperatorsTest.kit` and `StdApiTest.kit` for generic dispatch and stable sorting.

## Kit syntax and diagnostics

Start with [the lexer](../compiler/frontend/syntax/Lexer.kit), [AST](../compiler/frontend/syntax/Ast.kit)
and [parser](../compiler/frontend/syntax/Parser.kit). The parser is split by construct:
[declarations](../compiler/frontend/syntax/ParserDecl.kit), [classes](../compiler/frontend/syntax/ParserClass.kit),
[statements](../compiler/frontend/syntax/ParserStmt.kit), [expressions](../compiler/frontend/syntax/ParserExpr.kit) and
[types](../compiler/frontend/syntax/ParserType.kit), with the rest in `compiler/frontend/syntax/Parser*.kit`.
Operator spellings, precedence levels and overload names live on `UnaryOp`/`BinaryOp` in
[Ast.kit](../compiler/frontend/syntax/Ast.kit); the parser and formatter share them.
A new expression or statement kind lists its children in [AstWalk.kit](../compiler/frontend/syntax/AstWalk.kit)
(the typed tree's in [TypedWalk.kit](../compiler/frontend/typed/TypedWalk.kit)).
Diagnostics use [Diag.kit](../compiler/common/Diag.kit).
Check [language semantics](language/reference.md) and add successful and rejected
examples under [tests/compiler](../tests/compiler/). `build/kit_tests front_`
runs the source-language cases. Put new rejected-source (diagnostic) cases in
[tests/diagnostics](../tests/diagnostics/) as `assertRejects(source, message)`; run them with
`ctest --test-dir build -R '^diagnostics'`.

## Context parameters

The parser puts `context(...)` entries first in `FunDecl.params` and counts them (`contextCount`,
also on `FunSym`), so bodies and lowering treat them as ordinary parameters.
[ProviderResolver](../compiler/frontend/sema/SemaProviders.kit) finds `using` locals and properties and fills
`contextArgs` on the call, which lowering reads through `allArgs()`. `Overload` separates context
types for ranking. Identity: `SemaMembers.sigKey` in source, `IrSignature.context` and the
`contextParams` masks in KIR and images, mirrored by `signature_suffix` in
[type.cpp](../src/ir/type.cpp). Tests: `tests/language/ContextParamsTest.kit` and
`tests/diagnostics/ContextParamsDiagnosticsTest.kit`.

## Checking bodies and expressions

[BodyChecker](../compiler/frontend/sema/SemaBody.kit) enters a fresh [FnState](../compiler/frontend/sema/SemaFlow.kit)
for each independent body or initializer, including those checked on demand during inference.
`leaveContext` reports pending inline array uses and restores the caller's semantic and function state.
Use `FnState.nested` for lexical checks such as a lambda inside an enum entry argument.
They share pending inline uses and inherit the active enum entry.

Keep rules for a single expression in `ExprMode`. For example, `checkDoubleOperand` permits
an integer literal where an operand expects a Double, and `checkHandledCall` lets the caller
handle a fallible call. A package-qualified call keeps that decision when rewritten.
Its arguments are checked independently.

`CallChecker.checkResolvedCall` and `checkResolvedFuncCall` finish a call after its target is
selected: they check or reuse arguments, propagate mutation, infer the return type, and apply
`Error`, `Nothing` and safe-call result rules. Callers keep target selection and AST bookkeeping.
`MemberCallChecker.checkMemberCall` checks a value receiver before a single safe-call facts
boundary around resolution and argument evaluation: facts from a safe call's arguments are
intersected with the facts before them on every exit, and no snapshot is taken for ordinary or
argument-less calls. Leaf syntax checks live in their owning expression or statement checker
(templates and tuples in `ExprChecker`, lambdas and destructuring in `StmtChecker`, exceptions
and `when` flow in `BranchChecker`), and `BranchChecker` keeps no per-check state.

## Operator functions

[SemaOperators](../compiler/frontend/sema/SemaOperators.kit) has the allowed names (`checkOperatorDecl`)
and turns each use into a `MemberCallExpr` on an already checked receiver, which the checker keeps
in its note of the syntax node; `TempExpr` stands for an operand that lowering evaluates once.
A bare `CallExpr` resolves to a `CallTarget` (`CallDirect`, `CallBuiltin`,
closures, `CallOperator`) in [Notes.kit](../compiler/frontend/sema/Notes.kit). Lowering does not read the syntax tree:
[LowerTyped.kit](../compiler/frontend/lowering/LowerTyped.kit) dispatches the typed nodes
([design](design/typed-tree.md)). The syntax tree is not written to after parsing: what the checker finds about a
node is in `prog.notes` ([Notes.kit](../compiler/frontend/sema/Notes.kit)), by node id (`notes.of(e)` for any expression,
`notes.name(e)`, `notes.call(e)`, ... for one kind). Read a class's members and constructor parameters through
`notes.klass(decl)`, which includes those the compiler adds. Each checker class builds the nodes of the
constructs it resolves (`typedName`, `typedCall`, ...; `BodyChecker.typedOf` dispatches and applies conversions).
Build only when `checker.building`, at the end of the check, when every operand has been checked and converted. A
later change to a checked expression (a different type, say) has to drop its node.
A `MemberCallExpr` holds one `MemberCallTarget`. Resolve it in
[SemaMemberCalls](../compiler/frontend/sema/SemaMemberCalls.kit) before checking arguments so tools can
navigate a known method even when an argument is invalid. A type receiver has no runtime value.
`MemberTypeOnly` covers inline array copies and failed static resolution. An unchecked call or a
call that stops at a `Nothing` operand can have no target. For a new target, check error propagation,
`typedMemberCall` in [SemaMemberCalls](../compiler/frontend/sema/SemaMemberCalls.kit), [LowerAccess](../compiler/frontend/lowering/LowerAccess.kit),
[Reachability](../compiler/frontend/lowering/Reachability.kit) and [AnalysisBuilder](../compiler/tooling/analysis/AnalysisBuilder.kit).
Reachability walks the typed tree. Analysis indexes the original receiver and arguments once.
Analysis reads nothing the checker annotates on an expression: wherever the checker sets a name's
symbol, a call's target or a literal's class, it also reports it to `checker.analysis`
([AnalysisCollector](../compiler/frontend/sema/AnalysisCollector.kit)). Without that, hover, navigation
and rename do not see the use.

Compound assignment is in [SemaAssign](../compiler/frontend/sema/SemaAssign.kit) and
[LowerAssign](../compiler/frontend/lowering/LowerAssign.kit). A new field of a typed node holding a call needs a walk in
[Reachability.kit](../compiler/frontend/lowering/Reachability.kit). List new node kinds there, and new expression kinds in
`collectAssigned` in [SemaFlow.kit](../compiler/frontend/sema/SemaFlow.kit), including leaves.
Kit checks exhaustiveness for `when` expressions that produce a value. A statement can omit cases.
Run `build/kit_tests front_operator` and the language and tooling suites.

## Packed structs

[StructLayout](../compiler/frontend/sema/SemaStructLayout.kit) resolves scalar widths and
[computePackedLayout](../compiler/frontend/sema/PackedLayout.kit) maps fields to byte segments.
`ConstructorChecker.checkPackedCall` records argument and default order on the call.
[PackedLowering](../compiler/frontend/lowering/LowerPacked.kit) consumes that order and the
same segments for construction and field accesses. Route reads and writes through
`PlaceLowering` so compound assignments evaluate their receiver once.
[StructLowering](../compiler/frontend/lowering/StructLowering.kit) emits physical fields,
layout metadata and padding-aware equality and hashing. Run
`build/kit test tests/language/PackedStructTest.kit` and `build/kit_tests image_packed`.

## Overloads and generics

[SemaContext](../compiler/frontend/sema/SemaContext.kit) owns the active type environment,
diagnostic suppression and instantiation depth. Pair each entry with `leave(saved)`.
A nested body check enables diagnostics while it runs and restores the caller's
state on return. Use `Checker.error` or pass `ErrorReporter` to a helper that only
reports errors. Alias cycles and excessive instantiation depth deliberately go
directly to `Diagnostics` so they remain visible during suppressed checks.

[MemberLookup.methodsNamed](../compiler/frontend/sema/SemaMembers.kit) collects methods.
[GenericCall.chooseOverload](../compiler/frontend/sema/GenericCall.kit) checks visibility,
arguments and ambiguity; [OverloadResolution](../compiler/frontend/sema/OverloadResolution.kit)
owns `applicable`, `fits` and signature formatting.
[TypeMatcher](../compiler/frontend/sema/TypeMatcher.kit) walks pairs of resolved `SemType` values
for signature equality, overload selection and type-test inference. Add new type shapes there
and check sealed `when` exhaustiveness as well as positive matches.
[TypeSearch](../compiler/frontend/sema/TypeSearch.kit) searches one resolved signature at a time.
Both searches descend into arrays and function parameters and returns. Only the type
parameter search follows generic arguments and inspects error parameters.
[GenericTypeInference](../compiler/frontend/sema/GenericTypeInference.kit) matches syntax against resolved types.
`TypeResolution.resolveExplicitTypeArgs` checks and resolves explicit type arguments for type syntax
and supertypes. [OverloadReturnCheck](../compiler/frontend/sema/OverloadReturnCheck.kit) checks return shapes
across declarations.
See [overloading](language/overloading.md), [module cases](../tests/compiler/modules.cpp)
and [generic runtime cases](../tests/integration/generics.cpp).
Run `build/kit_tests front_overload` and `build/kit test tests/data/overloading/Overloads.kit`.

## Traits

Design and rationale: [traits and composition](design/traits-and-composition.md). Traits are the only way to share
behavior; classes have no inheritance. An IR `interface` is the lowering of a trait. Only it has `vdecls`, and
`link_dispatch` colors its slots (`call.iface` is one indexed load). `MethodTable::supertype_off` serves closures
and arrays only. An image cannot express a superclass or an override, and the verifier rejects a class that declares
virtual methods ([VerifyModule.kit](../compiler/image/verify/VerifyModule.kit)). Hand-written KIR/JIT tests use `interface` +
`iface`/`implement` + `call.iface`.
`trait` and `sealed trait` are parsed by `parseTrait` ([ParserClass.kit](../compiler/frontend/syntax/ParserClass.kit));
`protected` is a modifier ([ParserModifiers.kit](../compiler/frontend/syntax/ParserModifiers.kit)). A trait has no state:
`parseTrait` rejects parameters, `parseSupertypes` arguments, and `parseMember` a field initializer or `lateinit`.
A property is desugared by
the parser into a `PropertyDecl` plus accessor methods `get$x` and `set$x` (`FunDecl.isAccessor`; those of a private
or protected trait property are `get$Trait$x`), so abstract and computed properties, default `get()`s, overrides and
dispatch are the machinery of methods. The `PropSym` of such a property has a `getter` and `setter`:
`PlaceLowering.emitFieldLoad` / `emitFieldStore` call them (`call.iface` for a trait's) instead of touching a field.
In [SemaInheritance.kit](../compiler/frontend/sema/SemaInheritance.kit)
`synthesizeTraitMembers` gives a class the generated accessors (`FunSym.accessorProp`, lowered by
`lowerGeneratedAccessor`, kinds `traitGetter` and `traitSetter`) for a stored property that implements a trait's
abstract one, and its own `PropSym` (`fromTrait`) for `Exception`'s `cause` and `stackTrace`, the only fields a
trait brings (`PropSym.providedInit`).
`final fun` of a trait has no slot (`emitMethodCall` calls it
directly); `protected` is checked by `NameChecker.checkFunAccess` / `checkPropAccess` and `chooseOverload`.
Run `build/kit_tests front_traits` ([tests/compiler/traits.cpp](../tests/compiler/traits.cpp)).

`by`: `: T by field` is `SuperTypeEntry.delegate` ([ParserClass.kit](../compiler/frontend/syntax/ParserClass.kit)
`parseSupertypes`), kept as `ClassSym.delegations`; `Inheritance.resolveDelegations` checks the field and fills
`ClassSym.delegatedVia` (the delegated trait and those it extends, which `isDelegated` tells to the field and
parameter code that skips them), and `synthesizeDelegates` adds a forwarder `FunSym` (`delegateProp`, `delegateTarget`) for
every slot of those traits that the class does not declare; `FnLowerer.lowerDelegateForward` emits its body (a slot call on
the field). `val x by D` is desugared by `parseDelegatedProperty` into the field `$x$delegate` and a computed property with
accessors calling `getValue()` and `setValue(v)`, so the stage-2A property machinery does the rest; a missing type is
`BodyChecker.ensureType` taking the getter's (and the `set(v)` parameter of a `var`, `ParamDecl.inferred`, its).
Run `build/kit_tests front_delegation` ([tests/compiler/delegation.cpp](../tests/compiler/delegation.cpp)).

Dispatch and layout: `color_selectors` ([link.cpp](../src/ir/link.cpp)) colors the interface slots,
`TypeTable::make_class` allocates `MethodTable::dispatch_ids` and `Vm::dispatch` fills it; `BodyCompiler::emit_call`
([calls.cpp](../src/jit/cpu/x64/calls.cpp)) reads it by `CallInfo::color`. `TypeTable::trait_fields` and
`compute_class_layout(..., leading)` put the fields behind the properties of a class's one trait first, in slot order, and
`JitImpl::find_uniform_accessors` ([lifecycle.cpp](../src/jit/share/lifecycle.cpp)) lets `emit_uniform_accessor` compile
the accessors that all implementors store at one offset as field loads and stores. Bump `kCodeVersion` when generated code
or the offsets it reads change. Run `build/kit_tests trait_dispatch` ([tests/jit/trait_dispatch.cpp](../tests/jit/trait_dispatch.cpp)).

## Smart casts and nullability

Trace [flow facts](../compiler/frontend/sema/SemaFlow.kit) into
[body checking](../compiler/frontend/sema/SemaBody.kit). For runtime type identity, check
[type lowering](../compiler/frontend/lowering/LowerTypes.kit) and [layout](../src/runtime/layout.cpp).
See [nullability](language/nullability.md). Run `build/kit_tests front_smart_casts`
and `build/kit_tests front_exact_nullability`.

## Lambdas and captures

Follow `parseLambda` ([ParserExpr.kit](../compiler/frontend/syntax/ParserExpr.kit)) → `StmtChecker.checkLambda`
([SemaStmt.kit](../compiler/frontend/sema/SemaStmt.kit)) → [ClosureLowering.genLambda](../compiler/frontend/lowering/LowerClosure.kit),
which `FnLowerer` in [Lower.kit](../compiler/frontend/lowering/Lower.kit) calls for each lambda expression.
[ProgramLowering](../compiler/frontend/lowering/ProgramLowering.kit) names and emits the module's
cell class for captured mutable locals.
Test syntax and boxing with `build/kit_tests front_lambda`. For changes to capture
layout or execution also check [lambda runtime tests](../tests/language/LambdasTest.kit) and
[closure integration tests](../tests/integration/closures.cpp).

## Error values

The model is in [the design](design/errors.md). Declarations are parsed by
`parseErrorDecl` ([ParserDecl.kit](../compiler/frontend/syntax/ParserDecl.kit)) and `parseErrorClass`
([ParserClass.kit](../compiler/frontend/syntax/ParserClass.kit)), fallible result types by `parseReturnType`
([ParserType.kit](../compiler/frontend/syntax/ParserType.kit)) and `try` forms by `parseTry`
([ParserExpr.kit](../compiler/frontend/syntax/ParserExpr.kit)). The root type is
[std/kit/core/Error.kit](../std/kit/core/Error.kit); an error set is a `ClassType` of it listing its members
([Types.kit](../compiler/frontend/sema/Types.kit)). [TypeContext](../compiler/frontend/sema/TypeContext.kit)
interns the sets and substitutes error parameters. [ErrorSets](../compiler/frontend/sema/ErrorSets.kit)
tracks function errors and computes the set at a call.
[ErrorChecker](../compiler/frontend/sema/SemaErrors.kit) owns `try` / `catch`, returns on the error
channel, override compatibility and `!T`: checks against an inferred set are deferred
until every body is checked. [ErrorLowering](../compiler/frontend/lowering/LowerErrors.kit) emits the
`.try` calls and the tests against errors. Run `build/kit_tests errors_`.

An error parameter (`error E`) is never a `ParamType`: a use of it is such a `ClassType` with
`E` in `errorParams`, so it erases to `Error` and has no IR type parameter
(`runtimeTypeArgs`, `irTypeParams`). Whatever stands in its place stays a set even when it is
one error or `{}` (`TypeContext.erasedUnion`), so that slots typed by `E` keep the IR type
`Error`; a value read from a one-error set is cast back to the class (`Expr.adaptFrom`).
A signature that mentions `E` stays fallible in the IR when `E` is `{}`: `canReturnError`
tells the lowering to trap on the error edge instead of needing a `try`. Function values
that differ only in the error channel get a forwarding closure
([LowerAdapt.kit](../compiler/frontend/lowering/LowerAdapt.kit)). Lambda error sets and `E` are inferred in
[GenericCall](../compiler/frontend/sema/GenericCall.kit).

In `std`, the higher-order methods of [List](../std/kit/collection/List.kit) take `(T) -> E!R`, in the interface
and in `ArrayList`'s overrides alike. [Result](../std/kit/collection/Result.kit) is built with what the bootstrap
seed accepts: a `default` value may not be passed to a constructor, so `resultErr` defaults the
whole struct and writes the error, and its `equals` and `hashCode` never read a failure's value.
Run `build/kit_tests errors_std`.

## Exceptions

`throw` and `try { } catch (e: T) { }` ([reference](language/reference.md), [design](design/errors.md)):
parsed in [ParserExpr.kit](../compiler/frontend/syntax/ParserExpr.kit), checked by
`BranchChecker.checkThrow` / `checkTryBlock` in [SemaBranches.kit](../compiler/frontend/sema/SemaBranches.kit) and lowered in
[LowerExceptions.kit](../compiler/frontend/lowering/LowerExceptions.kit) to `throw` and handler tables
([IR](internals/ir.md#exceptions), [JIT](internals/jit.md#exceptions)). The classes are in
[std/kit/core/Exception.kit](../std/kit/core/Exception.kit). The runtime makes those of faults by name and fills their
`message` and `stackTrace` itself, without running a constructor, so a fault class must not need
other state; a native says which one its failure is through `NativeContext::fault`. `try!` throws
in [LowerErrors.kit](../compiler/frontend/lowering/LowerErrors.kit). A handler table entry is `ExceptionHandler`
([ir.h](../src/ir/ir.h)), `IrHandler` ([IrModule.kit](../compiler/ir/IrModule.kit)) and `ImgHandler`
([ImageReader.kit](../compiler/image/ImageReader.kit)). The unwinder is
[exceptions.cpp](../src/jit/share/exceptions.cpp); exceptional edges are followed in
[analysis.cpp](../src/jit/share/analysis.cpp) and
[VerifyFunction.kit](../compiler/image/verify/VerifyFunction.kit). A pass that rewrites blocks or registers has to
rewrite the table too, or skip functions that have one (the [inliner](../src/jit/inliner.cpp) and
[SSA](../src/jit/ssa.cpp) skip them).
Run `build/kit_tests exceptions`, which covers the source forms, faults, the JIT and images, and
`ctest --test-dir build -R verifier`.

## Constructor functions and object literals

`constructor fun`s and `Person { name = n, age }` ([design](design/construction.md)). Parsing: the soft
keyword in [ParserModifiers](../compiler/frontend/syntax/ParserModifiers.kit) (`DeclMods.isConstructor`, `@FieldOffset`);
[ParserClass](../compiler/frontend/syntax/ParserClass.kit) sets `ClassDecl.hasConstructorFuns`, treats an init-less body field
as a `PropertyDecl.isLiteralField`, lifts a struct's body fields to `decl.params`, and reports an `init { }` member
(`ParserCursor.report`; the member is dropped); `Parser.ctorClass` makes
`C { ... }` an `ObjectLitExpr` inside a constructor function of `C` ([ParserExpr](../compiler/frontend/syntax/ParserExpr.kit),
`parseObjectLit`), and `Box<Int>.of(..)` a `TypeRefExpr` (`typeArgsThenDotCall` in
[ParserLookahead](../compiler/frontend/syntax/ParserLookahead.kit)). Declaration:
[Declarations.declareConstructorFun](../compiler/frontend/sema/SemaDecls.kit) fills `ClassSym.ctorFuns` / `ctorFunsByName`
(such a class has no `ctor`: audit uses of `c.ctor`). Checking:
[ConstructorChecker](../compiler/frontend/sema/SemaConstructors.kit) resolves `Foo(..)`, `Foo.of(..)`, `Box<Int>.of(..)`
(`resolveClassRef`, `chooseCtorFun`, hooked from `CallChecker.checkCall` and `MemberCallChecker.checkMemberCall`)
and checks literals, field defaults and the `inline` field forms (`checkObjectLit`). A primary constructor is the same literal: `checkCtorBody` calls `buildCtorLiteral`, which
stores it in `FunSym.ctorLit`. Nothing sees `this` while an object is built: `BodyChecker.checkDefaults` types every
field initializer of a class, enum or object in a `FnState` with `constructing = c` (`checkFieldInit`), whose
locals are the parameters and the earlier fields (`PropertyDecl.valueSym`); `BodyScopes.memberScope()` is null there, so
members fall to `ConstructorChecker.rejectMember` (the "cannot be used while it is constructed" errors), as in a
`constructor fun` body. Lowering: [ObjectLowering](../compiler/frontend/lowering/LowerObjects.kit) (`planOf`:
fields, then the defaults, all evaluated as locals; then `new`/`new.inline`, `field.store`s and the inline fill),
used by `FnLowerer.lowerCtor` for a primary constructor and by `FnLowerer.initFields` for an immortal class
([LowerImmortal](../compiler/frontend/lowering/LowerImmortal.kit)), `typedMemberCall` in [SemaMemberCalls](../compiler/frontend/sema/SemaMemberCalls.kit), `Reachability` in
[Reachability.kit](../compiler/frontend/lowering/Reachability.kit). Tests: `build/kit_tests construction`.

## Inline array fields

`CallLowering` recognizes constructor functions that forward their length and initializer
unchanged to a single inline array. `ObjectLowering.genObjectLit` uses the caller's
arguments in the object literal plan. Keep ordinary library calls intact so private field
initializers can change without recompiling clients. The built-in `String` retains its
cross-module optimization. Run `build/kit_tests construction` and the separate compilation tests.

`private inline val a = Array<T>(n)` (primitive `T`, also `ImmutableArray`) stores the elements in the object
itself ([design](design/inline-fields.md), [IR](internals/ir.md#inline-array-fields)). The modifier is parsed in
[ParserModifiers](../compiler/frontend/syntax/ParserModifiers.kit) (`DeclMods.isInline`, `PropertyDecl.isInline`);
[Declarations.checkInlineClass](../compiler/frontend/sema/SemaDecls.kit) checks the class shape and the property type,
[BodyChecker.checkInlineInit](../compiler/frontend/sema/SemaBody.kit) the initializer (parameters and earlier fields as values; the construction scope has no `this`), and `noteInlineRef`/`allowInlineRef` reject every use except
`.size`, `.lastIndex`, `[i]`, `for` and `.indices`. Lowering: `FnLowerer.lowerCtor` (through the literal's `evaluateLit`) evaluates the length and
emits `new.inline`, `LowerObjects.fillInline` runs the lambda, `FnLowerer.inlineOwner` makes the access sites
(LowerAccess, LowerAssign, LowerControlFlow) emit `field.array.*`. Image and verifier: the field flag byte in
[ClassSection](../compiler/image/ClassSection.kit) and [ImageReader](../compiler/image/ImageReader.kit),
[VerifyInstr](../compiler/image/verify/VerifyInstr.kit), [VerifyModule](../compiler/image/verify/VerifyModule.kit). Runtime:
`MethodTable::inline_len_off` and `object_size` ([object.h](../src/runtime/object.h)), `make_class`
([layout.cpp](../src/runtime/layout.cpp)), `Heap::alloc_inline`, the JIT's `emit_new_inline` and
parameterized array access ([heap.cpp](../src/jit/cpu/x64/heap.cpp)). Run `build/kit_tests inline_array`.

## Immortal classes

`class C immortal N [init F]`, `const.obj` and `const.entries` ([design](design/objects.md),
[IR](internals/ir.md#immortal-classes)). `ClassInfo::immortal_count` / `immortal_init` /
`immortal_init_index` ([ir.h](../src/ir/ir.h)) are resolved by `link_module` ([link.cpp](../src/ir/link.cpp))
and [ImageLinker.kit](../compiler/image/ImageLinker.kit); the Kit side is `IrClass.immortalCount` / `immortalInit`,
`IrConstObj` / `IrConstEntries` and `ImgClass`. `const.obj` has shape New and keeps its instance index in
`Instr::a` (`ImgInstr.a`), which is not a register: a pass that rewrites operands by shape leaves it alone.
The verifier rules are `verifyImmortalClass` ([VerifyModule.kit](../compiler/image/verify/VerifyModule.kit)),
`verifyImmortalOp` ([VerifyInstr.kit](../compiler/image/verify/VerifyInstr.kit)); the verifier does not check an
initializer's stores or who calls it.

`object`, `error object` and `enum class` are the source forms. Parsing is `ClassParser.parseObject`
([ParserClass.kit](../compiler/frontend/syntax/ParserClass.kit)). In sema `ClassSym.immortalCount` ([Symbols.kit](../compiler/frontend/sema/Symbols.kit))
says what is immortal; an object's name is a `NameExpr.objectRef` and an entry or `entries` a `MemberExpr.enumRef`;
`Declarations.addObjectMethods` synthesizes `toString` / `hashCode`, `checkEnumReady`
([SemaNameAccess.kit](../compiler/frontend/sema/SemaNameAccess.kit)) rejects entries that are not built yet, and `objectOf`
([SemaBranches.kit](../compiler/frontend/sema/SemaBranches.kit)) finds `when` object cases. Lowering:
[LowerImmortal.kit](../compiler/frontend/lowering/LowerImmortal.kit) (which classes need `__init`, and when fields stay writable),
`FnLowerer.runImmortalInit` / `genObject` / `genEnumRef` ([Lower.kit](../compiler/frontend/lowering/Lower.kit)); the `ctor` of such
a class is checked but never lowered as a function. Tree shaking (`Reachability` in
[Reachability.kit](../compiler/frontend/lowering/Reachability.kit)) marks the `ctor` with the class, which walks the initializer.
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
Check [verification](../compiler/image/verify) with its [cases](../tests/verify), [image loading](../src/image/image.cpp)
and [opcode dispatch](../src/jit/cpu/x64/dispatch.cpp). For source emission check the lowering split: `Lower.kit` (dispatch and `FnLowerer`),
`LowerExpr.kit`, `LowerBuiltins.kit`, `LowerControlFlow.kit`, `LowerClosure.kit`, and the other
`Lower*.kit` helpers, which emit through `FnEmitter.kit`. Register types are `IrType`
([IrType.kit](../compiler/ir/IrType.kit)); `irTypeOf` in [LowerTypes.kit](../compiler/frontend/lowering/LowerTypes.kit)
caches on `SemType.irCache`, and `FnEmitter` keys its pools by `IrType` (predicates are methods
on the sealed type). Instruction opcodes are `IrOpInfo` ([IrInstr.kit](../compiler/ir/IrInstr.kit));
prefer the factories in [IrOps.kit](../compiler/ir/IrOps.kit) (`irOp`, `irStorageOp`, `irTryOp`,
`irConvertOp`) over mnemonic strings. Run `build/kit_tests opcode_spellings` and
`build/kit_tests roundtrip`, then exercise the operation in `tests/jit/`. Check
[image compatibility](internals/image.md) before changing serialized fields or opcode numbers.

Update the [register read rules](../src/jit/share/reads.h) for new operand shapes.
The inliner, liveness analysis and SSA share these rules.

For new terminators update [for_each_successor](../src/ir/successors.h) and
[VerifyFunction.kit](../compiler/image/verify/VerifyFunction.kit). Visit every edge, including repeated
targets. SSA deduplicates destinations separately. For edge-specific definitions such as
[fallible calls](internals/ir.md#error-values), check `edge_def` in
[analysis](../src/jit/share/analysis.h) and SSA lowering in [ssa.cpp](../src/jit/ssa.cpp).

Adding an opcode or spelling also changes the binary encoder's table: run
`python3 tools/gen_op_table.py` to rewrite `compiler/common/OpTable.kit` (the
`op_table_generated` test fails otherwise), and `build/kit_tests image_optable`.
For `Shape.Const`, keep `constHasImmediate` in [InstrEncoder.kit](../compiler/image/InstrEncoder.kit)
in sync with the native reader. The Kit encoders, reader and printer share that predicate.
`usesConstPool` separately selects how an immediate is stored.

Changing the binary `.kimg` format requires updating the Kit writer in
[compiler/image](../compiler/image), the C++ reader in
[image.cpp](../src/image/image.cpp), the Kit reader and printer
([ImageReader.kit](../compiler/image/ImageReader.kit),
[ImagePrinter.kit](../compiler/image/ImagePrinter.kit)), and the image tests
(`build/kit_tests image_`, which includes `kit ir inspect` output).

## Constrained integer widths

[SemTypeKind](../compiler/frontend/sema/Types.kit) defines the primitive names, carrier widths
and signedness. Use `t.integerBits()` for logical precision, `t.storageBytes()` for
primitive field layout and `t.kind.integerBits` for arithmetic and register operations.
Literal checks, numeric enums and checked casts share `integerMin`, `integerMax` and
`fitsInteger`. Keep source aliases in [SemaDecls.kit](../compiler/frontend/sema/SemaDecls.kit).
[Member calls](../compiler/frontend/sema/SemaMemberCalls.kit) resolve integer conversions through
the same aliases and primitive lookup. Lowering reads the destination from the checked
call type. [LowerNames.box](../compiler/frontend/lowering/LowerTypes.kit) names boxes for both
declarations and uses.

[The IR rules](internals/ir.md#constrained-integers) are the contract.
[IrType.kit](../compiler/ir/IrType.kit) shares `constrainedWidthSuffix` between source and IR
names and `isConstrainedWidth` with image loading and verification. `WidthType`
([Types.kit](../compiler/frontend/sema/Types.kit)) lowers to `IrWidthType`; `mentionsWidth` marks the
places sema excludes. `FnEmitter.emitThroughCarrier` converts between a width register and its
carrier, so lowering code can treat widths like other integers: a new op that computes numbers
goes into `computesNumbers`. Temps holding intermediate bits must have carrier types.
`VerifyTypes.kit` and `VerifyInstr.kit` check exact identity, and the native loader keeps the
width on `Type`. Run `build/kit test tests/language/WidthDeclarationsTest.kit`,
`ctest --test-dir build -R 'verifier|diagnostics|project_widths'` and `build/kit_tests image_width`.

## Source positions and stack traces

See [the IR spec](internals/ir.md#source-positions). The compiler sets `FnEmitter.loc` while
lowering ([Lower.kit](../compiler/frontend/lowering/Lower.kit)); every emitted instruction gets it. File names
come from `sourceDisplayName` ([ProgramSource.kit](../compiler/frontend/sema/ProgramSource.kit)).
[FunctionBuilder.kit](../compiler/image/FunctionBuilder.kit) turns spans into marks,
[SectionCommon.kit](../compiler/image/SectionCommon.kit) encodes them (also for the linker), and
[image.cpp](../src/image/image.cpp) and [ImageReader.kit](../compiler/image/ImageReader.kit) decode
them. A pass that rewrites blocks appends with `Block::append`
([inliner.cpp](../src/jit/inliner.cpp), [ssa.cpp](../src/jit/ssa.cpp)). Traces are printed by
`append_trace` in [lifecycle.cpp](../src/jit/share/lifecycle.cpp), from `Frame::pc`, which compiled
code leaves at the instruction calling out or faulting.
Run `build/kit_tests source_positions` and the `language` and `unified_cli_*` CTests.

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

For manifests and bundles start in [compiler/tooling/project/](../compiler/tooling/project/).
For module plans see [ProjectBuild.kit](../compiler/entry/ProjectBuild.kit);
for visibility and module lines see [DeclarationMetadata.kit](../compiler/frontend/lowering/DeclarationMetadata.kit).
Native runtime linking lives in `link_module` in [link.cpp](../src/ir/link.cpp), while
build-time module linking lives in [ImageLinker.kit](../compiler/image/ImageLinker.kit).
For standalone executables, [TreeShake.kit](../compiler/image/TreeShake.kit) prunes functions,
lazy globals and trait slots before precompilation. When adding a function reference to image metadata or a new kind of
call, update its reachability walk and the regression in [unified_cli.cmake](../tests/unified_cli.cmake).
Run `ctest --test-dir build -R 'project|bundle' --output-on-failure`; `project_tests` covers manifests,
projects and bundles. Preserve [fixture paths](../tests/data/projects/) used by the project tests.

For project C archives, [Manifest.kit](../compiler/tooling/project/Manifest.kit) resolves the ordered paths.
[NativeBindings.kit](../compiler/cli/NativeBindings.kit) emits C prototypes and the symbol table
from the linked image. The verifier and emitter share [CAbi.kit](../compiler/ir/CAbi.kit).
Keep the signature codes in sync with [bindings.h](../src/native/bindings.h). Exercise each new
code in [native_project.sh](../tests/native_project.sh) so the runtime checks the emitted signature.
[NativeLink.kit](../compiler/cli/NativeLink.kit) invokes the bundled or host toolchain with the artifacts
staged by CMake’s `kit_link_files` target. Edit the ordered `link.inputs` manifest in
[stage-llvm.sh](../tools/stage-llvm.sh) to change the sysroot files staged and passed to LLD.
The CLI inserts project objects and archives at `@project`. The linked child resumes from a `.kimg` and a private
JSON request. Update both the sender and `resumeNative` in [Commands.kit](../compiler/cli/Commands.kit)
when adding run/build/test options that affect execution. Never reload project sources in the child.
Run `ctest --test-dir build -R c_interop`.

## Developer tooling (fmt, lsp, doc, query, refactor)

Design: [developer tooling](design/tooling.md).

- **Add or change a `kit` subcommand.** The command line is a `kit.console` tree built by `buildKitApp()` in
  [Main.kit](../compiler/entry/Main.kit) from standalone command values: `Command("x", "...").args(...).action { m -> ... }`
  (a group is `Command("g", "...").subcommand(child)...`). Declare each command as a public top-level `val`
  (`xCmd`; not named like its body function) in [RegisterCore.kit](../compiler/cli/RegisterCore.kit),
  [RegisterQuery.kit](../compiler/cli/RegisterQuery.kit) or [RegisterTools.kit](../compiler/cli/RegisterTools.kit), with its
  arguments (`flag`, `option`, `positional`) as private top-level vals of that file (or a small function returning a
  `Command` when it needs locals), and list the value in `buildKitApp()` in the order `kit --help` should show. Top-level
  initialisation is lazy per file and a cycle is a runtime error, so command vals use argument vals and body functions
  only, and the direction stays Main.kit -> Register*.kit -> bodies. Put the body in a function that takes the parsed
  values (Commands.kit, QueryCommand.kit, ...). Help, `--version`, `--color`,
  usage errors and did-you-mean come from the library, so there is no hand-written usage text; add an `.example(...)`
  instead. A value parser with its own error uses `InvalidValue(text, expected)`. `kit compile ...` and
  `kit FILE.kit` bypass the tree (`runCompileCommand`). Shell completion (`kit completions bash|zsh|fish`, the
  hidden `kit __complete -- WORDS...`) is generated from the same tree by `.completions()` in `buildKitApp()`, so a
  new command is completed with no extra code; give each argument the right value hint: `.hint(ValueHint.File)` (or
  `Dir`) for paths, `.choices(arrayOf(...))` for a fixed set (a `choiceValue(names, values)` parser exposes its names
  by itself), `.complete { prefix -> ArrayList<String> }` for values only the program can list (runs through
  `kit __complete`, so keep it fast), and nothing for free text. The generators are
  [Completion.kit](../std/kit/console/Completion.kit) (model and `completeWords`), `CompletionBash.kit`,
  `CompletionZsh.kit` and `CompletionFish.kit`.
- **Positions and trivia.** `SourceText`, `Span` and `TextSlice` are in [Diag.kit](../compiler/common/Diag.kit).
  [Lexer.kit](../compiler/frontend/syntax/Lexer.kit) collects comments and blank lines (`Trivia`, `LexResult`) only when asked.
  The tools' JSON is [std/kit/json/Json.kit](../std/kit/json/Json.kit); standard input, flushing and the working directory are natives in
  [natives.cpp](../src/vm/natives.cpp) declared in [std/kit/io/IO.kit](../std/kit/io/IO.kit).
- **Formatter.** `kit fmt` and `--fix`: the printer is in [compiler/tooling/fmt](../compiler/tooling/fmt/), the command in
  [FmtCommand.kit](../compiler/cli/FmtCommand.kit).
- **Semantic snapshot, fixes and refactoring.** [compiler/tooling/analysis](../compiler/tooling/analysis/): `AnalysisIndex`,
  `AnalysisCollector`, `AnalysisBuilder`, `AnalysisQueries`, `AnalysisNavigation` (highlights,
  folds, call hierarchy; its caller helpers also back `kit query callers`), `Completion`, `Rename`, `CodeActions` and `DocComment`. The checker records
  into it only when `Checker.analysis` ([Sema.kit](../compiler/frontend/sema/Sema.kit)) is set, so compiling does not pay for it.
  Editor features and CLI commands should answer from this index rather than walk the AST again.
- **Language server.** `kit lsp`: `Server`, `HandlersV2`, `Workspace`, `Transport` and `Uri` in
  [compiler/tooling/lsp](../compiler/tooling/lsp/), started by [LspCommand.kit](../compiler/cli/LspCommand.kit). A new request is
  advertised in `lspInitialize` (`Server.kit`) and dispatched in `request` (`Server.kit`) or `lspRequestV2` (`HandlersV2.kit`).
  `tools/lsp_bench.py` times edits, saves and bursts against a real `kit lsp`. Completion callables and
  auto-import edits are built in `Completion.kit` (`CompletionCandidate.callParams`/`importEdit`) and turned
  into snippets in `lspCompletion`; parameter-name hints come from `callArgs` in `AnalysisFile`
  (recorded by `AnalysisBuilder.arguments`, resolved in `analysisHints`); type hierarchy is in
  `AnalysisNavigation.kit`.
- **Documentation and semantic CLI.** `kit doc` is [DocCommand.kit](../compiler/cli/DocCommand.kit); the query and
  refactor commands are in [QueryCommand.kit](../compiler/cli/QueryCommand.kit), and shared usage text is in
  [Commands.kit](../compiler/cli/Commands.kit). Diagnostics and analysis warnings come from `AnalysisBuilder` and
  `CodeActions` in [compiler/tooling/analysis](../compiler/tooling/analysis/). Effect summaries (`kit query effects --explain`, LSP
  hover, the `getter-writes` warning) are computed in [WorkspaceEffects.kit](../compiler/tooling/analysis/WorkspaceEffects.kit)
  from [Effects.kit](../compiler/image/effects/Effects.kit). Command behavior is listed under Tooling in
  [AGENTS.md](../AGENTS.md); the design is in [design/tooling.md](design/tooling.md).
  A `// kit:ignore-diagnostics` comment among a file's leading blank/`//` lines (fixtures that are broken on
  purpose, benchmarks) makes `kit query diagnostics` skip that file and `kit fmt --fix` apply no semantic fixes to
  it (`semanticIgnoresDiagnostics` / `textIgnoresDiagnostics` in `QueryCommand.kit`); it does not affect `kit check`
  or the LSP.
- **Compiler daemon.** With `KIT_DAEMON=1`, `kit check`, `query`, `refactor` and `todos` of a project are answered
  by [compiler/daemon](../compiler/daemon/): `Client.kit` routes a command (`daemonRoute`), `Server.kit` keeps
  snapshots, verifies inputs and forks a child per command, `Daemon.kit` holds the protocol, and the natives are
  [daemon_natives.cpp](../src/vm/daemon_natives.cpp). A new input of these commands (a file, manifest or setting they
  read) must be part of `SemInputs.fingerprint` or `daemonProjectFingerprint`, or a warm daemon answers from stale
  data; environment that changes output belongs in `daemonBypassed`. A command that writes files must write them in
  the client: the child only returns the plan (`rfEncode` in `QueryCommand.kit`), so falling back is always safe.
  Raise `kDaemonProtocol` when messages change. Test: `ctest --test-dir build -R '^compiler_daemon'`
  ([daemon.sh](../tests/tooling/daemon.sh)).
- **TODOs.** `TODO()` / `TODO(reason)` are plain std functions in [Panic.kit](../std/kit/core/Panic.kit) returning
  `Nothing`. `kit todos` (`runTodos`, `todosOutcome` in [QueryCommand.kit](../compiler/cli/QueryCommand.kit)) lists the
  references of those definitions from the `AnalysisIndex` (resolution, not text), plus `TODO: text` entries that
  start a comment line in the lexer's comment trivia (`todoCommentSites`; string literals never match). Test:
  `toolingCheckTodos` in [DocQueryTest.kit](../tests/tooling/DocQueryTest.kit).
- **Editors.** [editors/vscode](../editors/vscode/README.md) and [editors/zed](../editors/zed/README.md). VS Code
  depends on the output of `kit test --list --json` and `kit test --json`, on the CodeLens commands `kit.runFile`
  and `kit.runTest` with arguments `[uri, name]` (`lspCodeLenses`), and on `file:line:col: error: message` lines
  (`$kit`); change them together.

Run `ctest --test-dir build -R '^(tooling|unified_cli_.*)$'` for [Kit tooling tests](../tests/tooling) and CLI integration.
The LSP protocol tests use [fixture projects](../tests/data/lsp) for workspace discovery and apply editor changes in memory.
The `verifier` test compiles
`compiler/` without `entry/`, `cli/` and `lsp/` (`KIT_VERIFY_SOURCES` in [CMakeLists.txt](../CMakeLists.txt)), so
code in `analysis/`, `fmt/` and `sema/` (including [ProgramSource.kit](../compiler/frontend/sema/ProgramSource.kit))
must not depend on those directories or on `project/`.
Source display names live in `ProgramSource.kit` (`sourceDisplayName`).

## Change the standard library

Place a source under the path matching its package. For example, `kit.collection`
lives in [std/kit/collection](../std/kit/collection). The library is still one
module. Import each package explicitly. The test library lives in `std/test/`.

[The CMake helper](../cmake/stdlib.cmake) and [bootstrap script](../tools/kitc-gen.sh)
discover sources recursively and preserve each relative path in the executable.
There is no source list to update. Keep the two paths in sync so the compiler
sees the same source order when it rebuilds itself. Add API tests in
[tests/kit](../tests/kit) and run `ctest --test-dir build -R 'kit_std_|self_host_bootstrap|unified_cli'`.

The API of each package is in [stdlib.md](language/stdlib.md). Bit counts and `Double` bit conversions use
bundled C functions in [bundled.c](../src/native/bundled.c).
`kit.console` (`std/kit/console/`) follows [the console design](design/console.md). `Style` and `ColorPolicy` are pure
and must not depend on `Stream.kit`, whose `out`/`err` top-level vals read the environment lazily.
Keep file dependencies one-directional (top-level initialisation is lazy per file and a cycle is a
runtime error): the model (`Arg`, `Matches`, `Command`) knows nothing of `Parse`, `Help` or `Run`
at initialisation, and the argument id counter lives alone in `ArgIds.kit`. JSON array/object internals are
encapsulated behind read-only `items`/`entries` views. Std API declarations use `///` doc comments.

## Change the IR or image layout

Keep the typed model in [compiler/ir](../compiler/ir). Add instruction shapes in
[IrInstr.kit](../compiler/ir/IrInstr.kit) and update the [binary encoder](../compiler/image/InstrEncoder.kit).
Keep conversions from checked types in [LowerTypes.kit](../compiler/frontend/lowering/LowerTypes.kit)
and source tree shaking in [Reachability.kit](../compiler/frontend/lowering/Reachability.kit).
The checker and lowering share [interface method resolution](../compiler/frontend/sema/InterfaceMethods.kit).

Keep shared type operations in [IrTypeOps.kit](../compiler/ir/IrTypeOps.kit). Use
`substituteIrType` with positional register types and `irSignatureSuffix` for open
signatures from decoded parameters. Keep image-specific parameter extraction in
[FunctionIndex.kit](../compiler/image/FunctionIndex.kit) and well-formedness checks in
[VerifyTypes.kit](../compiler/image/verify/VerifyTypes.kit).

[ImageIndex.kit](../compiler/image/ImageIndex.kit) assigns trait slots, resolves explicit and
default implementations, and indexes call operands. Keep slot ordering consistent with
`link_dispatch` in [link.cpp](../src/ir/link.cpp). Pass the index returned by `linkImages`
directly to verification and effect analysis. Rebuild it after pruning or rewriting the image.

Effect inference is a tooling feature in [compiler/image/effects](../compiler/image/effects), not part of the verifier.
It runs over the [ImageIndex](../compiler/image/ImageIndex.kit) (resolved calls, vtables, interface
implementations) of an image that verified cleanly. Classify verified opcodes and bindings in
[LocalEffects.kit](../compiler/image/effects/LocalEffects.kit),
resolve indirect calls in [EffectTargets.kit](../compiler/image/effects/EffectTargets.kit), and propagate
effects and explanations in [Effects.kit](../compiler/image/effects/Effects.kit). Keep unknown targets
conservative. Add tests beside the corresponding cases in [tests/effects](../tests/effects).
For linked effect summaries, call `verifyAndSummarize` in [Effects.kit](../compiler/image/effects/Effects.kit)
after the final IR change; `verifyImageEffects` also rejects stale stored summaries without writing
(`verifyImage` ignores them). Discard `storedEffects` when rewriting the function table, as in
[TreeShake.kit](../compiler/image/TreeShake.kit). The optional Effects section is Kit-only.
Test changes with [Effects.kit](../tests/effects/Effects.kit) and the image tests below.

[ImageWriter.kit](../compiler/image/ImageWriter.kit) fills the pools in section order.
Each `*Section.kit` shares one record layout between lowered IR and decoded images.
Assign runtime type parameter positions in [SemaGenerics.kit](../compiler/frontend/sema/SemaGenerics.kit)
and use them directly in lowering. Keep type references and open signatures positional through
encoding and linking. Recover names for display in [IrPrinter.kit](../compiler/ir/IrPrinter.kit)
and [ImagePrinter.kit](../compiler/image/ImagePrinter.kit). [FunctionSection.kit](../compiler/image/FunctionSection.kit)
writes both pre-encoded IR blocks and decoded blocks. For generated tuples, keep
[definition equality](../compiler/image/ImageEquality.kit) in sync with declaration changes.

For layout changes, update the [format](internals/image.md), Kit writer and
[reader](../compiler/image/ImageReader.kit), and [native loader](../src/image/image.cpp)
together. Keep version 1 reserved for the stable format. Regenerate the seed with a compiler
that can read the previous seed and emit the new layout before removing any
temporary migration code. Run `build/kit_tests image_` and the
`self_host_bootstrap` test.

## Leaf natives

A native that neither allocates, raises nor enters Kit code can also have a direct form
(`NativeEntry::leaf`, `LeafFn` in [natives.h](../src/vm/natives.h)), which compiled code calls through
`generate_leaf_stub` without boxing its arguments. Keep the ordinary `fn` beside it: the host path uses it,
and a failing leaf call is repeated through it to report the error. `kit.rt.arrayCopy`, `stringHash` and
`hashBytes` are leaves. String hashing is [rapidhash](../src/runtime/rapidhash.h) (vendored, MIT).

## Arena regions

Inference and diagnostics are `compiler/frontend/sema/SemaRegions.kit`, which also adds the hidden `$arena` parameter
and passes it at calls. The same rules on IR are `compiler/image/verify/VerifyLinks.kit`. Construction lowering is
`constructInArena` in `compiler/frontend/lowering/LowerCalls.kit`.

`ScopedArray<T>` is an `ArrayType` with `scoped` set (`compiler/frontend/sema/Types.kit`); `isRegionRef()` covers it
and scoped classes. Construction is checked in `SemaBuiltinCalls.kit` and lowered by `emitArenaArray` in
`compiler/frontend/lowering/LowerBuiltins.kit` through `Arena.reserveArray` (`std/kit/memory/Arena.kit`). Array
instructions accept `ptr<Array<E>>` in the verifier (`irArenaArray` in `compiler/ir/IrTypeOps.kit`) and the
JIT (`Type::element` in `src/ir/type.cpp`).
