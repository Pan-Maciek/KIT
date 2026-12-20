# Scoped types S1/S2 implementation plan

Status: implementation research draft, not implemented · Snapshot: 20 December 2026

This plan covers phases **S1 (verification boundary)** and **S2 (scoped values and
contracts)** of [scoped types and lexical lifetimes](lifetimes.md), including the boundary to
S3. It is grounded in the current compiler, image, verifier, IR, runtime, and test layouts. The
goal is the smallest sound vertical slice that fits Kit's architecture and bootstrap rules.

## 1. Recommended scope and decisions

The design's core separation should be preserved:

- **S1 is the verification boundary.** Add compiler-only `Regions` metadata (scope tree,
  active scope per block, enter/exit markers, function summaries) and a verifier pass that
  re-derives origins, writes, and outlives obligations from typed IR. No new executable IR
  opcodes and no GC/JIT/runtime changes are needed for the S1 fixtures.
- **S2 is scoped values and narrow lifetime contracts.** Implement `scoped struct`,
  `ref`/`ref mut`, and compiler-known managed-backed scoped views (`Span<T>`,
  `MutableSpan<T>`, `StringView`) with origin analysis and
  `requires(outlives(...))` / `ensures(borrows(...))` contracts.
- **Keep S3/S4 work out of S2.** Parse `scoped class` and reject it with a planned-for-S3
  diagnostic. Do not add embedded `ref` fields, source-level returned-reference syntax,
  scoped-class identity/headerless storage, same-region node cycles, arenas, or inferred
  region arguments yet. The S2 test scope overrides the stale memo suggestion of a scoped
  class positive or inline-captured scoped values.
- **Keep lifetime checks independent of proofs.** Lifetime facts are always checked by the
  region pass. Share contract syntax/name resolution with the future proof checker, but reject
  non-lifetime proof clauses until the proof checker exists rather than accepting unchecked
  contracts.

Recommended decisions to confirm before implementation:

| Decision | Recommendation | Reason |
|---|---|---|
| S2/S3 split | S2 executes scoped structs/views; `scoped class` is parsed but rejected until S3 | Headerless identity, GC-visible scoped storage, relocation, and static dispatch are S3 work; declaration-only classes add no useful positive tests and risk freezing representation |
| Ref spelling | `ref T` / `ref mut T`; keep existing `ref var` locals; diagnose `inout T` toward `ref mut T` | Matches [spans.md](spans.md); avoids two parallel spellings |
| Scope-boundary representation | Per-edge metadata plus scope-entry state now; runtime arena/scoped operations only when S3/S4 needs them | No S1/S2 runtime action; keeps JIT/GC untouched and gives handler unwinds an explicit target stack |
| Image format | Strict v36 with temporary dual-read 35/36; declaration markers live in primary records and v36 always emits required marker/Regions tables | Deleting an optional section must not erase evidence of scoped code; old readers/runtimes fail closed; bootstrap transition explicit |
| Scoped-function predicate | A v36 signature marker is required for non-receiver `byref` params, scoped types, `ref`/`ref mut` params, or summarized byref results; v35 legacy images stay on old rules | Struct receivers (`this: byref<...>`) and legacy fixtures must stay distinguishable from new `ref T` parameters |
| Compiler projects | No project split prerequisite; put shared models in dependency-light leaves under `compiler/` | S1/S2 can ship in the current single project and remain easy to split later |
| Contract scope | Only `outlives` and `borrows` in S2; upper-bound result origins; reject unsupported proof clauses; declared success facts only | No SMT solver, purity checker, or full proof system required |
| Returned refs | Keep default runtime/precompile paths rejecting byref results until executable ABI tests pass; function-type/virtual/closure/extern byref results stay rejected; S2 source returns copied scoped views | Once relaxed, the verifier is the gate for `kit run`/`build`; do not expose an untested return ABI |
| Closure capture | Reject all captures of `ref`, scoped values, and scoped `this` in S2, including inline lambdas | Existing closures may escape to the heap; inline closures need a separate representation/escape proof |
| Trait/virtual scoped dispatch | Reject scoped/ref types in trait method signatures and indirect trait/virtual/closure calls in S2 | Scoped values cannot box/convert to traits anyway; trait contract conformance belongs to S3/proofs |
| View representation | Compiler-known managed owner + offset + length; no embedded byref fields in S2 | Avoids new GC-map/field-layout cases and lets views work before a seed understands scoped syntax |

## 2. Architecture and ownership

The current dependency chain is:

```text
syntax/Ast -> sema -> lowering/IrModule -> ir/
           -> image/ (encode/decode, ImgImage, ImageIndex, link, TreeShake)
           -> verify/ (VerifyModule/Function/Instr over ImageIndex)
           -> effects/ (tooling-only inference over linked images)
```

`verify/` must not import `sema`, `lowering`, `effects`, or a future proof solver. `effects/`
already sits above `verify` and `image/`, so region verification should reuse `ImageIndex` and
extract any shared call-target enumeration into `image/` rather than importing effects.

Proposed ownership:

- **Shared leaf model** — e.g. `compiler/regions/Model.kit` and `compiler/contracts/`:
  scope trees, origin paths/sets, function summaries, contract clauses, and pure helpers such
  as containment/reachability. Depends only on `std`/collections, not sema/lowering/image/verify.
- **Syntax** — `syntax/Ast.kit`, `ParserModifiers.kit`, `ParserDecl.kit`, `ParserStmt.kit`,
  `ParserType.kit`, `ParserClass.kit`: soft `scoped`, `ref`/`ref mut`, and contract blocks.
  Contract clauses are AST side data, not executable expressions that lowering/analysis walks.
- **Sema** — `sema/SemaDecls.kit`, `Symbols.kit`, `Program.kit`, type relations, flow/body
  checking: scoped-type rules, contract name/type resolution, source lifetime pass, and
  summaries attached to `FunSym`/module declarations.
- **Lowering/IR** — `lowering/ProgramLowering.kit`, `FnEmitter.kit`, `Lower.kit`,
  `LowerTypes.kit`, `LowerPlaces.kit`, `LowerCalls.kit`, `LowerClosure.kit`,
  `ir/IrModule.kit`: attach region records and scoped-type flags; lower refs to existing
  byrefs and views to existing array/string operations; emit no code for contracts/scopes.
- **Image** — `image/ImageWriter.kit`, `ImageReader.kit`, new `RegionsSection.kit`,
  `ImageLinker.kit`, `ImageIndex.kit`, `ImageEquality.kit`, `ImagePrinter.kit`,
  `TreeShake.kit`: encode/decode/link/remap region records, including module parts.
- **Verifier** — new `verify/VerifyRegions.kit` plus hooks in `VerifyModule.kit`,
  `VerifyFunction.kit`, `VerifyTypes.kit`: independent re-derivation and metadata checking.
- **Tooling** — formatter preservation, doc/query/LSP signatures and diagnostics stay above
  the pipeline; add only surfaces changed by real S2 behavior.
- **Tests** — extend `tests/verify/Harness.kit` and add focused suites described in §6.

No directory move or project split is required first. New files under `compiler/` are
auto-discovered by `compiler/kit.toml`; keeping the leaf models free of upward imports preserves
the eventual split. `KIT_VERIFY_SOURCES` excludes `entry/`, `cli/`, `lsp/`, and `project/`, so
region models and verifier code must avoid those imports.

## 3. S1: verification boundary

### 3.1 Image representation and declaration markers

Add a `Regions` section (new section kind after Effects) plus explicit declaration markers.
Because `Regions` is security-relevant, **v36 writers always emit it** on full images and parts
(empty/no-record entries may still cover unscoped functions), and v36 readers reject a missing
section. Native `kitrt`/JIT/VM continue skipping the section; Kit verification is authoritative.
The section contains:

- **Declaration-contract table:** exported lifetime facts keyed by module-qualified open
  declaration/signature identity (parameter/type-param/result shape), for bodyless, abstract,
  trait, generic, and separately compiled declarations. Values carry declared/inferred flags and
  are remapped/checked at link time.
- **Per-function `FnRegions` records** aligned with the function table (flags 0 means no region
  data for an unscoped function): scope tree, `blockScope` (active stack at block entry),
  sparse register storage scopes, per-edge scope transitions, and summary.
- **Scope tree:** parent, kind (`Frame`, `Lexical`, later arena kinds reserved), entry block,
  and cleanup flag. Root `Frame(0)` exists for every scoped body.
- **Edge transitions:** ordered exits-then-enters for every CFG edge kind (normal, `.try` ok/err,
  each covered handler unwind, return/throw/unwind), transitioning source stack to target stack.
  Return edges end at the frame/unwind root; a scope with pending cleanup cannot be returned
  through. Future checkpoint/rewind kinds are reserved and rejected until implemented.
- **Summary:** `declared`/`inferred` flag, caller-owned input origins (validated against every
  parameter/type form), borrowed result component origins, required `outlives` pairs,
  parameter-rooted write paths, and `requiredRegions` (reserved; empty in S1/S2). Declared
  summaries require derived results/writes ⊆ declared; inferred summaries require canonical
  equality with the body-derived summary (or are rewritten by verification after checking, with
  the same subset rule recorded explicitly).
- **Declaration markers:** marker bits/fields live in primary declaration sections, not only in
  `Regions`, so deleting metadata cannot erase scopedness. v36 uses free bits/version-dependent
  fields for scoped classes/functions; because `ImgStruct` has no flag byte, v36 adds an explicit
  struct marker via version-dependent `Structs` decoding or a required marker table. Update both
  Kit and C++ readers/masks (`ClassFlags`, `FunctionBindingFlags`, struct records) and reject
  unknown/reserved values. Define a **scoped function** as one whose signature mentions a scoped
  type, `ref`/`ref mut`, a non-receiver byref parameter in v36, or a summarized byref result;
  legacy v35 images (including struct `this: byref<...>` receivers and old fixtures) stay on the
  old rules. In v36, an unmarked ordinary function with a non-receiver byref parameter or byref
  result is rejected unless legacy-version rules apply.

The section is untrusted input. `ImageReader` bounds-checks counts/indices; the verifier checks
semantics (scope-tree acyclicity, parent ranges, block ancestry, summary paths against
parameters/field indices/result components, declared/inferred flags, reserved bits, extern
records). `ImageLinker` remaps function IDs and declaration keys, merges duplicate
declarations, rejects conflicting records, and builds a fresh final table; `TreeShake`
filters/remaps records. `ImagePrinter` displays summaries/sections for inspection. Because v36
adds markers to primary records, the dual-read reader branches on version rather than assuming
v35/v36 layouts are identical.

### 3.2 Scope and origin rules

Origins are symbolic scope tokens, not addresses, and every parameter form has a defined origin
representation:

- Byref/scoped-reference parameters expose caller storage as input origins `(param, path)`.
  By-value scoped parameters store bytes in callee frame storage, but their contained origins are
  symbolic `Input(param, component)` dependencies so results can retain caller dependencies. A
  by-value managed reference/array/string parameter also carries `Input(param)` as its owner
  dependency when used to construct a view; a fresh heap allocation yields the distinguished
  `Managed` origin.
- `Managed` is incomparable with lexical scopes: it can justify GC/owner liveness and a fresh
  managed-backed view result, but cannot satisfy a declared `borrows(result, input)` dependency
  or a lexical escape/store rule.
- Component-aware origin state applies to scoped values: constructing a scoped struct takes the
  union of field origins; `field.load` extracts the declared component origin (for hidden view
  fields `owner`/`offset`/`length`, the component root follows the owner-construction origin);
  `field.store.*` and whole-struct moves transfer origins per component. Constructing a view from
  an input array/string/parameter ties the view's component origin to that input; constructing it
  over fresh managed storage yields `Managed`. Scalar offset/length fields carry no region
  dependency.
- `ref.local` derives an origin in the local's storage scope; `ref.field` appends field paths;
  `ref.elem`/`ref.view` preserve the root origin. A value/register carries a **set** of possible
  origins; joins union sets, and a value is usable only while all origins remain live.
- Scope exit poisons registers carrying that scope's origins; entering a scope rejects any
  surviving origin from a previous activation. This catches stale borrows across loop
  backedges/re-entry.
- Stores check destination storage origin, not the alias value's own origin: every stored origin
  must outlive the destination by lexical containment or declared/entailed `outlives`.
  Inputs may be stored into locals; a child-scope value stored through an alias into outer
  storage is rejected. S2 tests this with scoped-struct fields/method receivers; same-region
  class/node cycles are S3 work and are not S2 positives.

### 3.3 Verification algorithm

Add `compiler/verify/VerifyRegions.kit`, invoked after existing structural/type checks succeed:

1. **Structure pass:** validate section/marker presence and counts, scope tree, block active
   scopes, transition monotonicity (pop to a common ancestor then push along the target path;
   only declared entry blocks may enter a child), summary paths/types, declared/inferred flags,
   reserved fields, and scoped-code metadata presence. Handler metadata must specify a transition
   from every covered faulting edge/block to that handler's entry stack; a handler whose stack is
   not a pop-prefix cannot be forged by one per-block exit list.
2. **Body dataflow:** walk typed IR over the CFG with per-register component origin/poison state
   and the block's stack. Transfer copies/projections, refs/stores, scoped construction, field
   loads/stores, whole-struct moves, view operations, calls, returns, `.try` ok/err edges, and
   exception-handler edges. Calls instantiate callee input origins with actual argument origins
   and check outlives obligations and writes. Direct calls with summarized byref results are
   allowed only in the gated mode below; function-type, virtual/trait, closure, and extern
   signatures with byref results stay rejected. Handlers join states over all covered fault
   points and apply explicit edge transitions.
3. **Summary check:** validate `inputOrigins` exactly against the signature's scoped/by-value/
   byref parameter forms; derive result origins, writes, and needed outlives pairs from the body;
   require derived results/writes ⊆ declared summary for declared contracts and canonical
   equality for inferred summaries; reject undeclared `RegionArg`s and forged/missing markers.
4. **Composition:** keep existing byref definite-assignment checks unchanged. Byref-return
   relaxation is gated: the verifier may expose an explicit experimental mode for S1 fixtures,
   but default `kit run`/`build`/precompile verification keeps rejecting byref results until the
   executable ABI suite lands (nested calls, exceptions, OSR/deopt, tier changes, precompiled
   code, GC-bearing base roots, and callee-frame return window). Only direct calls with verified
   summaries instantiate returned byrefs once enabled.

**S1 fixture interpretation.** The `lifetimes.md` “legal returned slice” fixture starts at the
IR level as a verified `byref<struct<...>>` returned from an input origin (no view IR type yet),
while local escape is a `ref.local` result through a copy. The existing scalar
`closures.aliasStore` remains accepted; a true outer/child store-through-alias rejection needs
scoped-value/field forms from S2/S3, so S1 checks provenance/write summaries it can express.

**Runtime boundary.** S1 makes no GC/JIT/runtime changes. Byrefs already use a safe
`(base, offset)` pair (base is a GC-visible object start or stable frame address; no interior GC
pointer). Returned byrefs can reuse the existing wide-return slot pair after the ABI gate passes;
`Vm::call`/externs continue rejecting wide arguments/results. Keep source-level reference
returns out of S2.

### 3.4 S1 exit criteria

- `tests/verify/Regions.kit` accepts a valid returned input-derived byref and linked round trip
  (in the gated verifier mode) and rejects local escape even with a lying summary.
- Mutating a valid linked image rejects forged/narrower result origins, forged writes/outlives,
  input-origin/signature mismatches, dropped exits on normal/backedge/`.try`-err/exception edges,
  bad handler unwind suffixes, jumps into scopes, returns with pending cleanup, stale borrows on
  reentry, scoped markers without `Regions`, `Regions` missing on v36, and malformed/truncated
  records. A forged marker removal or legacy byref-parameter image without markers is tested.
- Unscoped v36 images round-trip through the always-present `Regions` table; old v35 images
  remain readable only through the dual-read bridge and keep legacy rules.
- Verification is wired into combined image verification, CLI `--verify`/inspect paths, part
  linking, and expected-outcome tests; enabling default byref-result execution requires the ABI
  gate tests in the same change.

## 4. S2: scoped values and lifetime contracts

### 4.1 Minimal language surface

**Scoped structs.** `scoped` is a contextual modifier before `struct`/`class` (`ref`, `mut`,
and contract words remain ordinary identifiers outside their contexts). A `scoped struct`
behaves like a value struct with lexical escape restrictions. S2 allows primitives, managed
references, ordinary structs, and nested scoped structs/views; reject `ref`/`ref mut` fields,
explicit/packed layout, traits/supertypes, optional scoped types, `ref`/`ref mut`/`ref var` to
a scoped value, and generic nesting of a scoped type into ordinary generic arguments. Generic
scoped structs are allowed only with non-scoped type arguments. `scoped class` is parsed and
rejected with a planned-for-S3 message.

**References.** `ref T` and `ref mut T` are non-null fixed bindings created with explicit
`ref`/`ref mut` syntax. Allow one-way `ref mut T` → `ref T` coercion preserving origins. Reject
nested refs, nullable refs, rebinding, implicit read-only borrowing, receiver-effect inference,
and `ref`/`ref mut` targeting scoped values in S2. Lower reference parameters/locals to existing
`byref` registers; keep legacy whole-struct `ref var` syntax (not on scoped structs). Reject
source-level `ref` return types in S2; views return copied scoped values instead.

**Views.** Implement S2 views as **predeclared compiler-known types/methods** (`Span<T>`,
`MutableSpan<T>`, `StringView`) in sema/lowering rather than `std` source using scoped syntax,
so S2 can run before seed promotion. Their hidden representation is a managed owner + offset +
length (`ReadOnlyArray<T>`/`Array<T>`/`String`), not embedded byref fields. Provide `size`,
named `slice`, element copies, `copyTo`, `fill`, and array/string conversion helpers; lower
operations to existing array/string element ops with bounds checks, overlap-safe copies,
write barriers for ref-bearing elements, and no raw byte copy for reference-bearing elements.
Forbid silent heap allocation, fresh `MutableSpan(n)` until allocation contexts exist, and
`get(): ref T`/`ref mut data[0]` until returned-reference/ABI and field representation work is
settled. Resolve `Span<T>` vs compiler `SourceText.Span` and `StringView` normal-vs-scoped
conflicts in M0 before freezing the API (if `StringView` remains an ordinary safe struct, give
the scoped view a different name).

**Capability restrictions.** Scoped values and refs cannot be boxed/`Any`/trait conversions,
stored in ordinary class/struct fields, arrays, globals, errors/exceptions, generic containers,
or captured by closures/function types, tested with `is`/`as`, passed to trait/virtual dispatch,
or crossed into `extern`/`@C`/`@Intrinsic`. Reject **all** closure/lambda captures of `ref`,
scoped values, and scoped `this` in S2, including inline lambdas; existing closures may escape
to the heap, and non-escaping inline closures need separate representation/analysis. Local
copies, same-region struct fields, and method-receiver mutation are allowed; storing requires
each contained origin to outlive destination storage. S2 tests destination-store rules via
scoped struct fields/method receivers; same-region class/node cycles are S3 work.

### 4.2 Origin analysis and summaries

Sema owns source analysis and diagnostics over checked ASTs; lowering only serializes its
results. The verifier independently re-derives origins/summaries from typed IR using shared
pure model helpers, so a sema-accepted image must survive independent verification and forged
images are caught. Run the source pass after ordinary type checking (not as part of smart-cast
flow facts). Track for each value/place:

- **storage origin** (where its bytes live / destination region), and
- **origin set** (all regions its validity depends on), component-aware for scoped structs.

Use lexical region trees with a fresh region per loop-body iteration; joins union origin sets;
loops iterate to a fixed point on the finite lattice and invalidate previous-iteration origins
on backedges. Temporaries cannot escape. Returns check result origins against parameter origins
and declared summary. Calls substitute actual origins into callee summaries (by-value copies use
the symbolic input origins; by-ref args use caller place origins); recursive call cycles require
explicit summaries initially. S2 rejects scoped/ref types in trait method signatures, indirect
trait/virtual/closure calls carrying scoped values, and unknown extern targets; trait contract
conformance is deferred to S3/proofs. Write sets are computed by sema too, from checked AST/
call summaries and aliases; calls through helpers carry write summaries so destination checks
preserve destination identity.

Summaries contain result-component input origins, parameter-rooted writes, and required
outlives pairs. Nonrecursive concrete bodies may infer simple summaries bottom-up; exported
contracts are explicit where needed. `Managed` origins (fresh GC-managed owners) are tracked for
managed-backed views and cannot satisfy declared input-borrow dependencies or lexical escape.

### 4.3 Narrow lifetime contracts

Share contract parsing and path/type resolution with the future proof system, but implement
only the lifetime-fact semantics in S2:

```kotlin
contract {
    requires(outlives(target, owner))
    ensures(borrows(result, source))
}
```

- Paths resolve parameters (`this` is receiver parameter 0), declared field paths resolved to
  declaring-type identity + field index (generic substitution preserves indices), and `result`
  in `ensures`; reject locals, calls, indexing, `old`, packed/array paths initially.
- `outlives(a, b)` means every dependency of value/place `a` is valid at least as long as the
  destination storage denoted by `b`; compare lexical containment plus declared/derived pairs,
  not an SMT solver. Specify call-site mapping for by-value copies, `ref`/`ref mut`, method
  receivers, and field destinations.
- `borrows(resultPath, inputPath)` is an upper bound: multiple clauses union and actual derived
  origins must be a subset. When `ensures` clauses are present they form a closed upper bound;
  when absent, concrete nonrecursive bodies infer result origins and export them as inferred.
  Recursive, abstract, or bodyless declarations require explicit `ensures`; use
  `ensures(borrows(result))` with no input arguments as the explicit “no input origins” form
  (confirm grammar in M0).
- `ensures`/result-origin facts apply to **successful returns only**. `E!Scoped` validates its
  scoped success payload; error values and thrown exceptions cannot carry scoped values; source
  handlers join states at throwing points and cannot see try-scope locals.
- Parameter write sets are not a source clause in S2; sema computes them and lowering serializes
  them. Unknown alias/trait/extern write targets conservatively reject or require an explicit
  summary.
- Reserve `requiredRegions` in metadata but add no source syntax yet. Reject escaping fresh
  scoped constructions unless a concrete local/frame destination is valid.
- Non-lifetime proof clauses (`requires(x > 0)`, etc.) report “proof checking not implemented”
  until P2; lifetime checks must still run with proofs disabled. Unsupported/missing/ambiguous
  cases fail closed with a source diagnostic, never a runtime check.

Parts carry exported declaration contracts/summaries plus body `Regions` records; linking remaps
and rechecks, and the verifier checks each body against its declared summary and rejects
mismatches/forged narrower summaries. S2’s separate-compilation deliverable is link/verify
correctness across parts produced by the current project build; interface hashes and independent
recompilation triggers are Wave 2 #6 prerequisites and are **not** part of S2 exit criteria.


### 4.4 Diagnostics

Sema emits source codes `lifetime-escape`, `lifetime-store`, `unproved-outlives`,
`missing-lifetime-summary`, `contract-mismatch`, `invalid-contract`, and `scoped-use`; verifier
failures use verifier outcome messages/expected fixtures rather than LSP codes. Primary
messages should name the source and destination regions and include the essential witness; add
related notes where the CLI formatter retains them. Note that `Diagnostics.formatAll()` currently
drops notes, so either include essential witness text in the primary message first or extend
formatting carefully without breaking expected outputs. LSP already serializes related
information.

## 5. Contracts, proofs, and external lessons

- **Shared front end, separate checker:** contract block AST, path resolution, spans, and
  canonical lifetime facts live in `compiler/contracts/`; the lifetime pass consumes only
  resolved lifetime clauses. Future proof clauses can reuse the front end later.
- **Declared vs inferred:** mark inferred summaries; a declaration binds and is checked for
  subset/precondition conformance. Recursion and ambiguous exported APIs require explicit
  facts; simple concrete bodies infer. Trait contract conformance is deferred to S3/proofs
  because S2 rejects scoped/ref types in trait dispatch.
- **External lessons:** C# supports closed `ref struct` restrictions and destination-oriented
  escape contexts with finite lexical levels—copy the restrictions, not compiler-only trusted
  metadata. Swift's `~Escapable` capability + explicit result dependencies support copyable
  views without ownership machinery; Mojo's symbolic origin sets/unions validate subset checks
  and union-at-joins; OxCaml's deep modes support separating scopedness from ordinary types.
  Rust/OxCaml also show the cost of lifetime parameters, variance, higher-ranked bounds, and
  full modal ownership: defer those and use lexical region reachability + origin sets instead.
  Zig's arena reset APIs are useful for S4 only; lifetime safety must be enforced by Kit's
  origin tracking, not allocator discipline.
- **Do not import:** borrow-checker exclusivity/aliasing rules, ASAP destruction, ARC/
  noncopyable ownership, explicit lifetime generics, or general type-level effects in S1/S2.

## 6. Tests, bootstrap, and delivery

### 6.1 Test strategy

- **S1 verifier/image:** new `tests/verify/Regions.kit` with `runRegions` in
  `tests/verify/Main.kit`, using `Harness.kit` and the `Packed.kit` linked-image mutation
  pattern. Cover legal input-derived byref return (in gated mode), local escape, alias-store
  provenance, forged/narrower summaries, forged writes/outlives, `inputOrigins`/signature
  mismatches, malformed section/indices, dropped exits on normal/backedge/`.try`-err/exception
  edges, bad handler unwind suffixes, scope jumps, stale borrow on reentry, scoped marker
  without `Regions`, v36 missing `Regions`, marker removal, legacy v35 byref-parameter
  acceptance, and unscoped v36 round trip. Always construct/mutate fixtures independently of
  the verifier helper being tested to avoid self-fulfilling tests.
- **S2 positives:** `tests/language/ScopedTypesTest.kit` for multiple origins, unused
  short-lived pattern, local copies, scoped-struct method-receiver stores, views/slices/overlap
  copy, `StringView`, `Span` conversions, and truthful contracts. Do not include same-region
  node cycles or inline-captured scoped values; those are S3/explicitly rejected.
- **S2 negatives:** `tests/diagnostics/LifetimesDiagnosticsTest.kit` for local escape, omitted
  origins, lying contracts, all hidden captures (inline and escaping), boxing/`Any`/traits/
  containers, globals/fields, refs to scoped values, alias-helper destination failures,
  loops/backedges, scoped trait/virtual signatures, unsupported proof clauses, `scoped class`
  reservation, and rejected ref forms. `DiagHarness` is single-module, so use project/C++ tests
  for cross-module negatives.
- **Separate compilation:** `tests/data/projects/lifetimes-lib` + `lifetimes-app` (register
  explicit CMake targets/bundle cases like the existing width projects) and/or
  `tests/compiler/separate_compilation.cpp` covering truthful cross-module contract, lying
  library body, and forged/mismatched/missing part metadata. Interface-hash/recompilation
  triggers are Wave 2 #6 and out of S2 exit scope.
- **Image/runtime:** Kit/C++ image round-trip, unknown-section skipping, dual-read v35/v36
  tests including file and embedded-executable footers, version mismatch, truncation/bit
  flips, marker/`Regions` layout validation, and linked-part remapping. Update hard-coded
  version/printer expectations (e.g. `tests/image/image.cpp`, `tests/compiler/image_printer.cpp`,
  image-exception tests) and add `tests/compiler/image_exe.cpp` coverage. S1/S2 need no
  dedicated GC-stress run unless a root/barrier/layout change slips in; the normal language
  suite already runs GC stress. If embedded byref-field experiments proceed, they trigger the
  full GC stress plan.
- **Tooling:** keep diagnostics single-module tests authoritative; add only targeted
  formatter/doc/query/LSP tests where scoped declarations or contracts appear in signatures.

### 6.2 Image-version and bootstrap transition

`bootstrap/kit.kimg` and existing images are format v35. Follow this transition rather than
bumping the version in a slice that still requires the old loader:

1. **Prototype in memory:** implement the leaf region model and verifier tests attached to
   loaded `ImgImage` values without encoding; validate S1 logic immediately.
2. **Add strict v36 support with a dual-read bridge:** writers emit v36; Kit and C++ readers
   temporarily branch on and accept both 35 and 36 because primary markers/`Regions` layouts
   differ. Explicit dual-read guards go in both `src/image/image.cpp` (file load) and
   `src/image/exe.cpp` (embedded footer), as well as Kit `ImageReader.kit`/`Exe.kit`/
   `Resources.kit`, `ImageWriter.kit`, `image::kFormatVersion`, and C++ masks for any new
   class/function/struct flags. Native loaders skip unknown sections above `Refs`. v36 writers
   always emit `Regions`, so image-printer section counts and golden tests change. Define old
   v35 `.klib`/`std.kimg` compatibility explicitly (reject cleanly after the bridge or retain
   via documented migration).
3. **Advance and promote the seed intentionally:** run `make kitc-next` to verify the fixed
   point and suite, then `make kitc-promote` to make the v36 seed `bootstrap/kit.kimg`.
   `kitc-promote` verifies with the new compiler while the old seed remains readable only
   through the dual-read bridge; remove v35 acceptance and update rejection tests in a
   follow-up.
4. **Bootstrap syntax rule:** compiler implementation stays in existing syntax; new
   `scoped`/`ref`/contract syntax appears only in test fixtures/docs until a promoted seed can
   compile `compiler/`, `std/`, and templates. Never hand-edit `bootstrap/kit.kimg`.
   Use `tools/build.sh debug --target kit_tests`/`kit_exe` and check exit statuses; avoid stale
   binaries when testing build failures.

### 6.3 Milestones

| Milestone | Deliverables | Exit test |
|---|---|---|
| **M0 — decisions and model** | Freeze decisions in §1/§7; resolve view names/`StringView`; add leaf region/contract models and pure helper tests | Maintainer-approved scope/syntax grammar; model unit tests pass |
| **M1 — S1 verifier prototype** | `VerifyRegions.kit` dataflow/summary checks over hand-built/loaded IR/images in gated byref-return mode; `Regions.kit` fixtures | S1 exit criteria pass in memory, including forged summary/writes/dropped exit/local escape |
| **M2 — image schema and round trip** | Declaration markers, always-present `Regions`/declaration-contract tables, encode/decode/link/remap/tree-shake/print, v36 dual-read bridge | S1 image/linked/mutation exits pass; old/new image and footer boundary tests pass; ABI gate or gated return default confirmed |
| **M3 — parser/contracts baseline** | Soft `scoped`, `ref`/`ref mut`, contract blocks, canonical lifetime facts, diagnostics, formatter preservation, predeclared view types | Parser/diagnostic/formatter tests pass; unsupported proof clauses reject cleanly; view names resolve |
| **M4 — S2 analysis and lowering** | Sema-owned origin/write pass, scoped restrictions, summaries, compiler-known view lowering, S1 verifier integration | Positives/negatives cover multiple origins, short-lived pattern, all captures, boxing/refs/traits, lying contracts; S1 verifier accepts emitted images |
| **M5 — module parts and link/verify** | Declaration contract table/remap/recheck across parts/link, project fixtures | Truthful library/app passes; forged/mismatched/lies reject at link/verify; no interface-hash dependency |
| **M6 — tooling and seed-dependent adoption** | Doc/query/LSP signatures and diagnostics as required; optional seed promotion and std view migration | Focused tooling tests pass; `make kitc-next` fixed point before promoting seed; docs check passes |

Run focused Debug tests during iteration (`build/kit_tests front_`, `image_`,
`ctest --test-dir build -R '^verifier$|^diagnostics$|^language$'`), and `tools/check.sh` once
per merged batch. Use full GC stress only if roots/layout/barriers change (expected in S3, not
S1/S2).

## 7. Open decisions requiring maintainer confirmation

1. Approve the S2/S3 split: scoped structs/views and parsed-but-rejected `scoped class`; reject
   refs to scoped values, scoped trait/virtual signatures, all closure captures, same-region
   node cycles, source-level returned refs, embedded ref fields, arenas, and region inference
   in S2.
2. Freeze surface syntax: `scoped struct`, `ref`/`ref mut` (with one-way `ref mut` → `ref`
   coercion and diagnostic for `inout`), contextual keywords, and
   `contract { requires(outlives(...)) / ensures(borrows(...)) }` path grammar. Confirm the
   no-`ensures`, explicit `ensures(borrows(result))` zero-input, and proof-clause rejection rules.
3. Choose view API names/representation: compiler-known managed owner + offset + length;
   resolve `Span<T>` vs compiler `SourceText.Span` and whether `StringView` is scoped or an
   ordinary safe struct before exposing APIs; confirm element-wise/barrier-safe `copyTo`.
4. Approve the S1 boundary: primary declaration markers for scoped classes/functions/structs,
   always-present v36 `Regions` plus declaration-contract tables, scope-tree/per-edge transition
   metadata (no opcodes), summary fields + declared/inferred rule, exact scoped-function
   predicate, missing-metadata rejection, and part metadata rules.
5. Approve strict v36 dual-read bootstrap transition (not optional-under-35), including Kit/C++
   file+footer guards, marker layout changes, hard-coded version tests, and old v35
   `.klib`/`std.kimg` handling.
6. Define contract semantics precisely: `outlives` storage direction and call-site mapping,
   `this`/parameter/field paths/declaring-type identities, `borrows` upper bound/union rules,
   success-only `ensures`, `E!Scoped` success payload vs error/exception restriction, multiple
   clauses, inferred-vs-declared marking, and explicit recursive/bodyless summary requirement.
7. Decide conservative first-cut behavior for unknown extern/closure targets, alias writes,
   exception edges, and required-region slots; reject rather than guess.
8. Decide diagnostics/tooling scope: stable sema diagnostic codes/witness wording, whether
   essential witness notes go into primary messages, formatter contract layout, and whether
   `kit doc`/query/LSP contract display is S2-essential or deferred.
9. Confirm S2 separate-compilation depth: link/verify correctness across parts from the current
   project build is in scope; Wave 2 #6 interface hashes/independent recompilation triggers stay
   out unless explicitly scheduled.
10. Confirm what S1/S2 may strip from final executables/embedded images after verification,
    how markers/declaration-contract tables are retained, and how already-verified embedded
    images remain covered by the existing trust boundary.
11. Confirm when default byref-return execution is enabled: keep runtime/precompile rejection
    until the ABI test gate (nested calls, exceptions, OSR/deopt, tiering, precompiled code,
    GC-bearing bases, frame-window return) passes; function-type/virtual/closure/extern byref
    results stay rejected.

## Appendix: research sources

Repository design and implementation references: [lifetimes.md](lifetimes.md),
[spans.md](spans.md), [allocators.md](allocators.md), [context.md](context.md),
[proofs.md](proofs.md), [structs.md](structs.md), [memory](../internals/memory.md),
[ir](../internals/ir.md), [image](../internals/image.md), [architecture](../architecture.md),
[roadmap](../roadmap.md), `AGENTS.md`, and the current compiler/image/verify/IR/runtime code.

External official references for the lessons in §5: C# ref structs/scoped/ref-safe-context
specification; Rust Reference subtyping/lifetime elision/NLL; Swift SE-0446/SE-0447/SE-0453/
SE-0456/SE-0467 and experimental lifetime-dependencies announcement; Mojo origin/lifetime
manual and origin-design proposal; OxCaml locality/ownership/mode-crossing documentation;
Zig `ArenaAllocator`; all accessed 20 December 2026, with version-sensitive/preview caveats in
the underlying research notes.
