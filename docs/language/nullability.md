# Runtime nullability

Status: N1-N4 shipped.

The shipped IR contract is in [ir.md](../internals/ir.md#nullability). This document keeps the language
contract and the open future notes (generic bounds, `Map` absence, initialization proofs). Surface syntax
(`T?`, `?.`, `?:`, `!!`, smart casts) is in [reference.md §4](reference.md#4-null-safety--smart-casts).

Two guarantees, in order:

1. **Exact identity.** An `ArrayList<String?>` is a `List<String?>`, never a `List<String>`,
   even when empty or containing only strings. The reverse mismatch must also fail.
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
  returns false for null and `cast` passes null through. The lowering
  ([Lower.kit](../../compiler/lowering/Lower.kit)) handles the outer null case separately. Do not
  strip an inner `?` when lowering those checks.

## Generic bounds and map absence

**Design direction.** Keep `<T>` unrestricted. Express non-nullness as a
[named constraint](../design/design.md#named-constraints-and-generic-math),
illustratively `<T : NonNull>`. It admits `String`, `Int` and an inline `Point`
without boxing, but rejects `String?`. `T : Any` is a reference bound (rejected today) and cannot
express this. The constraint requires no marker trait on the admitted types.

Do not use `class ArrayList<T?>` to mean "nullable arguments allowed". In
`ArrayList<T>`, `get` returns exactly `T`, including `String?` for `ArrayList<String?>`.
Reserve `?` for making a type nullable, as in `get(key: K): V?`, with the usual
flattening. Preserve bounds in exported contracts and check that a forwarding generic
can prove them before admitting a call.

Consider requiring both `K` and `V` in [Map](../../std/kit/collection/Map.kit) to be non-null. With a
non-null `V`, null from `get`, `put` or `remove` means no mapping or previous value.
Non-null **keys** are a separate API choice, not required to disambiguate absence.
Nullable values are allowed, and `containsKey` distinguishes a stored null
from a missing key. Audit callers before tightening the API.

For negative caching, a future tagged union could store either `User` or a
`NotFound` marker. No entry means **not queried**, the marker means **queried and
absent**, and `User` means **found**. This needs no second meaning for null and
does not change optional flattening.

## Future: proving initialization

Removing the runtime check on loads where it cannot fail needs a proof of initialization. The
no-`this` construction rule already stops a constructor from reading `this` before its fields are
stored. The rest needs arrays published only when every element is written, and storage operations
in place of `allocArray`/`defaultValue`. Readonly fields are still not stable values until then
([ir.md](../internals/ir.md#readonly-fields)).

## D7. Nullability in planned IR

Prefix tags make each level explicit. `List<String?>` becomes `ref List<opt ref String>`, while
`List<String>?` becomes `opt ref List<ref String>`. Source `T?` becomes `opt $T`. Normalize after
substitution, then key by the full resulting type. Lifting an already nullable argument preserves
absence; unwrapping it must still trap on absence.

Pointer-sized `opt ref String` and inline `opt struct Point` need different storage
strategies, but neither may lose its presence information. Nullable primitives,
[nullable structs](../design/structs.md#8-optionals-and-future-unions) and a public buffer API
are not prerequisites for fixing `List<String?>` with the current reference types.
