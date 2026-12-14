# Runtime nullability: repair plan

Status: **N1–N3 done** (2026-12-13), **N4 planned**; written 2026-12-12. This supersedes the P1/P2a decision to erase nullability
at runtime. [IR today](../internals/ir.md#nullability) still describes the shipped behavior.

Two guarantees, in order:

1. **Exact identity.** An `ArrayList<String?>` is a `List<String?>`, never a `List<String>`,
   even when empty or containing only strings. The reverse mismatch must also fail.
   This can ship with today's reference types, before [D7 prefix types](../design/ir-v2.md#d7-prefix-types-and-nullability).
2. **Valid values.** Reading a `String` must produce a non-null string or fail before a
   null value reaches the caller. Exact type tests close the cast hole, but do not prove
   initialization or validate native results. Do not optimize on that assumption yet.

## Contract

- For a non-null type `U`, `U` and `U?` have distinct type identities. A `U` value
  widens to `U?` implicitly. Going back requires a proof (e.g. a smart cast) or a check
  (`!!`, checked cast). Applying `?` twice flattens: `(U?)?` is `U?`.
- An unbounded `T` stands for its **actual argument**, possibly already nullable.
  `id<String?>` may take and return null. Substituting `String?` into `T?` gives `String?`.
  `T : Any` remains a non-null reference bound.
- Under [invariance](../design/design.md#invariance), widening applies to the value, not
  recursively to type arguments. `List<String>` widens to `List<String>?`, not
  `List<String?>`. A read-only array view preserves its exact element type.
- `List<String>`, `List<String>?`, `List<String?>` and `List<String?>?` are four
  types. A **non-null object** needs no extra MethodTable (MT) for the outer `?`:
  widening a reference neither changes its object nor rewrites its header. But when
  the whole type is itself an argument, `Box<List<String>?>` and `Box<List<String>>`
  need different MTs. The rule applies at every depth.
- Test the instantiated type, never the elements. For a non-null mismatch, `is` is
  false, `!is` true, `as?` returns null and `as` fails at the cast. For a null operand,
  `x is List<String>?` is true and `x is List<String>` is false. At IR level `is.type`
  returns false for null and `cast` passes null through. [kitc](../../compiler/lowering/Lower.k)
  handles the outer null case separately. Do not strip an inner `?` when lowering
  those checks.

## Generic bounds and map absence

**Design direction, not a change to N1.** Keep `<T>` unrestricted. Express
non-nullness as a [named constraint](../design/design.md#named-constraints-and-generic-math),
illustratively `<T : NonNull>`. It admits `String`, `Int` and an inline `Point`
without boxing, but rejects `String?`. `T : Any` is a reference bound and cannot
express this. The constraint requires no marker interface on the admitted types.

Do not use `class ArrayList<T?>` to mean "nullable arguments allowed". In
`ArrayList<T>`, `get` returns exactly `T`, including `String?` for `ArrayList<String?>`.
Reserve `?` for making a type nullable, as in `get(key: K): V?`, with the usual
flattening. Preserve bounds in exported contracts and check that a forwarding generic
can prove them before admitting a call.

Consider requiring both `K` and `V` in [Map](../../std/Map.k) to be non-null. With a
non-null `V`, null from `get`, `put` or `remove` means no mapping or previous value.
Non-null **keys** are a separate API choice, not required to disambiguate absence.
Today nullable values are possible and `containsKey` distinguishes a stored null
from a missing key. Audit callers before tightening the API.

For negative caching, a future tagged union could store either `User` or a
`NotFound` marker. No entry means **not queried**, the marker means **queried and
absent**, and `User` means **found**. This needs no second meaning for null and
does not change optional flattening.

## Reproducers and acceptance tests

Run each program separately with `build/kit run file.k`. On `58e49a1`, `build/kit ir`
already shows distinct `List<String?>` and `List<String>` targets and both instantiations
of `matches`. The first program returns **31**, including under GC stress and as a
standalone executable. The required result is **5**: only the two nullable tests pass.

```kotlin
fun <T> matches(x: Any): Boolean = x is List<T>
fun main(): Int {
    val xs = ArrayList<String?>()
    xs.add(null)
    val a: Any = xs
    var bits = 0
    if (a is List<String?>) bits += 1
    if (a is List<String>) bits += 2
    if (matches<String?>(a)) bits += 4
    if (matches<String>(a)) bits += 8
    if ((a as? List<String>) != null) bits += 16
    return bits
}
```

The other direction matters even for an empty list. Today the cast succeeds, the
interface call writes null and a later `nonnull` in `main` traps. Require a **cast
failure before `add`**. A test that accepts any runtime error would miss this bug.

```kotlin
fun main(): Int {
    val xs = ArrayList<String>()
    val a: Any = xs
    val alias = a as MutableList<String?>
    alias.add(null)
    val value: String? = xs.get(0)
    return if (value == null) 1 else 0
}
```

## N1. Restore exact identity in the runtime

Land the MT and generic body fixes together. Either one alone leaves a path that
selects the wrong type. No new source syntax, list-specific checks or IR opcodes.

1. **Use the existing exact types.** [Type and RefType](../../src/ir/type.h) already
   distinguish the outer nullable bit from the interned target. [Interning and
   substitution](../../src/ir/type.cpp) preserve nested arguments, elements, parameters
   and returns. Use full `Type` equality for identity and `is_assignable` plus verifier
   subtyping for legal value flows. Never use assignability as cache equality.
2. **Fix [TypeTable::mt_for](../../src/runtime/layout.cpp).** Stop calling `erased()`.
   For a closed typed object reference, key by its exact `ref_type`; that already
   excludes just the outer bit. Preserve exact `MethodTable::type_args` through parent
   and interface substitution. Keep separate array MTs and read-only parents for
   `String` and `String?` elements even though the element object MT is the same.
   Do the same for closure signature MTs, including argument and return nullability.
3. **Fix [Vm::body_for](../../src/vm/vm.cpp).** Keep the closed arguments unchanged in
   `FnBody::inst`. Key on function index and the ordered list of **complete** types.
   Removing `t.erased()` alone is insufficient: the current key also uses only `kind`
   and `ref_type`, identical for `String` and `String?`. Include `nullable` in equality
   and hashing. Substitute the exact context into registers, fields, type tests,
   interface targets, captures and calls. Do not let the first call choose the next
   instantiation's body, cached targets or noncapturing closure singleton.
4. **Keep dispatch exact.** Check `body_for_receiver`, `dispatch` and `resolve_closure`
   against the selected closed parent/interface. If a receiver has multiple entries
   for one interface definition, use the matched instantiation for a default method
   or reject ambiguity; a declaration index alone cannot distinguish the entries.
   Compare [runtime subtype tests](../../src/runtime/object.h) with the [JIT's inline
   checks](../../src/jit/codegen/branches.inc) for concrete, inherited, interface, array and function
   targets. Exact MT comparisons should remain sufficient on hot paths.

**Exit tests:** add both programs to [front-end tests](../../tests/compiler).

- Repeat the first with an empty list and a list of non-null strings. For a declared
  `ArrayList<String?>` the result stays `5`; for `ArrayList<String>` it must be `26`.
  Reverse the order of the two generic calls and repeat both in one VM.
- Pass null through `id<String?>` and reject `id<String>(null)` in source and IR.
  Test `List<T?>` with `T = String` and `T = String?`: the two bodies have distinct
  arguments but must construct the same `List<String?>` target. Check null against
  nullable and non-null outer targets in `is`, `as`, `as?` and `when`.
- Cover nested `List<List<T>>`, `Array<T>`, immutable/read-only views, inherited
  generic interfaces, a generic factory returning a list and closures differing only
  in parameter or result nullability. Check reflected names and substituted field
  types, not just successful dispatch.

In [test_generics.cpp](../../tests/integration/generics.cpp), `generics_reified` currently
expects bits 64 and 128 from [the IR fixture](../../tests/generic_modules.h): both count
`Box<String?>` as `Box<String>`. Remove those bits (expected `3045`) and add positive
nullable controls. `generics_method_tables` currently compares `ref_string()` with
itself despite its comment. Use `.or_null()` for the second argument, assert distinct
MTs with identical layouts, and separately assert the same MT for an outer nullable
reference. Keep the [verifier's direction and invariance cases](../../tests/verify/Heap.k).

## N2. Close host and native boundaries

- In [Vm::call](../../src/vm/vm.cpp), reject zero for a non-null reference even if the
  supplied type claims it is non-null. Allow null only for nullable targets. For
  non-null references require compatible declared types and check the object's actual
  MT against the expected typed target. Do not silently narrow a nullable argument or
  relabel a container because its pointer fits in a slot.
- Align `NativeEntry` signatures and returned `Value` types with the declarations in
  [IO.k](../../std/IO.k), [Conversions.k](../../std/Conversions.k) and [Any.k](../../std/Any.k).
  For example, [the native registry](../../src/vm/natives.cpp) declares `stringFromBytes`
  as `String` and `fieldRef` as `Any` where the source declares nullable results.
  Match extern declarations exactly; validate arguments and results at the boundary.
  Test a legitimate nullable result, a null result from a non-null test native and a
  host argument labelled `List<String>` that actually points to `ArrayList<String?>`.
- Audit [CLI argv](../../src/vm/run.cpp), [compiler entry](../../src/cli/compile.cpp) and the
  verifier's built-in `String` layout. An allocated `Array<String>` must not be passed
  as `Array<String?>`. Check the exact element type, not just the array representation.
- Once all semantic consumers are migrated, remove recursive `Type::erased()` and
  `RefType::erased` construction. Replace [parser erasure tests](../../tests/ir/parser.cpp)
  with exact identity, outer-only `non_null()` and substitution tests.

## N3. Verify every execution mode before shipping N1–N2

The [image type table](../../src/image/image.cpp) already records the nullable bit.
Check text, linked parts and image round trips before changing any encoding. **Precompiled
code is different:** splitting a generic body can change dense body IDs. The loader
currently checks count and function indices, not which instantiation each index denotes.
Validate ordered closed arguments as well, using stable serialized types, never process
pointers. Version or invalidate incompatible code sections before relocation. Rebuild
embedded images and check the self-host fixed point, including the existing seed.

Run the reproducers through lazy compilation, warmed tiered code, GC stress, image
loading and a standalone `kit build` executable. Alternate the two MTs at a hot
interface site; check cached dispatch, failed speculation and deopt. Check generated
`TypeOpMt`, `CallIfaceMt`, array and closure relocations. Run `tools/check.sh` for
each slice. Review changed VM outcomes individually. Only then update the as-built
contracts in [ir.md](../internals/ir.md), [jit.md](../internals/jit.md) and [memory.md](../internals/memory.md).

**Next in P3.5:** [structured linking](../design/modules.md#structured-linking), then
[generic code sharing](../internals/jit.md#shared-generic-code) (done).
Preserve nullability in open signatures and closed type arguments. Keep the exact
body IDs established in N1, but let compatible nullable and non-null references
share one `#T{ref}` implementation per baseline tier. Clone shared code only when the
exact instantiation is hot **and** the expected benefit justifies a copy. Sharing can start
before N4; treating an unchecked load as non-null cannot.

## N4. Make non-null reads trustworthy

This is a separate milestone from exact casts. [Current IR](../internals/ir.md#nullability) permits
zeroed storage and `default` to supply null for a non-null type. Until the following
conditions hold, retain runtime checks where initialization is not proven.

- **Arrays:** expose an `Array<T>` only after every element is initialized. Allow
  zero-filled construction only for zero-valid `T`; otherwise use the existing indexed
  initializer or a future fill factory. Build privately, then publish or freeze once,
  with no surviving writer to uninitialized storage. Test failure during initialization.
- **Collections (proposed mechanism):** replace privileged `allocArray<T>`/`defaultValue<T>`
  with internal storage operations for allocation, initialization, reading live slots
  and clearing.
  `ArrayList` owns the live prefix; `HashMap` and `HashSet` own occupancy states.
  Null can be a live element, not a marker for unused capacity. Clear references for GC
  without creating a readable invalid `T`. Require proof, a checked read or a restricted
  trusted operation; ordinary IR must not be able to assert initialization arbitrarily.
- **Objects and globals:** prevent reads and `this` escape before required fields
  are initialized, including indirect and virtual calls. Check global initialization
  cycles. Reject `default` for non-zero-valid types once clearing has migrated.
  Test early reads, aborted construction, list removal, rehash, tombstones and GC.
- **JIT:** only propagate non-null facts from proven initialization or successful checks.
  Test optimized and baseline reads with the same negative cases. Sharing machine code
  or field layouts must never merge semantic descriptors or their dispatch caches.

**Migration order:** add the storage operations and verifier rules first. Migrate
the stdlib and kitc, including `default` on dead paths. Promote a compatible bootstrap
seed and verify the fixed point before rejecting older IR patterns. Change the
`generics_default_and_nullable_params` expectation of two nulls here, not in N1.

## D7. Nullability in planned IR

[Prefix tags](../design/ir-v2.md#d7-prefix-types-and-nullability) make each level explicit.
`List<String?>` becomes `ref List<opt ref String>`, while `List<String>?` becomes
`opt ref List<ref String>`. Source `T?` becomes `opt $T`. Normalize after substitution,
then key by the full resulting type. Lifting an already nullable argument preserves
absence; unwrapping it must still trap on absence.

Pointer-sized `opt ref String` and inline `opt struct Point` need different storage
strategies, but neither may lose its presence information. Nullable primitives,
[nullable structs](structs.md#8-optionals-and-future-unions) and a public buffer API
are not prerequisites for fixing `List<String?>` today.
