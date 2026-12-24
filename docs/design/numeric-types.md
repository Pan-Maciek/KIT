# Numeric types and packed binary layouts

Status: N1-N5 shipped. N6 (layout rendering) and the items under [Remaining work](#remaining-work) are open.

Syntax and current behavior are in the [language reference](../language/reference.md)
(§2 numeric types, §8 packed structs, §9 numeric enums and flags). This file keeps the
design rules and rationale. The packed-layout workload is in
[self-hosted JIT](self-hosted-jit.md#2-bit-packed-values).

## What shipped

- **Canonical names.** `Byte`, `UInt8` and `UByte` are one unsigned type; `Int8` is signed.
  Tests: [SizedIntegersTest](../../tests/language/SizedIntegersTest.kit),
  [diagnostics](../../tests/diagnostics/SizedIntegersDiagnosticsTest.kit).
- **Constrained widths.** `IntN` and `UIntN` for 1 to 63 bits, as locals, fields, parameters,
  results, globals and captures. Each width is a distinct type with its own carrier
  (see [IR constrained integers](../internals/ir.md#constrained-integers)). Owning code:
  `compiler/frontend/sema/SemaTypeResolution.kit` (`constrainedWidth`) and
  `compiler/frontend/lowering/LowerBuiltins.kit` (`TruncateWidth`). Tests:
  [WidthDeclarationsTest](../../tests/language/WidthDeclarationsTest.kit),
  [WidthBoundariesTest](../../tests/language/WidthBoundariesTest.kit),
  [verifier cases](../../tests/verify/Widths.kit).
- **Numeric enums and flags.** Nominal structs with one integer `raw` field. Only flags admit
  unnamed values. Owning code: `compiler/frontend/sema/SemaNumericEnum.kit`, `compiler/frontend/sema/Symbols.kit`
  (`NumericEnum`). Tests: [NumericEnumsTest](../../tests/language/NumericEnumsTest.kit),
  [diagnostics](../../tests/diagnostics/NumericEnumsDiagnosticsTest.kit).
- **Packed layouts.** One logical-to-physical field mapping for both bit orders, computed in
  `compiler/frontend/sema/PackedLayout.kit` and lowered to byte loads and stores in
  `compiler/frontend/lowering/LowerPacked.kit`. The image records the logical layout beside the physical
  byte fields, and the verifier and native loader check it. Tests:
  [PackedStructTest](../../tests/language/PackedStructTest.kit) and the
  [image tests](../../tests/image/image.cpp) (array strides of 3 and 9).

## Integers and text

| Spelling | Meaning |
|---|---|
| `Byte` | `UInt8` |
| `Int`, `UInt` | `Int32`, `UInt32` |
| `Double` | 64-bit floating point |
| `Float` | Reserved for 32-bit floating point; no std type yet |
| `Char` | One Unicode scalar, stored in 32 bits |
| `String` | Immutable UTF-8 text |

`String.length` counts bytes, and `byteAt` gives explicit byte access. Scalars exclude
surrogates. Use `UInt32` for unvalidated code points; there is no separate `CodePoint`
primitive. Scalar iteration and grapheme segmentation can be library views, since a grapheme
can span several scalars.

## Widths, arithmetic and conversions

A width is a source-level range guarantee. Storage uses the smallest same-signed carrier of
8, 16, 32 or 64 bits. Packed fields take exactly N bits. A signed N-bit value ranges from
−2^(N−1) to 2^(N−1)−1, and an unsigned one from 0 to 2^N−1. `Int13` occupies two bytes.

- Addition, subtraction, multiplication, negation and complement wrap at the declared width,
  including during constant evaluation. Mixed-width arithmetic is rejected; widen explicitly
  before combining values.
- Checked conversions test the mathematical input before narrowing. Explicit truncation keeps
  the retained bits and reads them with the destination signedness. A failing `as` throws
  `ArithmeticException`; `as?` gives null. Neither changes the type of its operand.
- Range guarantees cannot depend on optional analysis. Every untrusted carrier boundary (a
  packed load, an external value) masks or validates before a range is assumed. Do not expose an
  unchecked byte view of a constrained carrier.
- Widths have no generic or run-time representation. They are rejected as type arguments
  (`List<UInt3>`, `Array<Int13>`), in boxes, in type tests and in string templates. A concrete
  struct that contains them is an ordinary generic argument. Function types that name a width
  are excluded from generic arguments and type tests for the same reason.
- Logical widths survive module boundaries.

## Numeric enums and flags

Ordinary numeric enums contain exactly their declared values. Flags accept every pattern
of their unsigned backing. [Enum classes](objects.md) keep object semantics.

- **Casts.** Check range before narrowing. A closed domain with consecutive tags uses an
  unsigned offset check, including for intervals spanning zero. Sparse domains compare
  against their tags. A full domain only needs the backing range test.
- **Storage.** Propagate zero validity and restrictions on byte views through struct fields.
  A mutable view could invalidate a tag after validation. Use integer fields to retain unknown
  values in binary data and decode at the point of use.
- **Matching.** Count distinct covered tags for ordinary enums and distinct covered bit
  patterns for flags. Include null for nullable subjects. Numeric enum methods cannot
  override raw equality because switches and equality chains must agree.
- **Stale consumers.** The nominal IR name includes backing sign, width and the sequence of
  closed tags. Changing entries can invalidate an exhaustive switch in another module even
  with the same width. Pin the backing type for external layouts.

## Packed storage and manual layout

**Bit order comes first.** Bytes always run in increasing address order. The default is little
endian. For a field of width W at offset O, let j run from 0 to W−1 and let k = O+j. The byte
index is floor(k/8). Physical bits are numbered from zero at the least significant bit.

| Layout | Bit in byte | Bit of field value |
|---|---|---|
| `@LittleEndian` | k mod 8 | j |
| `@BigEndian` | 7 − (k mod 8) | W−1−j |

For opcode 17, register 5, immediate 0x1234 and flags 10, the fresh bytes are `b1 34 12 a0`
in little endian and `8d 12 34 0a` in big endian. These are two layouts of the same fields;
reversing the bytes of one does not give the other.

Other rules:

- Fields without `@BitOffset` start where the previous field ends. `@BitOffset` sets an absolute
  position. The extent comes from the greatest bit end, including when an overlay moves the
  cursor backward.
- Alignment is one byte and stride equals the byte size. An explicit unsigned backing fixes the
  extent and rejects fields that extend past it. Records wider than 64 bits are allowed within
  the ordinary struct size limits; no 72-bit arithmetic is needed.
- Field kinds are integers, one-bit booleans, and numeric enums or flags. Managed references and
  ordinary byrefs to bit fields are excluded. A field never reads past the last byte it covers,
  including when it crosses a word boundary at an unaligned address.
- Gaps and tail padding are zero on fresh construction. Padding is ignored for equality and
  hashing. In-place writes preserve every unrelated bit, including unknown padding. Use a named
  reserved field when reconstruction must keep those bits. Field writes are not atomic.
- Overlays are allowed when writable fields never alias immutable bits. Constructor arguments
  that overlap each other are rejected, as are overlapping defaults. The argument and default
  order is in the [reference](../language/reference.md#8-structs-c-style-value-types).

## Inspecting layout

`kit query layout Instruction` (with `--path` and `--json`) and LSP hover will show the
compiler-computed layout for ordinary and packed structs. For packed types, bytes are drawn in
address order with physical bit 7 at the left:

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

Overlays get extra rows, and a legend covers narrow cells. Hover output is bounded for large
records. JSON gives the type, byte size, alignment, stride, byte and bit order, field names,
types, logical offsets, widths, physical segments, overlaps and padding ranges. Lowering,
inspection and the editor's unsaved snapshot all use the same field mapping. The verifier keeps
its independent consistency checks.

## Remaining work

- **N6, layout rendering.** Add `kit query layout` (text, JSON and Markdown) and LSP hover from
  the same semantic layout, following the [tooling recipe](../changes.md#developer-tooling-fmt-lsp-doc-query-refactor).
  Exit: snapshots of both endian diagrams, ordinary struct layouts and overlap rows; JSON that
  matches the packed segments and the bytes above; project selection and ambiguous-name tests;
  an unsaved LSP edit that changes an offset; and a byte-order change that changes the diagram
  even when the size stays the same.
- **`Float`.** A 32-bit floating-point type. The name is listed as builtin in
  `compiler/frontend/sema/SemaDecls.kit`, but std declares no `Float`.
- **Range facts into proofs.** Widths do not yet feed [proofs](proofs.md), so no check is removed
  because of a width. Range facts must not be inferred from carrier operations.
- **Bit-order overrides.** Per-field bit order inside one record. Only the whole-record
  `@LittleEndian` and `@BigEndian` settings exist.
- **Overlay rules.** Confirm that every view accepts every bit pattern of an overlapping field, and
  invalidate proof facts for all intersecting views after a write. The immutable-alias and
  constructor-overlap checks already exist.
- **Measurement.** Compare packed and ordinary representations for code size and throughput in the
  [self-hosted JIT workload](self-hosted-jit.md#1-design-the-language-against-a-small-workload).
