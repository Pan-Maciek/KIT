# Numeric types implementation plan

**Planned work.** [Numeric types and packed binary layouts](numeric-types.md)
defines the language direction. The [roadmap](../roadmap.md) owns priority.
Each phase below has an independently testable exit condition. The layout work
can proceed alongside [scoped types](scoped-plan.md) using existing byte views.

## N1. Introduce canonical names and migrate signed bytes

Add canonical 8, 16, 32 and 64 bit names to syntax, semantic lookup, diagnostics
and tooling while preserving machine kinds. Keep the old signed meaning of
`Byte` during this step. Audit literal suffixes, conversions, arrays, native
signatures and public APIs. Provide a symbol-aware migration that rewrites old
signed uses to `Int8`, including conversions, before rebinding `Byte` to
`UInt8`. Migrate std, compiler, driver, examples, tests and documented APIs.
Do not silently reinterpret old source dependencies. Choose a version boundary
and migration diagnostic before switching defaults.

**Exit:** run old signed fixtures through migration and compare negative values,
0x80 and 0xff across the transition. Verify that aliases have identical type
identity and overload behavior. Promote a seed that accepts both spellings
before using new names in self-hosted sources. Verify the fixed point again
after switching the alias.

**Complete.** `Byte`, `UInt8` and `UByte` are one unsigned type, `toByte()`
converts to it, and `Int8` is the signed type. The primitive declarations, lookup,
boxes and diagnostics use `Int8` and `UInt8`.

The version boundary is the module's
[edition](modules.md#3-kittoml-initial-format-chosen-by-claude-may-change): edition
2025 keeps the signed reading only to report each use and to drive
[`kit refactor signed-bytes`](../language/reference.md#editions-and-the-signed-byte-migration).
An undeclared edition is the current one, except in a `.klib`, where it dates the
bundle before the change. A project written for the signed `Byte` without an
edition must declare 2025 to be diagnosed.
[Diagnostic tests](../../tests/diagnostics/SizedIntegersDiagnosticsTest.kit),
[boundary tests](../../tests/language/SizedIntegersTest.kit) and the migration case
of [the CLI test](../../tests/unified_cli.cmake) cover negative values, 0x80 and
0xff across the transition.

## N2. Implement constrained integer widths

Resolve width names in `compiler/syntax/` and `compiler/sema/`. Carry logical
width and signedness through module signatures, constant evaluation, lowering
and verification. Specify the [image](../internals/image.md) compatibility
strategy before erasing widths into standard carriers. Reject unsupported
generic, boxing and overload cases.
Lower wrapping operations, checked casts, nullable casts and explicit truncation.
Integrate range facts with [proofs](proofs.md) after correctness is established.

**Exit:** compare constant folding and execution at signed and unsigned boundaries
for widths 1, 3, 7, 8, 9, 13, 31, 32, 33, 63 and 64. Cover wrapping chains,
noncanonical inputs, explicit truncation and cross-module calls. Reject
`List<UInt3>` and verify a concrete wrapper in a list. Malformed IR must not
manufacture a range fact. Exercise both optimized and unoptimized paths.

**Complete, except feeding range facts into proofs.**

**Local arithmetic implemented.** [The language reference](../language/reference.md)
lists the supported operations. Widths are interned separately from their
signed or unsigned 32/64-bit arithmetic carriers. Locals need no new image
encoding. The compiler emits ordinary masks or shift pairs after operations
that can leave the range. The verifier sees only carrier operations and no
range proof. No optimization may infer a narrower range from the carrier.

**Nullable locals and checked casts implemented.** `IntN?` locals are ordinary
unboxed optionals of the carrier. `as` and `as?` between integers compare the
value in 64 bits of the source's signedness before converting, and omit the
test when every source value fits. A failing `as` throws
`ArithmeticException` from emitted IR, so the image format is unchanged.
[Boundary tests](../../tests/language/WidthBoundariesTest.kit) compare literal
operands, which the JIT folds, with values loaded at run time.

**Fields, signatures, globals and captures implemented.** The IR has `iN` and
`uN` [types](../internals/ir.md#constrained-integers), and [image](../internals/image.md)
version 33 encodes width and signedness. A register of a width keeps that type,
so calls, results, fields and globals match exactly, in the verifier and across
linked modules. Arithmetic moves the value to its 32- or 64-bit carrier and
normalizes it on every read and write, so no code relies on a stored value
being in range. The native loader decodes a width as its storage integer plus
the logical width, which only identifies the type.
[Language tests](../../tests/language/WidthDeclarationsTest.kit), the
[two-module project](../../tests/data/projects/widths-app/src/Main.kit), the
[verifier cases](../../tests/verify/Widths.kit) and the
[image tests](../../tests/image/image.cpp) cover them.

Open: range facts from widths are not yet fed into [proofs](proofs.md), so no
check is removed because of a width. Generic arguments, array elements, boxing,
run-time type tests and string templates of widths stay rejected.
Division, remainder and shifts follow the [numeric rules](numeric-types.md#widths-arithmetic-and-conversions).

## N3. Numeric enums and flags

**Implemented.** Numeric enums and flags are nominal structs with a single
unsigned field in image v33. The semantic declaration records the backing type,
logical width, and named patterns. Packed layout can use that logical width
even when the ordinary struct occupies a larger storage unit.

Language tests cover exhaustive two-bit matches, unnamed tags, unknown flag
bits, and 64-bit backings. Module tests round-trip unnamed patterns through a
linked image and reject library replacements that change the width used by a
prebuilt consumer. See [numeric enums and flags](numeric-types.md#numeric-enums-and-flags).

## N4. Compute packed layouts before emitting code

Implement one logical-to-physical field mapping for both endian modes in
compiler layout analysis. Record sizes, offsets, padding and overlap sets.
Check explicit backing capacity and existing struct size limits. Define
constructor and immutable overlay restrictions. Specify metadata in the
[IR](../internals/ir.md) and image and independently verify it. Coordinate
seed compatibility with N2 using the [image change recipe](../changes.md#change-the-ir-or-image-layout).

**Exit:** compare expected segments for both instruction examples in the design,
a backward offset, a raw overlay, three-byte RGB, a nine-byte record and an
unaligned 64-bit field beginning at bit 7. Reject out-of-range offsets,
managed fields and immutable aliases writable through another view.

**Complete.** [PackedLayout.kit](../../compiler/sema/PackedLayout.kit) computes
byte segments and padding masks from resolved scalar widths, offsets and
mutability. The checker uses it for declarations, defaults and constructor
arguments. Image v34 records the logical layout next to the physical byte
fields. The verifier and native loader validate the metadata independently.

## N5. Lower reads, writes and native views

Lower field extraction and insertion through standard integer operations and
bounded loads. Handle sign extension, full-width masks, partial last bytes and
cross-word access. Preserve unrelated bits, invalidate overlapping proof facts
and check packed array stride. Inspect generated x86-64 code before adding
specialized instructions.

**Exit:** exhaustively round-trip all 256 ModR/M bytes with independent expected
masks. For the instruction example compare exact bytes `b1 34 12 a0` and
`8d 12 34 0a`. Test nonzero padding, negative fields, unchanged guard bytes,
end-of-buffer views, generic collections and equality with different padding.
Compare live JIT tiers and precompiled execution.

**Complete.** [Packed lowering](../../compiler/lowering/LowerPacked.kit) uses
the N4 segments to load and update individual bytes. All aliases address
the same physical fields. Smart casts track variables only, and the verifier
treats byref loads and stores as memory reads and writes. Synthetic equality
and hashing mask padding. [Language tests](../../tests/language/PackedStructTest.kit)
cover both bit orders, overlays, collections and bounded byte views. The
[image tests](../../tests/image/image.cpp) check array strides of 3 and 9.
The x86-64 JIT emits byte loads and stores with ordinary shifts and masks.
The tests agree across live tiers with SSA enabled or disabled and with
precompiled code. Bodies with byrefs use the JIT's existing non-SSA path.

## N6. Render layouts in the CLI and LSP

This phase can start after N4. Follow the [tooling recipe](../changes.md#developer-tooling-fmt-lsp-doc-query-refactor).
Expose `kit query layout` for ordinary and packed structs. Build text, JSON and
Markdown hover from the same semantic layout. Include overlays, a legend for
small fields, padding and bounds on large hover output. Document command help,
JSON fields and examples in the user reference.

**Exit:** snapshot both endian diagrams, ordinary layouts and overlap rows.
Check JSON against N4 segments and N5 bytes. Test project selection, ambiguous
names and an unsaved LSP edit changing an offset. Changing the byte order must
change the diagram even when the record size stays constant.

## Integration checks

Put regressions in the corresponding language, diagnostics, verify, image,
tooling and JIT suites. Use focused Debug checks during implementation, then
the repository check tier for each batch. Run bootstrap compatibility checks
for compiler and image transitions. Update recipes when responsibilities move.
Finally exercise the [JIT encoder](self-hosted-jit.md#1-design-the-language-against-a-small-workload)
and compare packed and ordinary representations for code size and throughput.
