# Host x86-64 assembler in Kit

Status: started. [`jit/asm-x64`](../../jit/asm-x64) has the buffer, labels and operand encoding, with
the integer and SSE2 instructions
the C++ backend uses, jump tables and runtime relocations, as `context(asm: Assembler)` functions; see the
[implementation plan](#implementation-plan). The project boundary is in the [self-hosted JIT](self-hosted-jit.md) design. Examples
sketch the desired API. Failure propagation syntax is still open.

## One encoder for both tiers

Keep the assembler independent of the VM and compiler IR. T0 emits directly.
T2 can own a machine instruction representation for scheduling and register
allocation, then call the same encoder with physical operands. Only the JIT
knows the runtime layout, calling convention and barrier policy.

Use ordinary imported functions with an explicit [context](context.md).
An assembler is a scoped class so helpers share one mutable emission position.

```kotlin
using val asm = Assembler(output)
mov(rax, qword[rbx + rcx * 8 + 16])
ifZero(rax) { mov(rax.d, 1) }
```

Use distinct Gp8, Gp16, Gp32 and Gp64 operands with explicit views such as
`rax.d`. Infer `mem[...]` width from a register when unique. Require a width
for stores such as `mov(byte[rdx], 1)`. Check scale, index restrictions,
displacement range and immediate extension semantics before emitting bytes.
Reject unrepresentable forms without silently truncating operands.

This JIT helper mirrors the [current store barrier](../../src/jit/cpu/x64/body_compiler.cpp#L168).
It clobbers rdx and flags. The JIT supplies the context register and offsets.

```kotlin
context(asm: Assembler)
inline fun emitStoreBarrier(slot: Mem) {
    val young = label()
    lea(rdx, slot)
    sub(rdx, qword[ctx + oldBegin])
    cmp(rdx, qword[ctx + oldSpan])
    jae(young)
    shr(rdx, cardShift)
    add(rdx, qword[ctx + cards])
    mov(byte[rdx], 1)
    bind(young)
}
```

Use inline control helpers for lambda bodies. Measure code size and throughput
before forcing inlining across the instruction API. Start with handwritten
prefix, opcode, ModRM, SIB, displacement and immediate writers shared by
instruction templates. Compare [packed records](numeric-types.md) with
library bit operations. Defer generating templates until repetition warrants it.

## Storage and finalization

- Keep labels and pending fixups in [fixed scratch](allocators.md). Scope
  label IDs to one emission session. Reject foreign, stale or twice-bound
  labels. A label denotes a byte offset once bound.
- The caller owns a separate growable code buffer. Validate and reserve space
  for a whole instruction before writing. Retain offsets across growth.
  Never expose a live span into storage that may move.
- Start with near branches. For each rel32 patch compute target offset minus
  the offset immediately after the instruction in wide arithmetic. Check the
  signed 32-bit range before writing little-endian bytes. Reject unresolved
  local references at finish. Keep external targets symbolic for installation.
- Seal or copy bytes and relocation records into caller-owned storage before
  scratch expires. On failure roll back the entire pending batch. Nothing
  becomes executable until the runtime validates and installs the result.

## Implementation plan

A1-A3 are in progress, without the AsmJit comparison harness: expected bytes come from GNU `as`.
The first two experiments can use ordinary integers and arrays while the language work
proceeds ([scoped types](lifetimes.md) and [numeric types](numeric-types.md)).

### A1. Establish an encoding oracle

Build a host-only test corpus from existing x64 emission sites. Record operands, expected bytes for
canonical forms and expected execution results. Keep AsmJit only in the comparison harness. Compare
decoded operands and behavior when several encodings are legal. Include invalid input and a store
barrier fixture.

### A2. Encode a useful subset

Implement typed registers, addresses and shared instruction templates for moves, arithmetic, shifts,
comparisons and branches. Cover extended registers, mandatory SIB for rsp, zero displacement on rbp
and r13, signed displacement boundaries and immediate sign extension. Check all 256 ModRM bytes.
Verify that a rejected instruction leaves the output unchanged.

### A3. Resolve labels and own output

Add session-local labels, forward and backward rel32 patches, symbolic relocations and finalization.
Force buffer movement between use and bind. Test duplicate, foreign and missing labels and synthetic
out-of-range offsets. Verify that a second compilation can reuse scratch without changing the first
result. Check rollback with a nonempty output prefix.

### A4. Exercise Kit lifetimes and context

Once the scoped-type stages S3–S5 ([lifetimes.md](lifetimes.md)) are available, migrate the prototype
to headerless scoped classes, lexical providers and fixed scratch. Inject exhaustion during label
creation, fixup recording and finalization. Verify cleanup, bounded retry with fresh storage, and
output identical to a successful first attempt. Check generated code for managed allocation on success
and on exhaustion, including helpers.

### A5. Compare against the current backend

Run the barrier fixture with slots below, inside and just past the old range. Compare card writes and
register clobbers. Measure throughput, code size, peak scratch and allocation counts. Expand coverage
with T0 one instruction family at a time, and compare VM outcomes before changing the default. Continue
with the [JIT delivery plan](self-hosted-jit.md#6-delivery-and-bootstrap).
