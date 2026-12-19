# Numeric types and packed binary layouts

**Design draft.** Examples show proposed Kit syntax. The [language reference](../language/language.md)
describes the current compiler. See the [implementation plan](numeric-plan.md)
and [JIT workload](self-hosted-jit.md#2-bit-packed-values).

## Integers and text

Use `IntN` and `UIntN` for widths 1 through 64. Widths 8, 16, 32 and 64 keep
their existing machine representations. Aliases have the same type identity,
overloads and generic instantiations as their targets.

| Spelling | Meaning |
|---|---|
| `Byte` | `UInt8` (signed `Int8` before edition 2026) |
| `Int`, `UInt` | `Int32`, `UInt32` |
| `Double` | Existing 64-bit floating point |
| `Float` | Reserve as the convenient name for future 32-bit floating point |
| `Char` | One Unicode scalar, stored in 32 bits |
| `String` | Immutable UTF-8 text with byte offsets |

**Implemented.** `Byte` changed from signed to unsigned in edition 2026.
[Modules of edition 2025](../language/reference.md#editions-and-the-signed-byte-migration)
get an error on each `Byte` and `toByte()` until they are migrated to `Int8`. Move
`UByte`, `Short`, `UShort`, `Long` and `ULong` uses toward explicit widths. Keep
their unambiguous old spellings during migration. Floating-point aliases and new
floating-point operations are outside the first implementation.

Keep `String.length` in bytes and `byteAt` as explicit byte access. For example,
`"é"` (U+00E9) has length two and yields one `Char` when decoded. Keep the
scalar invariant, including surrogate exclusion. Use `UInt32` for unvalidated
code points. No additional `CodePoint` primitive. Future scalar iteration and
grapheme segmentation can use library views. A grapheme can span several scalars.

## Widths, arithmetic and conversions

A width is a source-level range guarantee. Ordinary storage uses the smallest
same-signed carrier of 8, 16, 32 or 64 bits. Packed fields take exactly N bits.
For signed N the range is −2^(N−1) through 2^(N−1)−1. For unsigned N it is
0 through 2^N−1. For example, `Int13` occupies two ordinary bytes and ranges
from −4096 through 4095. Sign-extend or zero-extend to canonical carrier form.

```kotlin
val a: UInt3 = 7
val b = a + 1                // UInt3, zero
val c = value as UInt3       // checked, fails if outside 0..7
val d = value as? UInt3      // null on failure
val e = truncate<UInt3>(value) // low three bits
```

- Same-width integer addition, subtraction and multiplication wrap at the
  declared width, including during constant evaluation. Bitwise complement
  affects exactly N bits. A fitting literal takes its operand's type. Reject
  `val x: UInt3 = 8` and implicit mixed-width arithmetic. Widen explicitly
  before adding to obtain a wider result.
- Checked conversions test the mathematical input before narrowing. Explicit
  truncation interprets retained bits with the destination signedness.
  The three spellings above are provisional. Treat truncation as an intrinsic.
  A failing `as` throws `ArithmeticException`, as other integer faults do;
  `as?` gives null. Neither narrows the type of its operand.
- Constrained division truncates toward zero and wraps the signed minimum
  divided by −1. Its remainder is zero. Zero divisors still throw
  `ArithmeticException`. Reduce an `Int` shift count modulo the logical
  width into 0 through N−1, including for negative counts. This agrees with
  the existing count masks for power-of-two widths. For signed `ushr`, zero-fill
  from bit N−1 and interpret the result again as a signed N-bit value.
- Reuse [proofs](proofs.md) to remove proven checks. Account for wrap in code
  arithmetic even when specifications use mathematical integers. A range
  guarantee cannot depend on optional analysis. Mask packed loads and validate
  or normalize every untrusted carrier boundary before assuming a range.
  Do not expose an unchecked ordinary byte view of a constrained carrier.
- Permit locals, fields, parameters and results. Initially reject nonstandard
  widths as direct generic arguments, including `List<UInt3>` and `Array<Int13>`.
  A concrete struct containing them is a normal generic argument. Preserve
  logical widths across module boundaries. Reject boxing, erased overload
  collisions or runtime type tests that would lose their meaning until supported.
  No per-width runtime primitive family or general refinement types are required.
  A function type naming a width is excluded from generic arguments and type
  tests as well, since a run-time test could not tell widths apart.

## Numeric enums and flags

```kotlin
enum Opcode { Add, Sub, Mul, Div }
enum Operation : UInt2 { Add, Sub, Mul }

enum flags Permission : UInt3 { Read, Write, Execute }
enum flags Status : Byte { Ready = 0x01, Busy = 0x02, Error = 0x80 }
```

Numeric enums are nominal values with an unsigned integer backing. [Enum
classes](objects.md) retain object semantics. The compiler infers the smallest
width that fits the highest tag, with a minimum of one bit. Implicit tags start
at zero and increment from the previous tag. Explicit tags are unsigned
integer constant expressions. Duplicate tags, negative values, and overflow of
the backing type are errors.

**Every underlying bit pattern is valid.** Preserve unnamed values on loads,
casts and round trips. `n as E` checks representability and throws
`ArithmeticException` on overflow. `n as? E` returns `null` on overflow and
`truncate<E>(n)` keeps the low bits. `e.raw` gives the backing value and enum
values also convert directly to integers with the same checked casts, truncation,
and `toInt()`-style methods as their backing. Equality and hashing use the raw
bits. `toString()` and `stringOf(e)` print the named entry or a fallback such as
`Operation(3)` or `Permission(0x5)`.

In IR and image format v33, each declaration occupies a nominal struct with one
unsigned field. Its type name includes the backing width, so the linker rejects
a stale consumer even when it only mentions the enum in a signature or generic
argument. Pin the backing type for external layouts. Adding a tag can change an
inferred width. Numeric enums retain their identity in generic storage and
when boxed to `Any`.

```kotlin
when (operation) {
    Operation.Add -> add()
    Operation.Sub -> subtract()
    Operation.Mul -> multiply()
    else -> unknown(operation)  // includes the unnamed value 3
}
```

An expression requires `else` when its arms leave a possible representation uncovered.
Four distinct arms cover all of `Opcode`. Changing its backing to `Byte`
requires a fallback. Count distinct covered values without enumerating the
domain. A 64-bit backing always requires `else`. Nullable subjects also need a
`null` arm for exhaustive matching without a fallback.

Flags default to successive single bits, starting with the low bit. Each
implicit mask is twice the previous mask. Explicit masks must be unique,
nonzero single bits. Zero, combinations and unknown bits are all valid
values. The `or`, `and`, `xor`, and `inv()` operations work across the full
declared width, including unknown bits.

## Packed storage and manual layout

```kotlin
@LittleEndian
packed struct Instruction : UInt32 {
    @BitOffset(0)  var opcode: UInt5
    @BitOffset(5)  var register: UInt3
    @BitOffset(8)  var immediate: Int16
    @BitOffset(28) var flags: UInt4
}
```

**Define bit order before assigning offsets.** Bytes always run in increasing
address order. The default is little endian. For a field of width W at offset
O, let j run from 0 to W−1 and let k = O+j. The byte index is floor(k/8).
Number physical bits from zero at the least significant bit.

| Layout | Bit in byte | Bit of field value |
|---|---|---|
| `@LittleEndian` | k mod 8 | j |
| `@BigEndian` | 7 − (k mod 8) | W−1−j |

For opcode 17, register 5, immediate 0x1234 and flags 10, fresh bytes are
`b1 34 12 a0` in little endian and `8d 12 34 0a` in big endian. These are two
layouts of the same fields. Reversing the four bytes would give the wrong
result. Independent bit-order overrides are deferred.

- Sequential fields start at zero and continue after the previous field.
  `@BitOffset` sets an absolute bit position. The following implicit field
  starts at that field's end. Compute total extent from the greatest end,
  including when an overlay moves the cursor backward.
- Infer the minimum whole bytes covering the extent, alignment one and stride
  equal to byte size. An explicit standard unsigned backing fixes the extent
  and rejects fields extending past it. Support records wider than 64 bits
  within ordinary struct size limits. A 5-bit opcode, 3-bit register and
  64-bit address occupy nine bytes. No 72-bit arithmetic is required.
- Initially allow integer fields, one-bit booleans and numeric enums or flags.
  Exclude managed references and ordinary byrefs to bit fields. Preserve exact
  extent at unaligned addresses, including a field crossing a word boundary.
  Never read past the last byte to simplify extraction.
- Gaps and tail padding start at zero on fresh construction. Ignore padding
  for logical equality and hashing. In-place writes preserve every unrelated
  bit, including unknown padding. Use named reserved fields if reconstruction
  must preserve those bits. Field writes are not atomic.
- Permit intentional overlays such as a mutable raw byte over three mutable
  fields of widths 3, 3 and 2. Require every affected view to accept every
  pattern. Reject writes that bypass immutable fields or invalidate invariants.
  Invalidate proof facts for all intersecting views after mutation. Initially
  reject conflicting constructor initializers for overlapping bits.

Packed fields can be declared in the body or primary constructor. Constructor
arguments may be positional or named. Two explicit arguments may never cover
the same bits, and two field defaults may never cover the same bits. Omitted
fields need no argument, and uninitialized bits start at zero. Explicit arguments
run in source order. Defaults run afterward in declaration order, skipping
any default whose bits intersect an explicit argument. The checker, lowering
and image metadata use the same calculated source layout.

## Inspecting layout

Expose `kit query layout Instruction` with the usual `--path` and `--json`
options. Share a compiler-computed layout with LSP hover. Show ordinary structs
too. For packed types, draw bytes in address order with physical bit 7 at left.
Example for the little-endian instruction above:

```text
Instruction   4 bytes   alignment 1   little endian
       7   6   5   4   3   2   1   0
     +-----------+-------------------+
 +0  | register  | opcode            |
     +-----------+-------------------+
 +1  | immediate [7:0]               |
     +-------------------------------+
 +2  | immediate [15:8]              |
     +---------------+---------------+
 +3  | flags         | padding       |
     +---------------+---------------+
28 of 32 bits used (87.5%)
```

Draw overlays on additional rows. Use a legend for narrow cells and bound
hover size for large records. JSON supplies type, byte size, alignment, stride,
byte and bit order, field names, types, logical offsets, widths, physical
segments, overlaps and padding ranges. Count the union of occupied bits once.
Use the same field mapping for lowering, inspection and the editor's current
unsaved snapshot. Keep the verifier's independent consistency checks.
