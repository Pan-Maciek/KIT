# Scoped types S1/S2 implementation plan

Status: proposed implementation · Snapshot: 20 December 2026

This is the first executable cut of [scoped types and lexical lifetimes](lifetimes.md).
S1 establishes what the Kit verifier can prove from a linked image. S2 adds source checks,
copyable scoped structs, explicit borrows, managed-backed views and two lifetime predicates.
The milestones below are ordered so that **no new source capability ships before its
lowered representation can be checked**.

**Order changed (21 December 2026).** Work now heads for arena allocation: scoped classes and
structs first. `ref` parameters and borrowed views (§4.2) are postponed; `ref` stays parsed and
rejected. Lifetime requirements between parameters are inferred, so §4.3's `contract` blocks and
`requires` predicates are not planned. The milestones below still describe the earlier order and
need replanning around scoped classes. Decided: arenas hold no managed references, as in
[allocators](allocators.md#native-storage-rules).

## 1. Scope and ownership

- **S1** adds compiler metadata and a verifier pass. Exercise byref results only in isolated
  verifier tests. Keep the production ban in `VerifyFunction.kit` and all indirect, extern and
  function-type restrictions. No new executable opcodes, runtime scope actions or changes to
  GC/JIT calling conventions.
- **S2** executes copied values and direct calls. Parse `scoped class` and diagnose it as S3.
  Defer embedded references, identity, cycles, raw storage, arenas, region arguments, returned
  references and non-escaping closure analysis. No ownership, exclusivity or proof solver.
- **Trust boundary.** Sema enforces source lexical structure and capabilities. The verifier
  checks internal consistency and safety of the representation it receives. It cannot
  reconstruct erased source braces, distinguish an ordinary struct from a consistently
  relabelled managed-only one, or authenticate code bytes. Retain metadata in linked and
  packaged images. Native loading of already trusted images remains outside Kit verification.
  Do not use this metadata to authorize unsafe storage or trusted native code.

Keep the single `compiler/kit.toml` project. Put canonical paths, finite origin sets, summaries
and containment/substitution helpers in a dependency-light `compiler/image/regions/` leaf.
`syntax/` owns AST and source spans. `contracts/` resolves lifetime clauses against sema
symbols without involving a proof checker. `sema/` owns source diagnostics and attaches
summaries to checked declarations. `lowering/` maps checked places and scopes to actual
registers, blocks and edges, including generated temporaries. `ir/` and `image/` carry the
records through emission, linking and pruning. `verify/` independently interprets typed
instructions over `ImageIndex`. Share pure operations, never the source walk or its conclusions.

Run region checks in `verifyImageContext(index)` after structural, type and byref assignment
checks succeed. This covers `verifyImage`, `verifyImageEffects` and `verifyAndSummarize`
without importing `effects/` into the verifier. Keep the verifier test source set buildable
without `entry/`, `cli/`, `lsp/` or `project/`. Test actual compile, link, verify, package
and precompile paths. A dump that only decodes bytes makes no verification claim.

## 2. S1 image contract

### 2.1 Required evidence in v36

The byte layout is specified in [image.md](../internals/image.md) (Regions, kind 12).

Append `Regions` after `Effects`. Require exactly one section in **both full images and
parts**, even when empty. Unlike stored effects, it survives `encodeImage(..., part=true)`.
Give `ImgImage` an explicit version and preserve it on decode. Reject unknown flags, duplicate
keys, malformed lengths, trailing data, out-of-range indices and count mismatches before
allocating from untrusted counts or following references.

| Record | v36 rule |
|---|---|
| `Structs` | Add a kind byte to every record, independent of packed flags. Distinguish ordinary, scoped, read-only span, mutable span and string view. Validate reserved view identities, type arguments and exact field layouts. No new class bit until S3. |
| `Functions` | Add a `HasRegions` bit to `FunctionBindingFlags`. When set, encode parameter modes by ordinal (value, receiver, read-only ref, mutable ref) and require a matching record. Check byref shape for each mode. A receiver designation never exempts a byref from checking. |
| `Regions` | One slot per function in table order, absent iff the bit is clear. A present slot identifies its canonical summary and, for a body, its scope and storage maps. Include a sorted table of summary definitions and imported expectations for direct calls across parts. |

Require the bit independently for **any** byref or scoped signature, register or referenced
operand type, a lifetime contract, or a call with lifetime-bearing inputs or outputs. Inspect substituted
types and instruction references too. This covers body-only borrows, struct receivers and
generated helpers. Existing receiver-only code gets the same checks, with a single frame
where no nested lifetime is needed. No name-based `this` exemption. Derive input slots from
types and modes instead of accepting a second input list. Reject unsupported modes, scoped
classes, cleanup actions and region arguments. Update Kit and native primary-record readers
and flag masks together. Native loaders may skip the section payload as they do for Effects.
Kit readers enforce its presence and Kit verification enforces its meaning.

**M2 status.** Parts carry no records; the final link infers them for the whole program, so the
import expectations of §2.2 are deferred to M5. The producer is the verifier's own dataflow in an
inference mode. Only values whose type can carry a lexical borrow (byref or scoped, not ordinary
managed or generic values) have outlives obligations, need bounds in recursive groups, or are
rejected for unbounded writes and opaque provenance.

### 2.2 Parts and identity

Use the linker's function identity plus defining module and canonical open signature
(positional type parameters, parameter modes/types, fallibility and result). Resolve a call
against the actual linked definition, then substitute types and validate paths. Do not key
by display names, part-local indices or closed call-site text. Check imported struct kinds against their definitions.
Keep the existing duplicate-struct rejection. Require agreement on modes, contracts, summary contents and
declared/inferred status even when ordinary IR signatures coincide.

Parts may have unresolved imports. Check their local structure on read, preserve expectations
through partial links and reject conflicting duplicates. At final link require one matching
definition for each used import, rebuild slots in output order and verify every body against
the resolved graph. Never silently replace a caller's expectation with a stronger precondition
or wider result. Reject unsupported bodyless scoped APIs. Rebuild slots and reachable
definitions after `TreeShake`, preserving all dependencies of retained calls. Include records
in `ImageEquality` and `ImagePrinter`. Test reorderings and deterministic re-encoding.

This is separate compilation within the current project/part pipeline. No independent
interface cache, new bundle ABI or recompilation invalidation protocol is required.

## 3. S1 verification algorithm

### 3.1 Control flow and storage

A body has root `Frame(0)`, a parent and unique entry block for each lexical scope, an
innermost active scope per block and a storage scope per addressable local or temporary.
Split blocks at lifetime boundaries. Bind each addressable register to one storage scope,
including spills and materialized receivers. Disallow register reuse across storage scopes.
Check root, reachability of parent chains, block counts, entry ancestry and active storage
on every use. Parameters start in the frame. Enter nested scopes via explicit entry blocks.

1. Enumerate successors from terminators, switch arms, both `.try` outcomes and handler
   ranges, independently of metadata. Identify edges by source and successor ordinal or
   handler index, preserving parallel edges. Include exits for returns, error returns and
   uncaught faults. A caught throw transfers to its handler before any frame exit.
2. Require exactly one transition for each edge, including empty transitions. Pop the source
   suffix to the common ancestor, then push the destination suffix in order. Only enter at
   designated entry blocks. Return and propagation leave the entire frame. Handlers unwind
   to an ancestor or the same stack. Start a catch-local scope in a successor block.
3. Give loops a header outside the iteration scope. Continue, fallthrough and break leave
   the iteration before any re-entry. Reject edges to a lexical entry from inside that
   activation, including self-loops. Nested loops wholly inside a live outer scope are legal.
   Verify the exact transition against both stacks. No pending cleanup or arbitrary reset
   markers in S1/S2.
4. Use a forward worklist. Join may-origins by union and definite validity by intersection.
   On pop invalidate that scope's storage and poison every component depending on it.
   Poison survives joins and re-entry until a definite overwrite. Reject reads, including
   through aliases, of poisoned or uninitialized components. Dead registers may retain
   poison. Iterate to stability before checking exits.

For handlers, join the state **at every covered possible fault**, including earlier stores
in the same block. Use pre-instruction state for a fault before the destination is defined,
include possible callee writes on exceptional and error exits, and define the exception
register on handler entry. Apply the block-to-handler transition to each contribution.
A conservative implementation may include every instruction boundary. Define a `.try`
success payload only on success. Keep `VerifyFunction.kit`'s existing byref definite
assignment pass intact. Its block-entry approximation alone cannot track changed origins.

### 3.2 Origins, places and writes

Keep **where bytes live** separate from **what the value depends on**. Track per-component
sets with stable field-index paths. An empty set means an initialized independent value.
Unknown provenance must never become empty.

| Operation | Transfer |
|---|---|
| By-value scoped parameter | Its copy lives in this frame. Seed each dependency-bearing component with `Input(i,path)`. Returning the copy substitutes the caller's component origins. Taking its address yields only a frame borrow. |
| Byref or receiver | Seed caller storage with `Place(i,path)`. Track initial contents separately as `Input(i,path)`. A projected place retains its root. Copying out reads current contents. |
| Managed owner | Track array/string input provenance through copies, fields and projections used to build views. Fresh allocations yield `Managed`. Treat opaque owner loads/calls conservatively, never as proven fresh or tied to a particular input. |
| Struct or view | Construct, move, project and replace components separately. A view's dependency follows its owner, including through slices and mutable-to-read-only conversion. Scalar bounds add none. A plain scoped aggregate acquires no local dependency merely from construction. |
| Address | `ref.local` borrows the register's storage. `ref.field` projects a place. `ref.elem` and `ref.view` retain the managed base. Never interpret a copied value as an alias to its source slot. |

A managed owner travels in the value and keeps the object alive. It needs no lexical
outlives proof. Still distinguish fresh from input-derived owners for contract checking.
A fresh owner fails a promise to borrow only from a named input. Reject opaque provenance
at a scoped summary boundary if it cannot be bounded. Invalidate tracked owner facts on
possible aliasing writes, including calls through ordinary mutable references. Ordinary heap values can cross boundaries
normally. Track their provenance wherever they feed a scoped result or write.

A store targets the storage reached through **every** possible alias. Each lexical dependency
must outlive each destination by containment or a proven input relation. Caller places
outlive the callee frame. Unrelated caller places have no assumed ordering. Update a unique
known slot strongly, otherwise union into every possible target. Account for overlapping
receiver/argument paths and repeated actuals. Reject unbounded writes to lifetime-bearing
storage. Scalar stores such as `closures.aliasStore` remain legal.

Summarize caller-visible writes as **destination path → possible new component origins**,
including whole-value replacement. A path alone cannot describe a helper that installs a
different borrow. Instantiate sources and destinations against the same pre-call state,
check all outlives obligations and weakly join writes on every outcome. Writes to by-value
copies stay local. Enforce shallow read-only access on projected places and forwarded calls,
including receiver calls, independently of whether a write changes an origin.

### 3.3 Summary checking and fixtures

For each direct call, check prerequisites and substitute actuals into results and writes.
Use canonical sorted, deduplicated path sets. For acyclic bodies, process callees first.
Sema supplies inferred results and writes. The verifier recomputes them from IR and requires
equality for inferred facts. Explicit result bounds allow subsets. Preconditions are always
declared, never inferred from an unmet obligation. Keep requirement endpoints typed as dependencies or places. Check the body assuming only those
preconditions and their reflexive/transitive closure. A stronger declared requirement is
legal if every caller proves it. A missing necessary requirement fails in the body.

For recursive groups use explicit result bounds for scoped, byref, or dependency-bearing
results (including managed-owner provenance) and check every body against those bounds.
Reject recursive lifetime-bearing writes until a group fixed point is implemented.
Ordinary scalar recursion remains unaffected. No unchecked summaries for indirect
targets. Reject a scoped/ref capability crossing an unsupported call boundary.

In `tests/verify/Regions.kit`, use a test-only verification entry for direct
`byref<struct<...>>` results. Accept an input place, reject a copied `ref.local` even with
a lying summary, and check a projected store through a helper. Check that the **same**
positive fixture fails normal verification. No CLI switch or executable fixture. A later
ABI change needs nested calls, faults, OSR/deopt, tier changes, precompilation, moving
managed bases and callee-frame return-window tests before lifting the production ban.

S1 can test a real local escape via this fixture. S2's managed-backed copies cannot express
a dangling stack-backed slice or a node link into a dying child. Test mismatched input
dependencies and receiver updates there. Reserve real short-lived node stores for S3.

## 4. S2 language and lowering

### 4.1 Types and places

Use contextual `scoped struct` and `scoped class`. Keep ordinary identifiers valid outside
modifier, type, borrow and contract positions. Scoped structs may contain primitives,
managed references, ordinary structs and other scoped values. Reject embedded byrefs,
packed/explicit layout, supertypes, optional scoped values and scoped type arguments,
including after generic substitution. Generic scoped definitions take ordinary arguments only.

Reject scoped values and new refs in globals, ordinary fields, arrays, boxes, `Any`, trait
conversions, type tests/casts, error values, exceptions, function types, virtual/trait
dispatch and native boundaries. Check synthesized conversions, generic instantiations and
hidden captures of `this`, including inline lambdas. Mirror representation restrictions in
the verifier, including raw `ref.view` reinterpretation and fabricated view layouts.
Allow compiler-generated byrefs to scoped struct storage for direct receiver and field
operations only. They cannot escape or become source ref arguments.

```kotlin
fun increment(ref x: Int) { x++ }
ref var p = point          // existing local form
move(ref p, ref points[0])
```

**Decided syntax (replaces the earlier `ref mut T` / `ref T` types).** `ref` modifies a binding, never a
type, so there is no `List<ref T>` to reject. As in C#, a `ref` parameter is mutable and the argument is
marked `ref` too. Locals keep `ref var`. A read-only `in`, `ref` returns, nullable or nested refs and
refs to scoped values are not planned for S2.

Use only places expressible by `LowerPlaces.kit` and `VerifyInstr.kit`. Initially allow
addressable ordinary struct locals, supported fields, mutable array elements and existing
borrows. `ref.local` requires a struct register. Reject standalone scalar locals and
unsupported readonly fields instead of borrowing a temporary copy. Require writable storage.
Scalar locals wait for a JIT written in Kit: today a function with any byref register is neither
inlined nor optimized.

### 4.2 Managed-backed views

Predeclare scoped `Span<T>`, `MutableSpan<T>` and `StringView` with reserved internal
identities. Use normal declaration lookup before built-in fallback so the compiler's
`syntax/SourceText.kit` declaration `Span` keeps its meaning. Test shadowing and the
compiler build. Generate canonical ordinary-layout structs with hidden owner
(`ReadOnlyArray<T>`, `Array<T>` or `String`), offset and length. Emit each open view definition once in the std part,
including when compiling std separately. Other parts reference it by identity. Validate generic layout and GC maps with existing struct machinery.
No public field constructor or raw pointer. No new syntax in bundled std.

Start with `asSpan()`, `asMutableSpan()`, `String.asView()`, `size`, `slice(start, length)`,
copying reads and mutable element stores. String indices, sizes and `byteAt` use UTF-8 bytes.
Limit elements to supported ordinary array types. Check bounds relative to the **view**
before adding offsets, using `0 <= start <= size` and `0 <= length <= size - start`.
Test empty end slices, negative and overflowing requests and nested slices. Use checked
owner access even for malformed inputs. The lifetime verifier does not prove integer bounds.

Add `fill` and `copyTo` only after basic views pass. Check destination capacity before
writing, copy backwards for overlapping right shifts on one owner, and use existing typed
element stores with barriers. Test both directions and reference-bearing elements. Defer
fresh allocation constructors, byref element results and std migration.

### 4.3 Contracts and source analysis

```kotlin
fun search(source: Span<Int>, pattern: Span<Int>): Span<Int> {
    contract { ensures(borrows(result, source)) }
    return source.slice(0, source.size)
}
```

Recognize one leading contract block in a function body. Store clauses as AST side data,
preserve them in formatting and exclude them from executable walks. Resolve parameters,
`this` for instance methods, and field paths by declaring type and field ordinal after
substitution. Reserve `result` for successful postconditions. Reject locals, getters,
indexing, packed paths, ambiguous names, `old` and arbitrary expressions. Recognize other
proof clauses for a “proof checking not implemented” diagnostic. Lifetime checks always run.

- `requires(outlives(a, b))` compares dependencies of `a` with storage of `b`. A ref root
  denotes its place, a value denotes its contained dependencies. Require a caller-visible
  destination rooted in a receiver or mutable ref, never a by-value parameter's local slot.
  Substitute all actual origins and places at calls. Check the Cartesian product.
- `ensures(borrows(resultPath, inputPath))` gives an upper bound on dependencies, with
  repeated clauses unioned per component. Expand aggregate paths to dependency-bearing
  leaves. Unmentioned leaves have an empty bound once any result clause is present.
  `ensures(borrows(result))` explicitly permits no input dependencies, including for a
  fresh managed owner. Represent that case with a fresh-owner allowance, distinct from
  a named-input bound. Reject invalid arity, scalar paths and clauses on non-scoped results.
- Without result clauses infer acyclic results, including exported definitions. Preserve
  the declared bound at calls even when the body uses fewer inputs. For `E!Scoped`,
  `result` refers only to the success payload. Error and throw paths still contribute writes.

Run source analysis after type checking, separate from smart casts. Apply §3 transfers to
checked places, loop iterations, early exits and fault paths. Sema computes summaries,
including writes without source clauses. Lowering maps identities and emits CFG evidence.
Keep source and IR joins conservative in the same way. Differential tests must catch
changes caused by desugaring, temporaries, unreachable paths and optimizations. A verifier
disagreement on compiler output is a compiler bug.

Use `lifetime-escape`, `lifetime-store`, `unproved-outlives`, `missing-lifetime-summary`,
`contract-mismatch`, `invalid-contract` and `scoped-use`. Put the offending path and
destination or missing relation in the primary message because `Diagnostics.formatAll()`
drops notes. Keep related locations for LSP. Verifier failures use expected outcomes.

## 5. Bootstrap and delivery gates

### 5.1 Transition from v35

1. Prototype against in-memory images. Then add dual readers **before** switching the
   writer. Cover `src/image/{image,exe}.cpp`, the native version constant and masks,
   `compiler/image/{ImageReader,ImageWriter,Exe,Resources}.kit` and both primary codecs.
   Branch on the actual version. Keep v35 on its original layouts and restrictions.
   Require footer and payload versions to agree. Reject mixed-version links.
2. Write v36 for new compilations. Preserve v35 for re-packaging an existing v35 image
   during the bridge, including its footer, resources and precompiled code. Never relabel
   old bodies as verified v36. In `cmake/build_kit.cmake` the old seed builds a v35
   compiler which then writes a new v36 std part and packages itself. In
   `tools/kitc-gen.sh`, stage a may likewise be v35 with a v35 std part. Stage a compiles std explicitly
   for b. Do not link its embedded v35 std part into v36 output. Test both packaging paths
   from clean builds. Check the version in `cli/Resources.kit` before using a cached std
   part and diagnose a stale bundle. Reject v35 `.klib` dependencies containing
   `module.kimg` on v36 links and require rebuilding from source.
3. Run `make kitc-next` (force if needed, no QUICK). Require b and c byte-identical v36,
   examples and the candidate unit suite. Inspect the candidate version before intentional
   `make kitc-promote`. Rebuild from the promoted seed and run `self_host_bootstrap`.
   Remove v35 readers and the packaging exception in a follow-up. Reject stale image parts
   with a rebuild diagnostic. Never hand-edit the seed.
4. Keep implementation, bundled std and templates in seed-readable syntax. The format
   promotion does **not** teach the seed S2 syntax. A second verified promotion is needed
   before adopting new syntax in seed inputs. Source fixtures can use it earlier.

### 5.2 Milestones

| Gate | Implementation | Evidence required to advance |
|---|---|---|
| **M0 — model** | Freeze §2 records and §3 transfers. Inventory existing byrefs, generated receivers and package/stdlib paths. | Pure tests for substitution, independent components, alias joins, poison and canonical ordering. Baseline ordinary receiver, compiler `Span` and `ref var` cases pass. |
| **M1 — in-memory S1** | Add structural checks, dataflow and test-only direct results. Register `runRegions` in `tests/verify/Main.kit` and update `tests/expected/verify.out`. | Mutate linked fixtures independently as in `Packed.kit`. Reject lying results/writes, missing storage, dropped switch/try/backedge/unwind exits, stale reads, illegal entries and handler state lost after a store. Production rejects byref returns. |
| **M2 — serialized S1** | Emit records for existing code, wire all verification paths, codecs, parts, pruning, printing and §5.1 transition. | Kit/native image, printer and executable tests cover v35/v36, masks, missing/duplicate sections, removed required markers, truncation, invalid paths, resource preservation and footer mismatch. Recompute checksums for semantic mutations. Pass full bootstrap transition before retiring v35. |
| **M3 — syntax** | Parse `ref` parameters and arguments (done) and `scoped struct`/`scoped class` (done). No contracts. Resolve types, modes and paths. Preserve formatter output. | Parser/formatter round trips, ordinary identifier compatibility, unsupported proof, class, ref and contract diagnostics. Keep unsupported execution gated. |
| **M4 — executable S2** | Land source and IR rules together per slice. Start with refs, then scoped copies/receivers, then views and bulk operations. | `tests/language/ScopedTypesTest.kit` and `tests/diagnostics/LifetimesDiagnosticsTest.kit` cover §4, two-input joins, unused pattern, truthful/lying contracts, hidden captures, writes before faults and success-only results. Verify every positive after lowering. |
| **M5 — cross-module S2** | Exercise real project parts in `tests/compiler/separate_compilation.cpp` and library/app fixtures under `tests/data/projects/`. | Pass imported generic and receiver calls after reorder/prune. Reject a lying body, missing import, altered mode, write or bound and mismatched scoped kind. Include a partial-link round trip. |
| **M6 — adoption** | Expose signatures in doc/query/LSP, update language, IR, image and change recipes. | Focused tooling tests, docs check and self-host fixed point. Promote again only for intentional syntax adoption. |

Build with `tools/build.sh debug --target kit_tests` and check its exit status. Use focused
`build/kit_tests image_` cases and `ctest --test-dir build -R '^(verifier|diagnostics_shard.*|language)$'`
as appropriate. Run `tools/check.sh` once per batch before committing. Use `--full` for
collector, root or barrier changes. Stop and revisit the representation if normal struct
root maps or existing typed stores cannot support views.

**M0 recommendation: defer scalar-local borrowing for S1/S2.** Keep S2 on existing byref
shapes: `ref.local` requires a struct or nullable-struct register, and sema rejects `ref`/
`ref mut` to standalone scalar locals and scalar parameters with a source-place diagnostic
rather than borrowing a temporary copy. Scalar places remain supported through struct fields,
mutable array elements, existing `ref` parameters and reborrowing; lowering must still
generalize scalar `ref.load`/`ref.store` and `++`/`--` through those references. The verifier
keeps the `ref.local` struct-register rule and gains a negative test. Revisit standalone
scalars after M2/M3 with an explicit `ref.local` widening plan covering JIT cache/alias fences,
reference targets, width/nullable storage, shared/precompiled generics and poison scopes; do
not change the v36 encoding for this.

Related designs: [spans](spans.md), [proofs](proofs.md), [structs](structs.md),
[context](context.md), [allocators](allocators.md). Implementation references:
[IR](../internals/ir.md), [image](../internals/image.md), [memory](../internals/memory.md),
[architecture](../architecture.md) and [roadmap](../roadmap.md).
