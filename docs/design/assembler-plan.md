# Kit assembler implementation plan

**Proposed.** Follow the [assembler design](assembler.md) and the
[scoped types plan](scoped-plan.md). The first two experiments can use
ordinary integers and arrays while the language work proceeds.

## A1. Establish an encoding oracle

Build a host-only test corpus from existing x64 emission sites. Record operands,
expected bytes for canonical forms and expected execution results. Keep AsmJit
in the comparison harness only. Compare decoded operands and behavior when
several encodings are legal. Include invalid input and a store barrier fixture.

## A2. Encode a useful subset

Implement typed registers, addresses and shared instruction templates for
moves, arithmetic, shifts, comparisons and branches. Cover extended registers,
mandatory SIB for rsp, zero displacement on rbp and r13, signed displacement
boundaries and immediate sign extension. Check all 256 ModRM bytes. Verify
that a rejected instruction leaves the output unchanged.

## A3. Resolve labels and own output

Add session-local labels, forward and backward rel32 patches, symbolic
relocations and finalization. Force buffer movement between use and bind.
Test duplicate, foreign and missing labels and synthetic out-of-range offsets.
Verify a second compilation can reuse scratch without changing the first
result. Check rollback with a nonempty output prefix.

## A4. Exercise Kit lifetimes and context

Once S3–S5 are available, migrate the prototype to headerless scoped classes,
lexical providers and fixed scratch. Inject exhaustion during label creation,
fixup recording and finalization. Verify cleanup, bounded retry with fresh
storage and identical output to a successful first attempt. Check generated
code for managed allocation on success and exhaustion, including helpers.

## A5. Compare against the current backend

Run the barrier fixture with slots below, inside and just past the old range.
Compare card writes and register clobbers. Measure throughput, code size,
peak scratch and allocation counts. Expand coverage with T0 one instruction
family at a time and compare VM outcomes before changing the default.
Continue with the [JIT delivery plan](self-hosted-jit.md#6-delivery-and-bootstrap).
