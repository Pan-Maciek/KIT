# Structs: open decisions

Status: partly implemented; the open decisions are in §4–§9. What ships is documented in
[reference.md §8](../language/reference.md#8-structs-c-style-value-types) and
[ir.md](../internals/ir.md#structs-and-byrefs). Sections 1–3 of the earlier plan described shipped
behavior and are not repeated here.

Keep values inline, keep managed byrefs, and keep one generic IR body. **The closed type
determines storage. The operation determines whether a value needs a box.** Implementing
a trait, using a generic collection, or passing a value to a generic function should
not by itself allocate a box.

The current layout contract is explicit in `StructInfo` and the image: size 1–4096 bytes,
alignment 1, 2, 4 or 8, and an offset for each field. The compiler computes sequential layouts
(`layoutStruct` in [SemaStructLayout.kit](../../compiler/frontend/sema/SemaStructLayout.kit)) or accepts explicit
offsets. The verifier checks bounds and rejects recursive containment. See
[IR declarations](../../src/ir/ir.h), [verification](../../compiler/image/verify/VerifyModule.kit) and
[image encoding](../../src/image/image.cpp).

## 4. Boxing: verified metadata, ordinary IR operations

A box class carries `box TYPE FIELD` ([IR](../internals/ir.md#structs-and-byrefs)), for structs and
primitives. The verifier checks the pairing, the parent, the single payload field, and that nothing
extends a box.

**Decision:** keep `new` + `field.store.t`, `is.type`, and checked `cast` + `field.load.t`.
Do not introduce `box`/`unbox` opcodes. Keep the generated class under `ValueType` and
give the IR an explicit, verifiable association between the value type and its box.

Open:

1. Use this link for reflection, type tests, generic conversions and JIT recognition.
   Preserve allocation identity, null and wrong-type failures and copy-out semantics.
   Elide a box only when its identity, escape and effects cannot be observed. Emitting
   a wrapper declaration is not itself a runtime allocation.
2. A future conversion from an open `T` needs a representable generic target. Resolve
   the associated wrapper through the closed descriptor, e.g. in a generic helper
   specialized by the VM. Do not manufacture a class name from `T` or silently treat
   a struct as `ref<Any>`. Unconstrained `T` to `Any` is not supported.

### Can a boxed method mutate the payload?

**Provisional policy: defensive-copy semantics.** `equals` and `hashCode` run on copies, but the
current `toString` receives a byref to the field, so the example below returns `2`:

```kotlin
struct P(var x: Int) {
    override fun toString(): String { x++; return "P" }
}
fun main(): Int {
    val a: Any = P(1)
    val b = a
    b.toString()
    return (a as P).x
}
```

Under the proposed rule it returns `1`: a boxed call cannot change the stored struct
through `this`. Apply the same rule to future boxed trait calls. Start with a local
copy for potentially mutating methods. Permit direct readonly access when the compiler
can prove no receiver write or writable alias escapes. This is a shallow value copy,
not a clone of objects the struct may reference. It does not change ordinary mutable
struct calls. Confirm the policy before exposing mutable trait methods on boxes.

Tests to add: two separately allocated boxes versus two aliases, equality and hash consistency,
copy-out, wrong-type and null casts, and the example above. Compare allocations when
inserting a point into `ArrayList<Point>` and `ArrayList<Any>`.

## 5. Reified generics and constrained calls

**Decision:** `T : Any` stays rejected. A struct can *convert* to `Any`; that does
not make the inline type a subtype of `ref<Any>` or satisfy a reference-only constraint.
A trait constraint, in contrast, must eventually permit an unboxed implementation.

A bound currently implies reference storage: [ParamType.isRef](../../compiler/frontend/sema/Types.kit),
[storageSuffixOf](../../compiler/frontend/lowering/LowerTypes.kit) and the verifier's reference and storage-class
checks assume it. Simply admitting a struct at bound checking would select `.ref` operations and dispatch
through a nonexistent object header.

- Separate the constraint "implements `I`" from the representation "known reference".
  Audit subtyping, null operations, storage suffixes, receiver checks and GC maps
  together. A possibly-inline `T` uses width-neutral operations, even when bounded.
- Generalize `call.t` beyond equality and hashing. Verify the method against the bound,
  then resolve the closed implementation during [VM quickening](../../src/vm/vm.cpp).
  For a struct, call the implementation directly with a byref to the appropriate place
  or copy. For a class, use ordinary dispatch. Passing a value to a parameter of actual
  trait type is a separate boxing conversion. Preserve by-value parameter semantics.
- Keep one open IR body. `FnBody` already specializes frame storage, root maps, offsets
  and calls per instantiation. The generic context selects a body; it is not an extra
  value slot. Keep this model for generic structs. Share machine code only where the ABI,
  root maps and operations agree, or a runtime context supplies the differences.

Test one constrained function with both a class and a struct. Check for zero boxes on
the constrained value path, one at an escaping trait conversion, and no writes back
to a caller's by-value argument. Include a mutating receiver and a readonly receiver.

## 6. Internal calling convention and JIT

The managed ABI is not the platform C ABI. [FrameBody](../../src/vm/task.h) reserves one
slot per IR register, followed by packed wide storage rounded to eight-byte slots.
The next window begins at `regs + frame_slots`, **not** `regs + fn.regs.size()`.
`pass_arg` and `take_result` in [calls.cpp](../../src/jit/cpu/x64/calls.cpp), together with
`prologue_wide` and `emit_wide` in [wide.cpp](../../src/jit/cpu/x64/wide.cpp), implement these rules:

- Scalars occupy incoming slots directly. A wide argument uses one incoming pointer
  slot; the callee copies the bytes to its own storage. Copying a byref copies the
  two-word alias, not its target. Direct, virtual, trait and closure calls agree.
- A struct result returns in `rax` as an address into the callee's just-popped task
  window. This works because the backing storage stays mapped and the caller immediately
  copies it. No safepoint, reentry or window reuse may intervene. It is not a general
  byref return. `Vm::call` and `extern` signatures do not accept wide arguments or results.
- Copies between private frame slots may include rounding. Copies to or from fields,
  array elements and byte views must use the exact byte size, including unaligned views.

**Proposal:** use a caller-owned result temporary for large or GC-bearing results,
rooted and initialized before any safepoint. Do not forward a destination that might
alias a live argument. Benchmark register passing and return for small reference-free
values before changing the ABI. Keep host and native marshalling a separate decision.
Exercise 1, 8, 12, 24 and 4096-byte values, recursion, ignored results, destination
aliasing, all call forms, and GC stress.

### Optimization plan

Wide bodies use the template emitter. They can still profile, promote, speculate and
enter loops via OSR. They currently skip the [inliner](../../src/jit/inliner.cpp),
[SSA views](../../src/jit/ssa.cpp) and loop pinning. A hot loop that produces the right answer
does not prove that scalar replacement happened.

1. Bound code growth for copies and zeroing. At 4096 bytes `copy_bytes` emits 512
   load/store pairs; `prologue_wide` also zeroes storage it will immediately overwrite.
   Measure a short inline sequence against a loop or helper. Never expose uninitialized
   reference slots to the GC.
2. Recognize nonescaping `ref.local` → `ref.field` → `ref.load`/`ref.store` chains.
   Ordinary `p.x` already takes an address, so "never address-taken" alone misses it.
   Promote independent fields to SSA values first, for nonoverlapping, reference-free
   locals. Materialize memory for aliases, unknown calls, raw views and overlapping
   layouts. This needs no new persisted field opcodes.
3. Preserve the mappings needed to reconstruct packed values and byref bases on OSR,
   deopt and safepoints. Enable transformations per supported body, not by deleting
   every `has_wide()` guard. Test a scalarized point loop, an overlay that must stay
   coherent, and deopt after mutation. Check per-body generated code and code size.

## 7. Managed fields, defaults and spans

**Decision:** `Array<S>(n)` without an initializer is legal only if all-zero bytes
represent a valid `S`, recursively, after substitution. A non-null `String` field
requires an initializer. Do not run an implicit constructor or expose null as a
non-null value. Apply this rule to `default`, nested structs and generic allocation.
An open definition needs proof of zero validity or an explicit initializer.

Open: the generic storage audit. `allocArray<T>` and `defaultValue<T>` in
[List](../../std/kit/collection/List.kit), [Set](../../std/kit/collection/Set.kit) and
[Map](../../std/kit/collection/Map.kit) with a reference-bearing `T` can still expose cleared slots.
Spare capacity and deleted slots should use a storage-clear operation or optional storage.

For `Span<T>` and `ReadOnlySpan<T>`, keep `(base, offset)` and add length in the
stdlib. First support substitution and verification of `byref<T>` for open and managed
element types, including image round trips. Add readonly access, `ref`/`inout` parameters,
checked lifetime rules and `ref.add` before relaxing the byref return restrictions.
Distinguish caller- or heap-derived aliases from frame-local ones. A stack-only value cannot
be boxed, captured or stored in a normal object or array. Keep raw native addresses
separate from checked managed views. Test valid slices across GC, readonly writes and
attempts to return a slice of a local. No `span.*` opcodes are needed.

## 8. Optionals and future unions

**Overlapping fields.** Explicit `@FieldOffset` values can overlap, and there is no active case.
The constructor stores every field in declaration order, so later writes win. Default equality and
hashing visit all declared fields. A write through one projection can change any overlapping
projection, including a `val`. Do not optimize those fields as independent, or infer an active case
from the bytes.

**`Point?`** is an optional struct ([IR spec](../internals/ir.md#optional-values)): inline and never
boxed, with its presence byte in padding where the struct has some. Nested optionals flatten during
substitution. `T?` with a struct argument, `HashMap<K, Point>.get`, `as? Point` and `p?.field` all give one.

- A struct inside a `Point?` is written like any other, wherever the `Point?` is stored writably (a
  `var` local or property, an `Array` element): `p.x = 1` after `p != null`, `p!!.x = 1`, `p?.bump()`
  change `p`. Through a `val` it is a copy, as for a `val` struct. There is no `ref var` to it.
- `==` compares presence first, then as the struct does; `hashOf` of an absent value is 0. A template
  prints `null` for it.
- Struct fields and top-level properties can be `Point?` (or `Int?`). A top-level struct or optional
  lives in a one-element array, which gives it a place to take references into.
- When struct fields may hold references, absence must clear them.

**Future possibility, not a scheduled language feature:** safe tagged unions. Keep
syntax and nominal versus structural identity open. They are separate from the
[error model](errors.md). Preserve these requirements:

- Describe the closed cases and payload layouts. Represent construction, tag inspection
  and checked or proven projection in the IR. Lower dispatch to `switch` where suitable.
  Define whether a zero tag is valid; check exhaustiveness and invalid projections.
- Compare and hash the tag and active payload only. Equal bytes under different tags need
  not mean equal values. Optional flattening is not a general union rule.
- Start with reference-free payloads, or disjoint, fixed GC-visible reference slots
  cleared when inactive. Never scan scalar bytes as references. A tag-dependent GC map
  would also need a protocol for changing cases during collection. Do not allow an
  alias into one payload to survive replacement by another case.

## 9. Remaining work

Shipped slices are summarized in [roadmap.md](../roadmap.md); the items below are still open.

1. **Metadata and boxing:** settle the boxed-mutation policy (§4) and lock it down with alias tests.
   Add the box link to reflection, type tests and JIT recognition (§4, step 1).
2. **Generics:** split trait constraints from reference storage, and generalize `call.t` (§5).
3. **Managed values and spans:** the generic storage audit, rooted caller-owned result passing (§6),
   `ref`/`inout` parameters, `readonly struct`, `ref struct`, spans, `StringView`, and tuple migration (§7).
4. **Parallel JIT work:** measure copy and zero costs, and implement scalar replacement (SROA) for
   nonescaping `ref.local` → `ref.field` chains (§6).

When a slice ships, record it in [ir.md](../internals/ir.md), [memory.md](../internals/memory.md)
and [jit.md](../internals/jit.md), and mark it in [roadmap.md](../roadmap.md).
