# Native pointer implementation plan

**Proposed.** The [pointer design](pointers.md) defines the behavior.
The [roadmap](../roadmap.md) tracks delivery under C interop. Keep managed
ownership internal until explicit destruction and GC fallback both pass.

## P1. Establish typed borrowing

Add single-object pointer types to semantic checking, IR, verification and
host lowering. Check native layout, nullability and write permission. Lower
scalar `.value` and struct fields. Keep opaque `NativePtr` bindings compatible.
Start with stable native fixtures. Gate temporary loans on the non-escape
checks in the [scoped plan](scoped-plan.md).

**Acceptance.** Compare reads and writes with a C fixture, including a struct
field named `value`. Reject arithmetic, indexing, address-taking, managed
payloads, unproven escapes, writes through read-only pointers and forged IR.

## P2. Register owned results

Choose binding syntax and encode the destructor symbol and ABI in image
metadata. Resolve and validate it before calling the factory. Extend the
[native binding pipeline](../changes.md) and exercise the linked executable
in [native_project.sh](../../tests/native_project.sh). Define the owner layout,
weak discovery and queue reservation together. Ensure rollback even if
wrapper allocation fails after C has returned an owned result.

**Acceptance.** Use a native fixture with a destruction counter per allocation.
Check null results, missing or mismatched symbols, registration failure,
alias copies and mutable-to-read-only conversion. Verify image reload resolves
symbols afresh. No transfer may create two cleanup obligations.

## P3. Implement synchronous free and protected access

Implement the [state transitions](pointers.md#synchronous-destruction) and
coordinate them with access acquisition. Root owners through protected loads,
stores, native calls and destruction. Release loans on error and exceptional
exits. Keep destruction outside collector and owner locks.

**Acceptance.** Block a test destructor on a latch. Check that the owner is
Freeing, new accesses fail and neither the initiating call nor a competing
free returns successfully until the latch opens. Verify Freed, one destructor
call and idempotent subsequent frees. Race a borrow against free in both
orders. Rejected free leaves the owner usable. Test recursive rejection and
GC progress while waiting. Use native test threads before Kit tasks exist.

## P4. Reclaim unreachable owners

Integrate weak discovery with both collectors. Transfer obligations to
pre-reserved native storage before dead wrappers disappear. Dispatch after
the pause, drain on shutdown and retain destructor code until completion.
Extend heap verification and byte accounting for pending work.

**Acceptance.** Force evacuation and compaction with live aliases and with
a last-use loan. Drop all aliases, then block the worker inside the destructor.
Verify the mutator resumes and another collection completes before unblocking
cleanup. Check repeated collections, explicit free followed by GC, a backlog
of dead owners and VM shutdown with queued and live resources. Count exactly
one completed destruction per transfer. Run full GC stress for collector and
root changes.

## P5. Expose bounded native sequences

Build typed `NativeArray<T>` and scoped span borrowing on the same access
protocol once [spans](spans.md) and scoped callbacks are available. Validate
element layout, initialization, alignment and allocation size. Keep the
existing `NativeBuffer` API compatible.

**Acceptance.** Reject escaping slices and element borrows. Test empty arrays,
overflow, alias free during iteration and successful free after exceptional
exit. Inspect generated loops for one lifetime acquisition per borrow and
measure direct access versus bulk access before tuning.
