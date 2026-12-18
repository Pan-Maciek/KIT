# Host x86-64 assembler in Kit

**Design draft.** See the [implementation plan](assembler-plan.md) and
[self-hosted JIT](self-hosted-jit.md). Examples sketch the desired API.
Failure propagation syntax is still open.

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
