# Scoped types implementation plan

**Proposed sequence.** No phase is implemented by this document. The
[roadmap](../roadmap.md) owns overall priority. The specifications are
[lifetimes](lifetimes.md), [references and spans](spans.md), [allocators](allocators.md) and [context](context.md).
Each phase includes its acceptance checks. Keep incomplete features out of
production compiler sources until the bootstrap seed supports them.

## S1. Define the verification boundary

The [verification boundary](lifetimes.md#verification-boundary) records the current trace, proposed checks and fixtures.

Trace a local byref through `compiler/sema/`, lowering, image encoding and
`compiler/verify/`. Specify region origins, joins, field destinations and
function summaries alongside [IR](../internals/ir.md) and [proofs](proofs.md).
Decide which facts the verifier reconstructs and which require image metadata.
Define compatibility for old images, library interfaces and recursive calls.

**Exit:** fixtures cover a legal returned slice, a local escape and a store
through an alias. The verifier design explains how a forged summary or dropped
region boundary is detected before code generation.

## S2. Scoped values and contracts

Add declaration parsing, formatting, scoped struct checking and the required
byref parameter and result support. Implement lexical constraints and diagnostic
paths. Infer simple return dependencies. Check explicit borrow and outlives
contracts for complex APIs. Carry summaries across modules and verify lowered
operations. Start with concrete types before admitting generic containers.

**Exit:** add positive cases in `tests/language/`, negatives in
`tests/diagnostics/` and malformed IR cases in `tests/verify/`. Include
multiple possible origins, an unused short-lived search pattern, hidden
captures, boxing, separate compilation and a lying contract.

## S3. Scoped identity and GC-visible frames

Implement bounded headerless frame-backed scoped classes with static dispatch and preserve alias identity.
Compute transitive managed layouts, emit frame roots and audit safepoints in
every tier. Implement the minimum span and string view operations needed to
exercise interior access. Keep scalar replacement optional.

**Exit:** test shared mutation and cycles, reject a short-lived link through
an alias, and force relocation while a parser and a string view remain live.
Verify both observe updated references across calls and tier changes. Measure
frame costs before settling large-object policy. Run full GC stress for root
or barrier changes.

## S4. Reusable regions

Build the native owner and scoped allocation capability, checked layout queries,
fixed capacity and unwind-safe checkpoints. Start with a trusted internal
scope operation and inline callbacks. Check arena eligibility after generic
substitution. Keep construction behind test fixtures until S5 supplies contexts.

**Exit:** exercise exact capacity, overflow, alignment, allocation-free exhaustion, repeated reuse,
aliased close, nested rewind, early return and faults. Check retained capacity
and surviving outer data. Reject managed fields, escaping results and writes
from child to parent. Test cancellation once tasks support it.

## S5. Inferred region arguments

Implement [lexical providers and context inference](context.md) across calls
and constructors. Test field shadowing, reassignment, duplicate providers,
context-free fallback, overload ranking and ties.
Lower to ordinary arguments and expose library `arena.scope`. Include inferred
requirements in interface hashes, verifier checks and tooling. Keep general
task context independent of the static implementation.

**Exit:** compare a fresh factory, a borrow and a forwarding call across module
boundaries. Check missing providers and recursive diagnostics. Verify no hidden
task lookup or managed closure allocation on the encoder path.

## S6. Validate with the JIT workload

Build the [encoder workload](self-hosted-jit.md#1-design-the-language-against-a-small-workload)
using two lifetimes for output and scratch. Compare bytes, relocations and
execution with the existing backend. Measure throughput, peak frame and arena
usage, managed allocations and reuse over many methods. Include a large graph
and deep calls. Use those results to decide frame limits, scratch capacity budgets
and which generic features to prioritize. Defer freestanding certification to
the separate JIT delivery plan.

For each implementation batch use focused Debug regressions followed by the
repository check tier. Verify fixed-point bootstrap and promote a compatible
seed before depending on new features in the compiler or driver. Update the
[change recipes](../changes.md) when implementation responsibilities move.
