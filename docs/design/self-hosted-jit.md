# A JIT written in Kit

**Design draft, 2026-12-18.** The first work is language design. Examples illustrate
proposals and are not accepted syntax today. The [roadmap](../roadmap.md) owns priority.

**Agreed direction.** Split the compiler into projects independently of the JIT.
Write the assembler and JIT in Kit for the host architecture only. Keep the compiler
and JIT free to choose different data layouts. Start with today's precompilation,
then add non-speculative T2 precompilation, native AOT and eventually freestanding
AOT. Retire the C++ JIT. Reuse the planned profile format.

**Still open.** Integer naming, layouts wider than one word, enum syntax, lifetime
rules, task context, allocation effects and the VM boundary below are proposals.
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

Build on [structs and byrefs](../language/structs.md), [spans](../internals/memory.md#ref-structs)
and [native buffers](c-interop.md). Today local byrefs and byte views allow a
prototype using offsets into a NativeBuffer. A managed wrapper still owns that
buffer. Full ref structs and scoped escape checking remain language work.

Prefer a library API with ordinary calls. No dedicated arena block syntax is
proposed. A caller supplies scratch and separate output storage.

```kotlin
// Sketch. The caller owns both allocations.
fun encode(input: ReadOnlySpan<Op>, scratch: Arena, output: CodeBuffer) {
    val labels = scratch.alloc<Label>(input.length)
    // Resolve labels locally. Publish offsets or copied bytes into output.
}
```

1. Define a transitive unmanaged constraint and size/alignment queries for closed
   types. Exclude managed references and borrowed views from raw arena elements.
   Validate alignment, count multiplication, end offsets and exhaustion. Define
   initialization before allowing typed reads. Reference-free alone does not
   imply every bit pattern is a valid value.
2. Tie views to their owner and scope. A derived slice cannot outlive its source.
   Reject storing scratch views in heap fields, boxes, escaping closures, child
   tasks or longer-lived results. A returned input slice may borrow the caller's
   lifetime. A result cannot borrow a local arena.
3. Keep chunks stationary during growth. Give an owning scope exclusive authority
   to release, close or rewind. A borrowed allocator can allocate but cannot reset.
   A nested scope may rewind only once its derived views are dead. Prevent reset
   through another alias too. Stack-only ref structs alone cannot enforce this.
4. Test failure and cancellation paths as well as success. A stale span after
   reset, a returned scratch slice and a captured span crossing task boundaries
   must fail checking. Growth must preserve prior views. Reclaim scratch on every
   exit and retain valid output after release.

Open choice: lexical regions with scoped callbacks versus explicit lifetime
parameters for APIs returning borrows. Start by specifying the accepted and
rejected examples above. A callback implementation must avoid allocating a
closure on a path advertised as allocation-free.

### Scoped values and scoped identity

Consider making `scoped` the common lifetime vocabulary. Separate three questions:
does assignment copy a value or alias an object, where does storage come from,
and how far may a reference travel? A byref to a variable is still useful for
in-place mutation regardless of the declaration syntax.

| Proposed form | Assignment | Example | Lifetime |
|---|---|---|---|
| `ref` local or parameter | Aliases an existing storage location | Update a caller's cursor | Bounded by the borrowed location |
| `scoped struct` | Copies the value, including any borrowed views | Span, instruction reader | Bounded by all embedded borrows |
| `scoped class` | Copies a reference with shared identity | Arena cursor, mutable encoder | Bounded by the object's region and its borrows |

Try `scoped struct` as the spelling for the planned ref-struct semantics. Compare
it with keeping `ref struct` and using `scoped` only for parameter escape promises.
Do not introduce two equivalent value categories. A scoped class would add a
distinct capability. Copying an arena's bump cursor by value can hand out the
same bytes twice. Aliasing one cursor lets two helpers advance it consistently.

```kotlin
// Sketch. Both helpers advance the same state.
scoped class Cursor(var next: Int)
scoped struct Window(val bytes: Span<UByte>)

fun reserve(cursor: Cursor, count: Int) {
    // Update cursor.next after checking capacity.
}
```

Prototype this example with a struct passed by ref first. Adopt scoped classes
if shared identity simplifies real APIs enough to justify region-aware references.
For a first design, construct them in a lexical region, forbid conversion to an
unrestricted object or interface, and allow links only to objects guaranteed to
outlive the link. Reject returning a local cursor or saving it in an ordinary
class. A caller-owned cursor may be passed through a helper without extending
its lifetime. Decide whether to support cycles, inheritance and managed fields.
Managed fields in non-heap storage require GC root tracking.

A scoped declaration alone gives no promise of stack placement, zero allocation
or unique ownership. Require an explicit storage policy for freestanding code.
Even two aliases in one region can invalidate each other's views by resetting
a cursor. Keep rewind authority separate from shared allocation access.

## 4. Task context and allocation effects

Design alongside green threads. Explore a task-owned context with inherited
bindings for a default allocator, task-local values, cancellation and deadlines.
A derived context shadows selected bindings and leaves the parent unchanged.
Use a snapshot of bindings at spawn, propagate parent cancellation downward and
cap child deadlines at the parent's. Restore the previous context on every exit.
Suspension and migration preserve context with the task, independent of OS thread.

Inheritance of a binding does not extend the lifetime of its target. A detached
child must receive a long-lived allocator or its own scratch space. A scoped
child may borrow only if joined before release and access is safe. Keep scratch
explicit at the JIT entry point. Test sibling isolation, cancellation during a
nested override and attempted inheritance of a stack-backed allocator. Decide
which bindings are implicit, how keys are typed and whether context lookup can
allocate before standardizing the API.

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
