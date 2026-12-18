# Repository restructuring plan

Goal: a contributor or agent can find the owner of a behavior, its contract and
a focused test without reading an entire subsystem. Split by responsibility,
not to hit a line count.

**Next: remaining Phase 4 invariants and recipes, then Phase 5 checks; Phase 6 lists
larger compiler restructures.** Phases 1,
2 and 3 are complete. Recommended order was 1 → 4 → 2 → 3 → 5; keep the navigation
guides and recipes current as ownership moves.

## Completed groundwork

- [x] Organize compiler sources by phase, CLI code under `src/cli/`, and tests by subsystem.
- [x] Use one [compiler manifest](../compiler/kit.toml) across builds and bootstrap.
- [x] Extract generic inference, overload checks, binary operator rules, program lowering,
  signatures, struct lowering and equality dispatch.
- [x] Split JIT emission by responsibility within one translation unit.
- [x] Add [agent guidance](../AGENTS.md), [architecture](architecture.md) and [change recipes](changes.md).

## Phase 1 — JIT compilation boundaries

- [x] Replace the 14 handwritten `.inc` fragments under `src/jit/` with private headers
  and independently compiled `.cpp` files. Start with `jit_internal.h` and
  `codegen/body_compiler.h`. Keep shared templates visible to their callers.
- [x] Separate lifecycle management, runtime helpers and code generation. Make
  dependencies explicit without exposing implementation details through `jit.h`.
- [x] Register the sources in CMake. Verify a clean build and confirm that editing
  one emitter recompiles its object without rebuilding unrelated emitters.

Phase 1 uses a HotSpot-inspired split: `share/` holds portable JIT logic,
`cpu/x64/` holds instruction emission, `os/` holds operating-system services, and
`os_cpu/` holds code that needs both. [`cmake/jit_platform.cmake`](../cmake/jit_platform.cmake)
selects exactly one `(os, arch)` backend at configure time and rejects unsupported
targets. See the [JIT README](../src/jit/README.md) for the file map.

## Phase 2 — Compiler responsibilities

Keep scope, flow and emission state with explicit owners. Extract one operation
at a time without making private state public just to move code.

- [x] `compiler/sema/SemaBody.kit`: expression checking, calls, lambdas and statements. Split into
  `SemaExpr.kit`, `SemaStmt.kit`, `SemaCalls.kit`, `SemaMemberCalls.kit`, `SemaLambda.kit` and others, all
  under the `BodyChecker` owner.
- [x] `compiler/lowering/Lower.kit`: expressions, closures, builtins and control flow. `FnLowerer`
  delegates to `LowerExpr.kit`, `LowerClosure.kit`, `LowerBuiltins.kit`, `LowerControlFlow.kit` and the
  other `Lower*.kit` helpers, which emit through `FnEmitter.kit`.
- [x] `compiler/sema/Sema.kit`: declarations, inheritance and generic instantiation. Split into
  `SemaDecls.kit`, `SemaInheritance.kit` and `SemaGenerics.kit`.
- [x] `compiler/syntax/Parser.kit`: declaration, statement and expression parsing. Split into
  `ParserDecl.kit`, `ParserClass.kit`, `ParserStmt.kit`, `ParserExpr.kit` and `ParserType.kit`; `Parser.kit`
  keeps the entry point (`parse`).

## Phase 3 — Native IR and runtime

- [x] Review `src/ir/ir.h` for coupling between IR representation and linking. Linking moved
  to [`src/ir/link.{h,cpp}`](../src/ir/link.h) (`link_module`), so `ir.h` holds only the
  representation and its lookups.
- [x] Move verification into Kit, split by category ([compiler/verify](../compiler/verify)).
- [x] Separate image reading and writing (`src/image/` is reader-only; writing lives in `compiler/image/`).
- [x] Clarify ownership between the VM and runtime. GC roots are described by
  [`src/runtime/roots.h`](../src/runtime/roots.h) (`RootRegistry`, and the move-only RAII
  `RootRegistration` that unregisters on destruction). The VM registers its tasks and globals
  through it; `src/runtime/` has no includes from `src/vm/`.

## Phase 4 — Navigation

- [x] Add short READMEs in [compiler](../compiler/README.md), [IR](../src/ir/README.md),
  [JIT](../src/jit/README.md), [runtime](../src/runtime/README.md) and [tests](../tests/README.md).
  Cover entry points, ownership, invariants and focused checks; link to existing specs.
- [ ] Document critical invariants beside the code that enforces them.
- [ ] Extend [change recipes](changes.md) with cross-subsystem examples as they arise.

## Phase 5 — Prevent regression

- [x] Automate local documentation link checks and compiler manifest completeness checks
  ([tools/check_docs.py](../tools/check_docs.py), CTest `docs_and_manifest`, the docs-only tier of
  `tools/check.sh`, and the tracked git pre-commit hook in [`.githooks/`](../.githooks/pre-commit);
  enable hooks once per clone with `make hooks` / `tools/install-git-hooks.sh`).
- [ ] Check dependency boundaries once they are documented.
- [ ] Warn about unusually large files without imposing a hard size limit.
- [ ] Record naming, placement and file-extension conventions in the repository guidance.

## Phase 6 — Compiler representations

Found in a review of `compiler/` (December 2026). Each item replaces a convention that
several passes must follow by hand with a structure the type checker enforces. The
smaller, local cleanups from that review are already done. Roughly in order of payoff;
items 1–3 also make the later ones cheaper.

1. [x] **Structured IR types in lowering.** `IrType` has structural `equals`/`hashCode`
   and the old string predicates as methods; `irTypeOf` returns `IrType` (cached on
   `SemType.irCache`); `FnEmitter` pools key by `IrType`. Instructions carry
   `op: IrOpInfo` via `irOp`/`irStorageOp`/`irTryOp`/`irConvertOp` in
   `compiler/ir/IrOps.kit` instead of mnemonic strings.
2. [ ] **One desugaring link on `Expr`.** The checker records replacements in
   `MemberCallExpr.qualified`, `MemberExpr.qualified`, the `opCall` fields,
   `TupleExpr.ctorCall` and `TemplateExpr.concat` (`compiler/syntax/Ast.kit`). Lowering,
   `Reachability.kit`, `AnalysisBuilder.kit` and parts of sema each check every field by hand
   (about 25 sites), and missing one silently drops reachability marks or IDE references.
   A single `var desugared: Expr?` on the `Expr` trait (or `fun lowered(): Expr`) followed
   once at the top of each pass's dispatch removes them. `BinaryExpr.opCall` with its
   `opArg` temps needs care.
3. [ ] **A sealed `MemberTarget`.** `MemberCallExpr`/`MemberExpr` resolution is a set of
   nullable fields (`builtin`, `fn`, `prop`, `closureType`, `dispatchOwner`,
   `isStaticCall`, `qualified`, `opCall`, `receiverChecked`) whose legal combinations are
   implicit; consumers walk if-ladders (`LowerAccess.kit`, `Reachability.kit`,
   `AnalysisBuilder.kit`). `CallExpr` already uses the sealed `CallTarget`; do the same for
   members (method, property closure, builtin, static constructor fun, qualified,
   operator) so each consumer is an exhaustive `when`.
4. [ ] **One table of built-in members.** Built-in properties and methods (`length`,
   `size`, `indices`, `lastIndex`, conversions, `invoke`, `asRef`, array methods) are
   recognised by name in `SemaNameAccess.kit`, `SemaAssign.kit`, `SemaStmt.kit`,
   `SemaMemberCalls.kit` and again in `analysis/Completion.kit`, which already lacks
   `indices`. A `builtinMember(base, name): BuiltinMember?` returning the `Builtin`,
   result type, arity and read-only flag would serve sema access, assignment and
   completion.
5. [ ] **A registry of well-known std declarations.** `String`, `Any`, `Error`,
   `ValueType`, `NativeBuffer`, `NativePtr`, the exceptions and `Any`'s
   `equals`/`hashCode`/`toString` are found by simple name plus `isStdlib`, or by IR
   spelling (`"[std]Error"`, `"[std]ValueType"`), in sema, lowering
   (`StructLowering.kit`, `EqualityLowering.kit`), the linker and the verifier. Record them once
   while declaring std (fields on `ProgramSource`, and an `AnyMethod` tag on the `FunSym`
   or `VSlotSym`), reuse `stdTopFun` everywhere, and give `ir/` one `isStdIrName` helper.
   The struct box and primitive box generators in `StructLowering.kit` could then share
   one implementation.
6. [ ] **Derive primitive and array tables from the enums.** `SemTypeKind(sourceName,
   irName)` and `ArrayKind(typeName)` exist, but the same mappings are written out again in
   `SemaTypeResolution.kit`, `SemaDecls.kit` (`primitiveNamed`, `isBuiltinTypeName`,
   `isReservedIrTypeName`), `FnEmitter.irBoxClassOf`, `IrType.kit` (`isIrPrimitive`,
   `storageSuffix`), `OpTable.primitiveTypeKind` and `VerifyTypes.kit`. Adding a primitive
   means editing about eight tables. Build them from `SemTypeKind.entries` and
   `ArrayKind.entries`.
7. [ ] **Operator facts on `BinaryOp`.** Spelling, precedence, operator-function name and
   IR op live in six `when`s, and parser (`kPrec*` in `ParserExpr.kit`) and formatter
   (`kFmt*` in `FormatExpr.kit`) keep parallel precedence tables, so a precedence change
   that misses one makes `kit fmt` add or drop parentheses. Use
   `enum class BinaryOp(val text, val prec, val operatorName, val irName)` and one shared
   precedence set in `syntax/`.
8. [ ] **Typed modifiers and declaration sites in the parser.**
   `parseDeclMods(c, allowExternal: Boolean)` really means "top level" and drives nine
   rules; modifiers are strings checked in an 11-arm ladder, with soft-keyword lists in
   `ParserCursor.kit`, `Lexer.kit` and `Completion.kit`. Use `enum DeclSite { TopLevel, Member }`
   and `enum Modifier(val text)` with one lookup.
9. [ ] **A generic child walker for the AST.** `SemaFlow.collectAssigned`,
   `Reachability.walk` and `AnalysisBuilder.walk` each enumerate every node type.
   A `forEachChild(e, f)` in `Ast.kit` would shrink them; do it after item 2 so the walkers
   that follow resolved fields can use it too.
10. [ ] **Lookup indexes in sema, lowering and the linker.** Reading the code (not yet
    profiled) shows linear scans and rebuilt values in hot paths:
    - `SemaMembers.methodsNamed` scans every method of a class and its traits and builds
      signature strings on every member call and on unqualified calls inside methods.
      Keep a per-class name → methods index next to `methodsByName`, or cache the
      overload list per (class, name) once the hierarchy is resolved.
      `InterfaceMethods.declaredSame`/`inheritedDefaults` would use the same index, plus a
      per-class `HashSet` of all interfaces.
    - `TypeContext.nonNull`/`nullable` allocate and hash a new type on every flip; cache
      the opposite-nullability twin on each interned type.
    - Overloaded top-level calls rebuild their candidate list and `topKey` rebuilds
      star-import keys per name; cache both per overload set or per file.
    - `openIrFunctionSignature` rebuilds the callee's `IrSignature` at every call site and
      the image writer renders it again; cache it per `FunSym`, with the rendered text.
    - The image writer re-parses owners and builds key strings per field instruction
      (`InstrEncoder.kit`, `FunctionBuilder.kit`, `Tables.type`), and the linker scans vtables
      and field lists per reference (`vmethodIndex`, `classFieldIndex`,
      `structFieldIndex`); give them per-function or per-class maps.
    - `Diagnostics.error`/`warning` compare each new entry with all earlier ones; keep a
      set beside each list.

## Finishing each step

Keep structural changes separate from behavior changes. Update affected paths,
recipes and this checklist. Run focused tests and `tools/check.sh` before committing;
confirm `self_host_bootstrap` passes for compiler changes. Follow the
[bootstrap rules](../AGENTS.md) before adopting new language features.
