# Structs: implementation review and repair plan

Status: **plan**, 2026-12-12; S1–S4 fixed 2026-12-14. Reviewed the first P4 slice (`fcb5a59` through `99ef0b1`).
[Language](language.md#supported-subset) and [IR](../internals/ir.md#structs-and-byrefs) describe what ships;
this note records the problems to fix and the decisions for [P4 and P5](../design/ir-v2.md#phases).
The examples in §2 and §4 reproduce on `dc3ce9a` with the x86-64 JIT under Rosetta 2.

Keep values inline, keep managed byrefs, and keep one generic IR body. **The closed type
determines storage. The operation determines whether a value needs a box.** Implementing
an interface, using a generic collection, or passing a value to a generic function should
not by itself allocate a box.

## 1. What works today

For `struct Point(var x: Int, var y: Int)`:

- A local, a class field and an `Array<Point>` element all use the same eight bytes.
  A struct can contain other structs and references. `mov`, assignment, arguments,
  results and whole-value loads/stores copy the value. A `val` captured by a closure is a
  copy; a captured `var` lives in a shared `__kit_cell<Point>`. That cell is not an `Any` box.
- `ref var p = points[i]` aliases the element. A byref is a GC-tracked base plus a byte
  offset, or a null base plus an absolute address in the non-moving task stack. The GC
  can move the array without invalidating the alias. Never keep a computed heap address
  across a safepoint.
- `ArrayList<Point>` stores points inline in its backing array. `list[i]` returns a copy.
  `HashSet<Point>` uses `call.t Any::equals` and `call.t Any::hashCode` without boxing.
  The VM resolves these to field-wise operations or direct calls to custom functions.
  Field-wise comparison ignores padding, treats NaNs as equal and respects nested overrides.
- `ArrayList<Any>` stores references. Adding a `Point` allocates a fresh `Point.__box`
  under `ValueType` and copies the value into it. Assigning that reference to another
  variable shares the box. `is Point` tests the box; `as Point` and smart casts copy out.
- A struct **as a type argument** works. A **generic struct declaration** does not.
  Similarly, a class implementing `Maker<Point>` can receive and return points; this
  does not mean `Point` can itself implement `Maker` or satisfy an interface bound.

The current layout contract is explicit in `StructInfo` and the image: size 1–4096 bytes,
alignment 1, 2, 4 or 8, and an offset for each field. kitc computes sequential layouts
or accepts explicit offsets. The verifier checks bounds and rejects recursive containment.
See [layoutStruct](../../compiler/sema/Sema.k), [IR declarations](../../src/ir/ir.h),
[verification](../../compiler/verify/VerifyModule.k) and [image encoding](../../src/image/image.cpp).

## 2. Correctness fixes first

**Done 2026-12-14:** S1–S4 are fixed, with regressions in
[structs.cpp](../../tests/integration/structs.cpp) (`struct_lang_arguments_snapshot_before_writes`,
`struct_lang_smart_cast_copies_are_values`, `struct_lang_when_uses_generic_equality`,
`struct_lang_when_type_tests`). How each was fixed:

- **S1:** a method call on a struct stored in place (`isMutablePlace` of the receiver,
  which includes `ref var` aliases) marks the call as mutating, so `lowerOperands`
  and `lowerLhs` save earlier by-value reads.
- **S2:** `isMutablePlace` treats a local as writable struct storage only when its
  declared type is the struct or `P?`. A local smart-cast from `Any`, `ValueType` or `T`
  is a value: assignment, `++` and `ref var` are rejected in the checker, so lowering
  never takes the address of the unboxed temporary.
- **S3:** binary `==` and `when` value conditions share `genEqualTo` in `Lower.k`. The
  reachability pass marks `Any` for a `when` over a type parameter.
- **S4:** `is`, `as` and `when` branches share `checkTypeTest`. A `when` over a local
  narrowed from a box tests the box itself (`WhenExpr.testBox`) and does not box it again.

The original reports follow.

Each example is a separate `.k` program. Run it with `build/kit run file.k`. Add cases to
[test_structs.cpp](../../tests/integration/structs.cpp) **before** changing the implementation.
Use `run_k` for behavior and `errors_k` for source diagnostics: a verifier failure is
never an acceptable substitute for a source error.

### S1. Snapshot by-value arguments at evaluation time

```kotlin
struct P(var x: Int) {
    fun bump(): Int { x++; return x }
}
fun first(a: P, ignored: Int): Int = a.x
fun main(): Int {
    var p = P(1)
    return first(p, p.bump())
}
```

**Observed: `2`. Expected: `1`.** `lowerOperands` keeps the register for `p` because
`checkMemberCall` propagates mutations from the receiver expression and arguments but
misses the method's own write through `this`. By the time the call copies its arguments,
`p` has changed. Changing the callee's copy convention alone cannot fix this.

**Fix:** conservatively mark calls on writable struct receivers as possible writes,
including calls through aliases. Save earlier by-value reads before evaluating later
mutating expressions in both `lowerOperands` and `lowerLhs`. Do not snapshot the
receiver of an in-place call. Test an alias (`ref var q = p; first(p, q.bump())`),
a nested receiver and `p == p.bumpAndReturn()` where the method returns the changed value.
Check both the saved value and the final state of `p`.

### S2. Reject writes and aliases to smart-cast copies

```kotlin
struct P(var x: Int)
fun main(): Int {
    var a: Any = P(1)
    if (a is P) { a.x = 9; return a.x }
    return 0
}
```

**Observed: accepted, returns `1`. Expected: a source error on `a.x = 9`.** A mutable
reference slot is not writable storage for its unboxed value. `isMutablePlace` accepts
the name because `a` is a `var`, but `structAddr` takes the address of an unboxed
temporary. `ref var q = a` in the same branch can also retain the address of a temporary
that the lowerer puts back into its register pool.

**Fix:** have the checker classify a struct expression as a writable place, a readonly
place or a value, and carry that decision into lowering. Only a writable place permits
assignment or `ref var`. A smart cast from `Any` or `ValueType` is a value even if the
original variable is mutable. Propagate this through nested fields. Test both box types,
`is`, `as`, `when`, nested writes and aliases. `var p = a as P; p.x = 9` must still work
and leave `a` unchanged.

### S3. Use generic equality in `when`

```kotlin
struct P(val x: Int)
fun <T> same(a: T, b: T): Boolean = when (a) {
    b -> true
    else -> false
}
fun main(): Int = if (same(P(1), P(1))) 1 else 0
```

**Observed: the verifier rejects `eq.i32` on `T`. Expected: `1`.** `genWhen` handles
concrete structs but an unbounded `T` falls through to the integer opcode. Verification
precedes instantiation, so the runtime cannot repair this.

**Fix:** share equality selection with binary `==`, including `call.t` for matching
type parameters and structs. Keep `Any` reachable when `when` is the only use of
`call.t`. Test the same function with integers, references, a nested struct and a struct
whose custom equality ignores a field. Check that the subject is evaluated only once.

### S4. Apply the same type-test rules in `when` and `is`

```kotlin
struct P(val x: Int)
fun test(p: P): Boolean = when (p) {
    is P -> true
    else -> false
}
fun main(): Int = if (test(P(1))) 1 else 0
```

**Observed: the verifier rejects `is.type` on `struct<P>` with target `ref<P.__box>`.**
Expected: the same source diagnostic as `p is P` on an unboxed value. `checkWhen`
resolves the target without validating the subject as `checkIs` does.

**Fix:** share operand validation, target compatibility and smart-cast handling. For a
repeated test on a narrowed box use the original reference; do not box a raw subject
just to test it. Preserve single evaluation and distinguish value comparisons from type
patterns. Test `is`/`!is`, null subjects, repeated narrowing and a side-effecting subject.

The relevant paths are in [SemaBody.k](../../compiler/sema/SemaBody.k), [Lower.k](../../compiler/lowering/Lower.k)
and [IR reachability](../../compiler/lowering/Ir.k). Keep the verifier strict in all four fixes.

## 3. One descriptor per closed value type

**Done 2026-12-14 (non-generic structs):** the runtime builds one `ValueLayout`
([layout.h](../../src/runtime/layout.h)) per struct when it loads a module: size,
alignment (the array stride is the size), frame slots, the `S?` layout, the layouts of
struct fields, reference runs, whether zero is valid and the
box class. Frames, captures, equality, hashing and quickening use it instead of
looking structs up by name. A class field of a struct the module does not declare is an
error instead of an `8/8` guess.

**Done 2026-12-14 (generic structs):** `struct Pair<A, B>`. The IR declares
`struct Pair<#A, #B>` without a size or offsets, and the runtime builds a `ValueLayout`
per closed instantiation on first use (sequential, with the closed field types and
offsets), keyed by the interned type like a generic class's MethodTable. kitc and the
verifier compute the same layout where a non-generic struct nests an instantiation.
`ref.load.t`/`ref.store.t` through a `byref<#T>` are quickened per instantiation. A
generic struct always has generated equality and hashing functions, generic in its
parameters, and a generic box class. Image version 26. Explicit layouts, bounds on the
parameters and generic methods of a struct are rejected for now.

Today [TypeTable](../../src/runtime/layout.cpp) builds MethodTables for objects, not inline
values. Struct operations consult the module by name. Frame slots, closure slots, array
stride and field layout are computed in different places. The class-layout overload
without a module even assumes size/alignment `8/8` for an unresolved struct; production
class layout passes the module. Reject missing layout information instead of guessing.

**Plan:** separate the declaration in the IR from a cached closed value descriptor.
The descriptor is runtime metadata, not a heap object or a header on each value. Include:

- Nominal definition and closed arguments; size, alignment, array stride, field offsets
  and the number of rounded frame slots.
- Reference offsets/runs, whether zero is a valid value, whether the type is stack-only,
  and which copies require barriers or can use raw bytes.
- Equality, hashing, formatting and interface targets, plus the optional link to the
  corresponding box MethodTable.

Preserve fixed offsets for existing structs and binary formats. For generic structs,
encode type parameters, symbolic field types and layout policy in the IR and image.
Substitute before laying out fields, validate size/alignment and by-value recursion,
then cache the result like a generic class layout. Start with sequential generic layouts;
do not assume explicit offsets are valid for every substitution. Keep existing limits
unless changed separately. A physical layout may be shared; two nominal types with
identical bytes must still fail each other's unbox checks.

Test `Pair<Byte, Long>` and `Pair<Point, Point>` in fields, arrays, frames and captures;
add reference-bearing arguments after §7. Round-trip text and images, verify linked
module parts and reject invalid closed layouts. Version the image when the encoding changes.

## 4. Boxing: verified metadata, ordinary IR operations

**Steps 1 and 2 done 2026-12-14:** a box class carries `box TYPE FIELD`
([IR](../internals/ir.md#structs-and-byrefs), image version 25), for structs and
primitives. kitc emits it, the linker carries it, the verifier checks the pairing, the
parent, the single payload field and that nothing extends a box, and `link()` resolves
`StructInfo::box_class`. Cast errors name the boxed value through the link. Steps 3–4
and the mutation policy below are still open.

**Decision:** keep `new` + `field.store.t`, `is.type`, and checked `cast` + `field.load.t`.
Do not introduce `box`/`unbox` opcodes. Keep the generated class under `ValueType` and
give the IR an explicit, verifiable association between the value type and its box.
This replaces the older proposal that a box uses the inline struct's own MethodTable.

1. Emit the association from `boxClass` in [StructLowering.k](../../compiler/lowering/StructLowering.k). Record the
   payload field explicitly. Preserve it through parsing, printing, linking and images.
   Resolve it for the exact closed type; do not infer it from the `.__box` suffix.
2. Verify a unique pairing, the expected superclass, the exact payload type and the
   forwarding signatures. Prevent a subclass or a lookalike class from passing for
   another value's box. Reject inconsistent metadata at link/verification time.
3. Use this link for reflection, type tests, generic conversions and JIT recognition.
   Preserve allocation identity, null and wrong-type failures and copy-out semantics.
   Elide a box only when its identity, escape and effects cannot be observed. Emitting
   a wrapper declaration is not itself a runtime allocation.
4. A future conversion from an open `T` needs a representable generic target. Resolve
   the associated wrapper through the closed descriptor, e.g. in a generic helper
   specialized by the VM. Do not manufacture a class name from `T` or silently treat
   a struct as `ref<Any>`. Unconstrained `T` to `Any` is not supported today.

### Can a boxed method mutate the payload?

**Provisional policy: defensive-copy semantics.** Today `equals` and `hashCode` use
copies, but `toString` receives a byref to the field. This example returns `2` today:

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
through `this`. Apply the same rule to future boxed interface calls. Start with a local
copy for potentially mutating methods. Permit direct readonly access when the compiler
can prove no receiver write or writable alias escapes. This is a shallow value copy,
not a clone of objects the struct may reference. It does not change ordinary mutable
struct calls. Confirm the policy before exposing mutable interface methods on boxes.

Test two separately allocated boxes versus two aliases, equality and hash consistency,
copy-out, wrong-type and null casts, and the example above. Compare allocations when
inserting a point into already-sized `ArrayList<Point>` and `ArrayList<Any>`.

## 5. Reified generics and constrained calls

**Decision:** `T : Any` stays reference-only. A struct can *convert* to `Any`; that does
not make the inline type a subtype of `ref<Any>` or satisfy a reference-only constraint.
An interface constraint, in contrast, must eventually permit an unboxed implementation.

Today [ParamType.isRef](../../compiler/sema/Types.k), [storageSuffixOf](../../compiler/lowering/Ir.k) and
the verifier's `known_ref`/`storage_class` assume a bound implies reference storage.
Simply admitting a struct at bound checking would select `.ref` operations and dispatch
through a nonexistent object header.

- Separate the constraint "implements I" from the representation "known reference".
  Audit subtyping, null operations, storage suffixes, receiver checks and GC maps
  together. A possibly-inline `T` uses width-neutral operations, even when bounded.
- Generalize `call.t` beyond equality and hashing. Verify the method against the bound,
  then resolve the closed implementation during [VM quickening](../../src/vm/vm.cpp).
  For a struct, call the implementation directly with a byref to the appropriate place
  or copy. For a class, use ordinary dispatch. Passing a value to a parameter of actual
  interface type is a separate boxing conversion. Preserve by-value parameter semantics.
- Keep one open IR body. `FnBody` already specializes frame storage, root maps, offsets
  and calls per instantiation. The generic context selects a body; it isn't an extra
  value slot. Keep this model for generic structs. Share machine code only where the ABI,
  root maps and operations agree or a runtime context supplies the differences.

Test one constrained function with both a class and a struct. Check for zero boxes on
the constrained value path, one at an escaping interface conversion, and no writes back
to a caller's by-value argument. Include a mutating receiver and a readonly receiver.

## 6. Internal calling convention and JIT

### Calls today

The managed ABI is not the platform C ABI. [FrameBody](../../src/vm/task.h) reserves one
slot per IR register followed by packed wide storage rounded to eight-byte slots.
The next window begins at `regs + frame_slots`, **not** `regs + fn.regs.size()`.
`pass_arg` and `take_result` in [calls.inc](../../src/jit/codegen/calls.inc), together with
`prologue_wide` and `emit_wide` in [wide.inc](../../src/jit/codegen/wide.inc), implement these rules:

- Scalars occupy incoming slots directly. A wide argument uses one incoming pointer
  slot; the callee copies the bytes to its own storage. Copying a byref copies the
  two-word alias, not its target. Direct, virtual, interface and closure calls agree.
- A struct result returns in `rax` as an address into the callee's just-popped task
  window. This works because the backing storage stays mapped and the caller immediately
  copies it. No safepoint, reentry or window reuse may intervene. It is not a general
  byref return. `Vm::call` and `extern` signatures do not accept wide arguments or results.
- Copies between private frame slots may include rounding. Copies to or from fields,
  array elements and byte views must use the exact byte size, including unaligned views.

**Proposal:** use a caller-owned result temporary for large or GC-bearing results,
rooted and initialized before any safepoint. Do not forward a destination that might
alias a live argument. Benchmark register passing/return for small reference-free
values before changing the ABI. Keep host/native marshalling a separate decision.
Exercise 1, 8, 12, 24 and 4096-byte values, recursion, ignored results, destination
aliasing, all call forms and GC stress.

### Optimization plan

Wide bodies use the template emitter. They can still profile, promote, speculate and
enter loops via OSR. They currently skip [inlining](../../src/jit/inliner.cpp),
[SSA views](../../src/jit/ssa.cpp) and loop pinning. A hot loop producing the right answer
does not prove scalar replacement happened.

1. Bound code growth for copies and zeroing. At 4096 bytes `copy_bytes` emits 512
   load/store pairs; `prologue_wide` also zeroes storage it will immediately overwrite.
   Measure a short inline sequence versus a loop or helper. Never expose uninitialized
   reference slots to the GC.
2. Recognize nonescaping `ref.local` → `ref.field` → `ref.load`/`ref.store` chains.
   Ordinary `p.x` already takes an address, so "never address-taken" alone misses it.
   Promote independent fields to SSA values first for nonoverlapping, reference-free
   locals. Materialize memory for aliases, unknown calls, raw views and overlapping
   layouts. This does not require new persisted field opcodes.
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

**Done 2026-12-14 (non-generic structs):** fields may hold references. kitc puts them
at multiples of 8, rejects overlaps with a reference, `asRef` over them and
`Array<S>(n)` without an initializer when zero is not a valid `S`, and generates
equality and hashing. The verifier checks the same layout rules and requires the
`equals`/`hash` functions. The runtime expands reference runs into frame maps, class
fields, closure captures and struct arrays (full and dirty-card scans), and whole-struct
copies into the heap emit a store barrier per reference slot. Still open: the generic
storage audit below (`allocArray<T>`/`defaultValue<T>` with a reference-bearing `T`
can still expose cleared slots) and generic structs.

Before admitting reference fields (the original checklist):

- Distinguish GC-safe cleared storage from a readable initialized value. Audit
  `allocArray<T>` and `defaultValue<T>` in [List](../../std/List.k), [Set](../../std/Set.k)
  and [Map](../../std/Map.k). Spare capacity and deleted slots must release references
  without manufacturing a readable invalid `T`. Use a storage-clear operation or
  optional storage and prove initialization before reads or publication.
- Expand the descriptor's reference runs into frame maps, class fields, boxes and
  closure captures. Repeat them at element stride in both full and dirty-card
  [array scans](../../src/runtime/gc.h), including `MethodTable::has_refs`. Use appropriate
  load/store barriers for heap copies. Today's raw copies rely on reference-free fields.
- Restrict `ref.view` and raw overlapping layouts to transitively reference-free
  types. Test relocation with a nested field as the only root, young references stored
  in old arrays/objects, clearing slots, and rejection of views over managed layouts.

For `Span<T>` and `ReadOnlySpan<T>`, keep `(base, offset)` and add length in the
stdlib. First support substitution and verification of `byref<T>` for open and managed
element types, including image round trips. Add readonly access, `ref`/`inout` parameters,
checked lifetime rules and `ref.add` before relaxing today's byref return restrictions.
Distinguish caller/heap-derived aliases from frame-local ones. A stack-only value cannot
be boxed, captured or stored in a normal object or array. Keep raw native addresses
separate from checked managed views. Test valid slices across GC, readonly writes and
attempts to return a slice of a local. No `span.*` opcodes are needed.

## 8. Optionals and future unions

**Today: raw overlays.** Explicit `@FieldOffset` values can overlap. There is no active
case. The constructor stores every field in declaration order (later writes win);
default equality and hashing visit all declared fields. A write through one projection
can change any overlapping projection, including a `val`. Do not optimize those fields
as independent or infer an active case from the bytes.

**`Point?`** is an optional struct ([IR spec](../internals/ir.md#optional-values)): inline and
never boxed, with its presence byte in padding where the struct has some. Nested optionals
flatten during substitution. `T?` with a struct argument, `HashMap<K, Point>.get`,
`as? Point` and `p?.field` all give one.

- The struct inside is written like any other, wherever the `Point?` is stored writably (a
  `var` local or property, an `Array` element): `p.x = 1` after `p != null`, `p!!.x = 1`,
  `p?.bump()` change `p`. Through a `val` it is a copy, as for a `val` struct. There is no
  `ref var` to it.
- `==` compares presence first, then as the struct does; `hashOf` of an absent value is 0.
  A template prints `null` for it.
- Struct fields and top-level properties can be `Point?` (or `Int?`). A top-level struct or
  optional lives in a one-element array, which gives it a place to take references into.
- When struct fields may hold references, absence must clear them.

**Future possibility, not a scheduled language feature:** safe tagged unions. Keep
syntax and nominal versus structural identity open. They are separate from the
[error model](../design/design.md#7-open-under-discussion). Preserve these requirements:

- Describe the closed cases and payload layouts. Represent construction, tag inspection
  and checked or proven projection in the IR. Lower dispatch to `switch` where suitable.
  Define whether a zero tag is valid; check exhaustiveness and invalid projections.
- Compare/hash the tag and active payload only. Equal bytes under different tags need
  not mean equal values. Optional flattening is not a general union rule.
- Start with reference-free payloads or disjoint, fixed GC-visible reference slots
  cleared when inactive. Never scan scalar bytes as references. A tag-dependent GC map
  would also need a protocol for changing cases during collection. Do not allow an
  alias into one payload to survive replacement by another case.

## 9. Delivery order and exit criteria

1. **Correctness (done 2026-12-14):** land S1–S4 with independent regressions. Valid programs must
   verify; invalid programs must fail in kitc with a source diagnostic.
2. **Metadata:** centralize closed layouts, then add verified box links (done for
   non-generic structs, 2026-12-14). Resolve the
   provisional mutation policy and lock it down with alias tests.
3. **Generics:** split constraints from reference storage, extend `call.t`, then support
   symbolic generic structs and `opt $T` for layouts the runtime can scan correctly
   (generic structs done 2026-12-14).
4. **Managed values:** finish initialization proofs, scanning, barriers and rooted
   result passing before enabling reference-bearing layouts (scanning, barriers and
   reference fields done for non-generic structs, 2026-12-14). Then add readonly and ref
   structs, spans, `StringView` and the planned tuple migration. Revisit tagged unions
   separately once these contracts are exercised.
5. **Parallel JIT work:** document the ABI now; measure copy/zero costs and implement
   scalar replacement for the supported subset independently of managed fields.

For each implementation slice run `tools/check.sh` (Debug and sanitizers), including
normal and GC-stress behavior. For IR changes cover text, image, linking and self-host
fixed points. Promote a bootstrap seed before using new language features in kitc.
Update [ir.md](../internals/ir.md), [memory.md](../internals/memory.md), [jit.md](../internals/jit.md) and the
[P4/P5 roadmap](../design/ir-v2.md#phases) as each change ships; distinguish implemented behavior
from the targets above.
