# Native IR

This directory owns the runtime's in-memory module model, exact types, opcodes and
symbolic reference resolution. It does not parse `.kit` source. Verification and part
linking are written in Kit ([compiler/image/verify](../../compiler/image/verify),
[ImageLinker.kit](../../compiler/image/ImageLinker.kit)). The normative contract is [the IR specification](../../docs/internals/ir.md).

## Where behavior lives

| Path | Responsibility |
|---|---|
| `type.h`, `type.cpp` | Interned types, nullability, substitution and assignability |
| `ops.def`, `op.h`, `op.cpp` | Opcode identities, modifiers and operand shapes |
| `ir.h` | IR data representation: modules, functions, blocks, compact instructions and side tables |
| `ir.cpp` | Lookups over that data by name and index (`Module::find`, `index_of`, `ClassInfo::field_index`) and signature helpers |
| `link.h`, `link.cpp` | Linking a loaded module (`link_module`): resolves symbolic references, box links and dispatch slots |
| `lexer.*`, `printer.*`, `string_literal.*` | Spellings the runtime needs |

Test runtime behaviour in [Kit](../../tests/language) and build malformed IR in the
[verifier suite](../../tests/verify). For exact VM and JIT instruction sequences,
construct a module with [fixture](../../tests/support/fixture.h).

## Invariants

- IR is register-based and non-SSA. Parameters occupy the first registers,
  block zero is the entry, and a block has exactly one terminator, at its end.
- `Instr` stays compact; variable-length operands live in function side tables.
  An opcode change can affect the parser, printer, verifier, image encoding and
  JIT dispatch together. Follow the [instruction recipe](../../docs/changes.md#instructions-and-serialization).
- Calls and implementation references identify declarations by name plus open
  signature. `ImageLinker.kit` combines parts, and `link_module` in
  [link.cpp](link.cpp) resolves references and assigns dispatch slots; neither
  performs source overload selection. The image loader calls `link_module` on
  every loaded image.
- Preserve exact nested type identity and nullability. Assignability controls
  legal value flow, not cache or MethodTable identity.
- Check [image compatibility](../../docs/internals/image.md) before changing a
  serialized field, opcode number or type spelling.

## Focused checks

```sh
build/kit_tests roundtrip
build/kit_tests linking_
```

Also run the relevant image, integration and JIT case when a change crosses
those boundaries.
