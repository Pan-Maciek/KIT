# A JIT written in Kit

**Design draft, 2026-12-18.** The first work is language design. Examples illustrate
proposals and are not accepted syntax today. The [roadmap](../roadmap.md) owns priority.

**Agreed direction.** Split the compiler into projects independently of the JIT.
Write the assembler and JIT in Kit for the host architecture only. Keep the compiler
and JIT free to choose different data layouts. Start with today's precompilation,
then add non-speculative T2 precompilation, native AOT and eventually freestanding
AOT. Retire the C++ JIT. Reuse the planned profile format.

**Still open.** Integer naming, layouts wider than one word, enum syntax, large frame
policy, task context, allocation effects and the VM boundary below are proposals.
A collector written in Kit is a possible later project. It has separate requirements
for roots, barriers and safepoints and is outside this plan.

## 1. Design the language against a small workload

Start with a host x86-64 encoder that reads a bounded instruction sequence, builds
a label table, fixes forward branches and returns bytes and relocations. Exercise
it first under the existing runtime. The input belongs to the caller, label data
dies together, and output must survive scratch reclamation. This tests the language
without requiring a second working JIT.

| Design question | Workload | Evidence before adopting it |
|---|---|---|
| Packed fields and numeric enums | Encode prefixes, operand kinds and flags | Exact bytes, invalid input handling and generated shifts/masks |
| Scoped views and unmanaged storage | Read instructions and update label tables | Reject escaping borrows, survive growth and test bounds and alignment |
| Arenas and allocator-aware collections | Reuse scratch for successive functions | Peak scratch bytes, allocation count and cleanup on failure |
| Effects and task context | Compile on two interleaved tasks | No shared scratch or accidental managed allocation in the audited path |

Record compilation latency, throughput, output size and allocations against the
same workloads in C++. Compare packed and unpacked layouts too. A smaller record
can cost more to update. None of these features requires delaying an encoder
prototype built with ordinary integers and arrays.

## 2. Bit-packed values

### Storage widths first

Proposed syntax uses Kit-style names. The backing type is optional.

```kotlin
packed struct Operand {
    var kind: UInt2
    var displacement: Int13
    var indirect: UInt1
}
```

The example occupies two bytes. Assign fields in declaration order from the low
bit. Here bits 0–1 hold kind, 2–14 hold a signed two's-complement displacement and
15 holds indirect. For kind 2, displacement −1 and indirect 1 the word is 0xfffe.
Specify little-endian bytes for this view (fe ff), independently of any C bitfield
ABI. An encoder for a different wire order must request that conversion explicitly.

- Infer the smallest 8, 16, 32 or 64 bit unsigned container that fits. An explicit
  `packed struct Operand : UInt32` fixes storage and array stride even when fields
  change. Reject overflow of an explicit container. Use the backing integer's
  alignment for ordinary storage and the byte-view rules for unaligned access.
- Reserve unused high bits. Construct values with zero padding, ignore padding
  for field equality and hashing, preserve unrelated bits on in-place updates.
  Require explicit reserved fields when a protocol needs those bits to round-trip.
- Start with one word. Diagnose wider declarations with the required bit count.
  Two explicit words suffice initially. For a later multiword form decide between
  byte-tight stride and word rounding, specify fields crossing word boundaries
  and expose bytes instead of assuming a single integer conversion. A 65-bit
  record is a useful test case. No implied atomicity, even for one-word updates.
- No managed references or ordinary byrefs to bit fields. Writes are masked
  read-modify-write operations, so concurrent updates require synchronization.
  Lower to existing integer operations and ordinary struct storage where possible.
  Handle full-width fields without shifting by the word width.

### Arithmetic, proofs and generics

In the first proposal widths qualify fields only. Signed reads sign-extend to
`Int` through 32 bits and `Long` above, unsigned reads zero-extend to `UInt` or
`ULong`. Arithmetic follows the carrier's normal semantics. A store checks the
destination range before modifying memory. Reject out-of-range literals, allow
explicit truncation for encoders, and elide checks when proved. Decide the exact
failure API before implementation.

For an `Int13` load the solver knows −4096 ≤ x ≤ 4095 from extraction alone,
including for arbitrary native bytes. Adding one can produce 4096. The original
range alone cannot discharge the store. A guard x < 4095 suffices for that
calculation on the same captured value. Follow [proofs](proofs.md) for machine
overflow, alias invalidation and non-tearing reads. A checked conversion is an
ordinary operation. A failed proof obligation in a contract remains a compile
error. Never infer a cross-field invariant from raw memory or across mutation.

`List<Operand>` uses an ordinary value type. Under this proposal `List<Int13>`
is rejected, since there is no standalone 13-bit type. Use a named single-field
wrapper for a range-checked element or a dedicated packed collection for dense
bit streams. Sixteen-bit element stride and thirteen bits per element have
different indexing and borrowing rules.

Keep `Int`, `Long` and existing unsigned names working. Consider `Int32` and
`Int64` as aliases with identical type identity, overloads and generic instances.
Removing `Long` would be a separate migration. Before introducing first-class
widths, settle arithmetic promotion and overflow, literal inference, nullable and
boxed layout, ABI, reflection, generic sharing and array stride. Reserve no new
global type names without checking source compatibility.

### Numeric enums and flags

[Immortal enum classes](objects.md) have object semantics even when storage is
flattened. Add a separate integer-backed value form for instruction kinds and
a flags form for independent bits. Syntax is open. Proposed semantics:

| Kind | Validity at a raw input boundary | Operations |
|---|---|---|
| Closed numeric enum | Validate membership, including holes, before exhaustive matching | Typed equality, explicit integer conversion, exhaustive match |
| Flags | Specify allowed mask, accept zero and combinations, reject unknown bits in checked decoding | Union, intersection, removal, containment and complement within the mask |

Check tag and mask fit at declaration time. Keep unknown external bits as raw
integers until decoded. Decide zero initialization for enums without a zero case
before allowing default-filled arrays. A raw view cannot promise a valid enum
merely because its bits fit. Test sparse tags, invalid native bytes and complement.

## 3. Borrowing and arenas

The [scoped types plan](scoped-plan.md) sequences the language work.
[Scoped structs and classes](lifetimes.md) support value copies and shared
identity respectively. Managed fields require GC-visible frame storage.
[Reusable arenas](allocators.md) lend a fresh region per scope and never
contain managed references. Keep output storage independent of scratch.

```kotlin
// Sketch. Each iteration reuses the backing memory.
for (method in methods) {
    arena.scope {
        val graph = buildGraph(method)
        emit(graph, output)
    }
}
```

## 4. Task context and allocation effects

Prefer [inferred region arguments](context.md) supplied by lexical scopes.
Coordinate inherited task context with green threads. The JIT entry point can
receive scratch directly from the runtime without a scheduler dependency.

Explore a checked **no managed allocation** effect. The name `NoGc` could also
suggest no safepoints or no collector activity elsewhere, both stronger claims.
Define these separately. Reuse [effect inference](proofs.md) and its call-path
diagnostics, auditing implicit boxing, closures, initialization, faults, indirect
targets and native helpers. Treat unknown callees conservatively. An identity-based
purity test alone cannot establish this property. Permit explicit arena allocation
under this effect. A freestanding build must additionally reject unavailable
runtime services, even when they allocate nothing.

## 5. Projects and runtime boundary

Split the current compiler project independently of AOT. Proposed project roots
under `compiler/` each own a manifest and private implementation.

| Project | Responsibility |
|---|---|
| `common/` | Opcode specification, operand properties and representation-independent semantics |
| `ir/` | Compiler-owned typed IR, construction and printing |
| `frontend/` | Syntax, semantic analysis and lowering into compiler IR |
| `image/` | Encoding, linking and verification of compiler IR |
| `tooling/`, `cli/` | Editor services and command orchestration respectively |
| `asm/x64/` | Standalone host encoder, labels and fixups |
| `jit/` | Private quickened views, baseline, SSA, optimization, allocation and code generation |

Extract acyclic leaves first. Generate consistent definitions from one opcode
specification, starting from [ops.def](../../src/ir/ops.def). Update the recursive
source roots, bootstrap build, manifest checker and [architecture](../architecture.md)
as projects move. Check that the JIT dependency graph excludes the frontend,
compiler IR, CLI and tooling before link-time dead-code elimination. Measure the
retained subset of std after linking. Keep useful allocation-free helpers.

**Defer the exact native interface.** The current VM owns quickened bodies,
method tables and per-instantiation reference maps. The moving collector needs
accurate roots, layouts, barriers and safepoint state. It does not require Kit
to mirror C++ containers. Compare copying compact records with borrowing bounded
views once lifetime rules exist. Preserve exact generic identity even when code
is shared. Never retain a movable application address across a safepoint.

Have the runtime install code, resolve symbolic relocations and manage executable
memory. Return bytes, fixups, handler offsets and, where required, OSR and deopt
metadata. Use the same result for live compilation and image writing. A managed
prototype may use a separate VM and heap. A freestanding JIT could take explicit
scratch and output buffers and run without a second VM. Measure startup and
memory before choosing the intermediate arrangement.

## 6. Delivery and bootstrap

| Stage | What changes | Exit test |
|---|---|---|
| Existing precompilation | Use [T0 image support](../../src/jit/share/lifecycle.cpp) and the C++ JIT to develop the Kit encoder and baseline | Compare decoded operands and execution with AsmJit and run VM outcomes through both backends |
| Complete precompiled image | Close over initializers, generic instantiations, dispatch, helpers and cold failure paths of the JIT itself | Reject missing code at build time and trap any attempt to dynamically compile the JIT during tests |
| T2 image | Emit non-speculative optimized code, record its tier and restore it correctly on load | Run the compiler and JIT without self-tiering or speculative fallback, compare T0 outcomes |
| Native AOT | Emit host objects with platform relocations, native entry points and explicit runtime imports | Link the JIT into the host runtime and audit imports and initialization |
| Freestanding AOT | Remove reliance on a managed JIT heap, VM initialization and dynamic specialization | Run the linked entry with only declared host services and caller-owned storage |

Complete coverage applies to the JIT implementation. It can still compile new
application bodies. Closed generic instances or shared implementations with
prebuilt dictionaries are fine. Native linking alone does not remove GC or VM
dependencies. Avoid making general freestanding support a prerequisite for T2.

Port tiering, profiling, OSR, deoptimization, SSA and inlining incrementally
against the [existing invariants](../../src/jit/README.md). Check GC safety at
calls and faults, handler entry and shared generic dispatch. Inventory AsmJit
uses outside body emission, including entry, binding and unwind stubs and code
installation. Replace these before dropping the dependency.

Use [observability's .kprof](observability.md) for JIT training separately from
application profiles. Train on compiler builds, the JIT itself and varied
applications. Match profiles to image, closed body and site identities. Test on
held-out workloads. Use profiles to guide T2 inlining and layout without requiring
T3 speculation. Keep profiles as build inputs unless a runtime consumer needs them.

**Bootstrap without a permanent C++ JIT.** Pin the last working C++ toolchain
revision and document the compatible intermediate revisions needed to rebuild
from source. It produces the first Kit JIT seed. Pair the compiler image seed
with a host-specific JIT artifact and matching runtime ABI. Reject incompatible
pairs before execution. A normal build uses the previous pair to build the
current compiler and JIT, relinks or repackages the runtime, then repeats using
the new pair. Compare deterministic compiler images and normalized JIT code and
relocations with identical inputs and PGO disabled. Verify the historical path
from a clean checkout before removing the C++ JIT. Promote compatible seeds
together. Each supported host needs its own initial native bootstrap path.
