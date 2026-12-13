# Native IR

This directory owns the in-memory module model, exact types, opcodes, builders,
text format, linking and verification for `.kir`. It does not parse `.k`
source. The normative contract is [the IR specification](../../docs/internals/ir.md).

## Where behavior lives

| Path | Responsibility |
|---|---|
| `type.h`, `type.cpp` | Interned types, nullability, substitution and assignability |
| `ops.def`, `op.h`, `op.cpp` | Opcode identities, modifiers and operand shapes |
| `ir.h` | Modules, functions, blocks, compact instructions and side tables |
| `ir.cpp` | Symbolic reference resolution, module linking and dispatch slots |
| `builder.h`, `builder.cpp` | Programmatic IR construction |
| `lexer.*`, `parser.*`, `printer.*`, `string_literal.*` | Canonical textual KIR |
| `verifier.*` | Structural, type, control-flow and initialization checks |

## Invariants

- IR is register-based and non-SSA. Parameters occupy the first registers,
  block zero is the entry, and a block has exactly one terminator, at its end.
- `Instr` stays compact; variable-length operands live in function side tables.
  An opcode change can affect the parser, printer, verifier, image encoding and
  JIT dispatch together. Follow the [instruction recipe](../../docs/changes.md#instructions-and-serialization).
- Calls and implementation references identify declarations by name plus open
  signature. `link_modules` combines parts and `Module::link` resolves references
  and assigns dispatch slots; neither performs source overload selection.
- Preserve exact nested type identity and nullability. Assignability controls
  legal value flow, not cache or MethodTable identity.
- Check [image compatibility](../../docs/internals/image.md) before changing a
  serialized field, opcode number or type spelling.

## Focused checks

```sh
build/kit_tests roundtrip
build/kit_tests verify_
build/kit_tests linking_
build/kit check examples/*.kir
```

Also run the relevant image, integration and JIT case when a change crosses
those boundaries.
