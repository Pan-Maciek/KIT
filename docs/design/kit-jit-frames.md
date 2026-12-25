# Frames and calls in the Kit JIT

Status: implemented. All seven stages below are done. It extends the baseline compiler described in
[jit-porting.md](../internals/jit-porting.md#the-kit-jit-so-far), which before stage 1 compiled only
bodies that need no frame.

## Goal

Compile bodies that call, loop, allocate and catch, while C++ and Kit code call each other freely.
The C++ JIT stays for tiering, profiling, deoptimization and optimized code.

## What blocked bodies at the start

A temporary counter over the 1142 bodies reachable in the `jit/precompile` image (2026-12-22). The
rows overlap: a body counts in every row it matches.

| Has | Bodies |
|---|---|
| A call | 843 |
| Generic instantiation | 599 |
| A struct or byref register ("wide") | 387 |
| A loop | 306 |
| An allocation | 124 |
| Fallible result | 107 |
| A global | 53 |
| A handler or `throw` | 7 |

Bodies the Kit JIT could take after each step, cumulatively. The counter does not check every
instruction (printing, helper arithmetic), so these are upper bounds.

| After | Bodies | Share |
|---|---|---|
| Today (frameless) | 118 | 10% |
| Calls and loops | 259 | 23% |
| Generic instantiations | 559 | 49% |
| Allocation and globals | 668 | 58% |
| Exceptions | 755 | 66% |
| Wide values | 1142 | 100% |

These are static counts. They say nothing about which bodies are hot.

## The frame: keep the C++ one

The layout in [jit.md](../internals/jit.md#shape-one-activation--one-taskframe) stays as it is, so
either compiler's code can call, unwind through and take over from the other's.

```text
prologue   push r15                      ; also aligns rsp for calls
           r15 += 32; check frame end and slot end (else stack overflow)
           task.frame_top = r15 + 32
           frame.body = <Body>; frame.regs = rbx
           zero every register that is not a parameter
epilogue   task.frame_top = r15; pop r15; ret
```

What the runtime relies on, and the Kit JIT must therefore keep:

- **GC.** There are no per-call stack maps. The collector derives each frame's reference map from the
  register types, and scans every reference slot of a frame. Zeroing on entry makes each of them a
  good reference; one that is behind the value in a register ([below](#registers)) still is, since each
  collection updated it.
- **Unwinding.** A framed activation takes exactly 16 bytes of native stack: the return address and
  the pushed `r15`. The body may not push anything else around a call.
- **Stack traces and handlers.** `frame.site` holds the number of the instruction before every call and helper that
  can fail or collect.
- **Registers.** `rbx`, `r12`–`r15` keep their C++ meanings. A result is in `rax`, an error in `rdx`.

The host keeps deciding whether a body has a frame (`analyze_body`) and says so in the description.
A body without one has no loop, handler or helper call, and nothing in it may collect. The Kit JIT's
frameless bodies may also take struct, optional and byref registers, whose storage is then only the
body's own, and may initialize a global or an immortal: the out of line code of the initialization
makes the frame the prologue did not, and takes it down again. Shared code that initializes keeps its
frame. A frameless body counts no calls, so it never tiers up; the C++ tiers inline it into hot callers.

## Calls

```text
copy arguments to the callee window   [rbx + frame_slots*8 + i*8]
frame.site = 1 + index of the call in the body
eax = callee body id
rbx += frame_slots*8; call [r14 + rax*8]; rbx -= frame_slots*8
dst = rax
```

The code table hides what the callee is: C++ code, Kit code, a native or a body not yet compiled.

| Call | Where the body id comes from | New in the description |
|---|---|---|
| Direct | A constant the host resolved | Callee id, argument registers |
| Interface with one possible method | A constant; a table word in shared code | Callee id |
| Interface | Receiver's dispatch table by color, `Dispatch` helper when it has no entry yet | Color, MethodTable offsets |
| Generic method | Receiver's `gvm_ids` | `GvmId` table word |
| Uncolored selector | Search of the interface table | Slot index, `CallIfaceMtOff` table word |
| Closure | `body_id` in the closure object | Argument registers |

- A call the host cannot resolve raises where it runs.
- A trait call is direct, after a null check, when the class declarations allow one method: the trait has one
  implementing class, or several non-generic ones share the method (`find_exact_targets`). A module's classes are all
  there are. A generic class counts if its type parameters are the trait's arguments in order; generic arguments are
  invariant, so the receiver's static type names the instantiation. Arrays and closures implement only `Any`, which
  is left out. `KIT_CHECK_FACTS=1` compares every type made with these assumptions at exit.
- A trait accessor backed by a field is a field load or store in C++ code. Kit code must do the same,
  or a trap's stack trace names a different frame. The host sends the offset.
- Instructions have a fixed size in the description, so calls have a variable tail after the record:
  which of the forms above it is (or an accessor), its operand, argument count and registers. `.try`
  calls (stage 6) will add the ok block, error block and error register.

## Loops and tiering

Precompiled tier 0 code counts calls and loop-header entries, and this is how a hot function moves to
tier 1 and beyond. Kit framed code must count the same way, or a hot body stays in Kit baseline code
for the whole run.

- Prologue: increment `counters[0].calls`; at the threshold call the `Hot` helper.
- Loop header: increment `counters[0].loops`; at the threshold call `Hot` and jump to the address it
  returns (OSR). This works without conversion because both compilers use the same frame and slots.

Both versions have every value that is live at a loop header in its slot there.

## Registers

`r8`–`r11`, `rdi` and `rsi` hold values within a block ([RegCache.kit](../../jit/core/src/RegCache.kit)).
It is a cache with write-back, as in the C++ templates:

- A defined value stays dirty in its register. It is stored only if something still reads it when the register
  is taken over, before an instruction that may call, or at the end of the block. The host sends each
  instruction's last read for this. A dead value is never stored.
- **May call** is the default: after such an instruction the cache is empty. `keepsCache` lists the
  instructions whose templates neither call nor touch these registers, and those must read their operands
  through the cache, not from the slots.
- A block starts with what its only predecessor left in the registers, if that one was emitted before it. The
  host sends that predecessor; a loop header and a handler block have none.
- **What reads slots.** The GC reads references only (above). A fault's message reads operands of the
  faulting instruction: of the templates that keep the cache only the bounds check has one, and it stores the
  array and the index before raising. A handler reads anything, so a body with handlers stores every value as
  it defines it.
- A reference found not to be null is not tested again while it stays in its register.

## Instructions

- `popcount`, `leadingZeros` and `trailingZeros` are calls of C functions in the IR. The host describes such a call
  as a `BitOp` of its argument, which is one instruction or a few here, and arithmetic to the optimizer. The C++
  JIT calls the function.
- A comparison whose only reader is the `br` after it just sets the flags.
- Constant operands are immediates. Division and remainder by a constant multiply by a reciprocal or shift
  ([DivideConstant.kit](../../jit/core/src/DivideConstant.kit)), except by 0, 1, -1 and the smallest value.
- The prologue zeroes the registers the host names (those read before they are written, and references when
  the body has a safepoint) and the storage of wide values, but for that of wide parameters, which is
  copied over next.
- Jumps are padded so that none crosses or ends on a 32-byte boundary, and code is aligned to 32 bytes
  (`Assembler.padsJumps`, the JCC erratum).

Without `KIT_AOT_OPT`, neither compiler's tier 0 carries a value around a loop in a register: the C++ templates do
that from tier 2.

## Registers across blocks

`kit build` with `KIT_AOT_OPT=1` also pins IR registers to the six cache registers for whole bodies with a loop
([Allocate.kit](../../jit/core/src/Allocate.kit)). The templates do not change: the cache answers for a pinned
register with no load and no store.

- **Linear scan.** Registers are taken in the order their live ranges start, holes and all, and two that are never
  live at once may share a machine register; the source and destination of a `mov` preferably do. When none is free,
  those in the way of the cheapest give it up if together they are worth less. A range is not split: a register
  without a machine register stays in its slot.
- **Worth.** Reads and writes, eight times as much for each loop around them, less the stores and loads around
  calls. A comparison that only feeds the branch after it stays in the flags and counts for nothing.
- **The cache** works with the registers no pin has, if there are two or more; a template may hold two operands.
- **Around a call.** Before an instruction that may call (all that `keepsCache` does not list), pinned registers
  whose slot is out of date are stored, the pins are off while the template runs on slots, and those read before
  the next such instruction are loaded again. So the GC, stack traces and callees see what they always did.
- **Dead slots.** A pinned or renamed value does not reach its slot, so the slot can keep an old reference, and
  everything reachable from it. Before an instruction that may call, a reference slot that was written and is dead
  there is cleared ([ClearDead.kit](../../jit/core/src/ClearDead.kit)). This covers SSA form too.
- **Liveness** comes from what each instruction reads, which the host sends (`for_each_read`).
- **No pins** in a body with handlers or a `.try` call.
- **No counters** in a body with pins: the C++ JIT's code would not know of them, so it never tiers up. That is why
  the option is off by default.

### SSA form

The callee index is built on the first candidate call in an optimized loop. Ordinary tier 0
decodes each body once.

Before pinning, a body with no handler and no `.try` call is rewritten
([Ssa.kit](../../jit/core/src/Ssa.kit), [Optimize.kit](../../jit/core/src/Optimize.kit),
[Lower.kit](../../jit/core/src/Lower.kit)). The IR itself stays non-SSA; this form exists only in the JIT.

- **Values.** Every write of a scalar register makes a value, with phis where paths meet. A `mov` disappears. Wide
  registers are memory and keep their numbers. The host's list of reads is checked against Kit's own table of
  operands; a body where they differ is left alone.
- **Passes.** The optimizer removes trivial phis, folds signed integer and boolean operations,
  and simplifies integer identities. When a branch becomes constant it drops the unreachable arm
  and updates phi inputs to match the surviving edges. Division, remainder and floating point
  keep their original semantics. The optimizer also reuses nontrapping arithmetic and lengths
  from dominating blocks, removes repeated null checks and drops unused pure values.
- **Memory.** A load can reuse an earlier load or a matching full-width store along a path with
  one predecessor per block. Joins, inliner guards, stores and calls invalidate prior loads.
  A checked reference load cannot take its value from a store or an unchecked load. The store
  and its write barrier stay in place.
- **Loop invariants.** What the loop computes afresh each time moves to its preheader if it cannot
  fail there. A field or length also moves ahead of its loop when only its register's type says the
  object is not null, as after a call. The moved load keeps its test in that case.
- **Bounds** ([Bounds.kit](../../jit/core/src/Bounds.kit)). A unit-step counter with a constant
  nonnegative start needs a dominating length guard on both the access and the increment, or
  the counted loop's entry and last-index tests. The previous index needs a positive start.
  A guard of `i < a.size - 1` also covers `i + 1`. A reverse counter starts at `a.size - 1`
  and tests `i >= 0` before the access and decrement. A constant or masked index can also fit
  a known allocation. An unproved access keeps its original fault site. Scalar field and element
  loads can target their pinned registers directly after the receiver and index checks. A load
  that still has to check its result uses a scratch register.
- **Back to registers.** A value takes the register it was made from where nothing else live needs it, else a new
  one in a slot past the frame's own. Phis left in different registers become moves on their edges.
- **What the host is told.** The code comes with how many slots it adds and which of them hold references; the
  image keeps both per body (`SavedBody`), and loading the code grows the frame and its reference map. Kit zeroes
  the new reference slots in the prologue. Code that is not loaded leaves the body's frame as it was.
- **What keeps its registers.** Stack traces and faults name the original instruction. A bounds or negative length
  fault reads its operands from that instruction's slots, so the code stores them there before it raises;
  `cast` and `ref.view` are not renamed. An allocation is of the type of the instruction's original destination.
- **No counters** in a body with a loop, as with pins. A body with none still counts its calls, and so tiers up:
  its new code is only ever entered by a call.

### Inlining

Calls in loops are inlined before SSA form ([Inline.kit](../../jit/core/src/Inline.kit)): direct calls and calls with
one target, of bodies of at most 16 instructions with no loop or handler, and not fallible.

- **The call is the way out.** A copy does only what can be undone by forgetting it: arithmetic, reads, branches, and
  writes once nothing after them can fail. Where the callee would fault, call, allocate or do anything else, the copy
  jumps to the original call, which runs the callee again from its start in a frame of its own. Faults, stack traces
  and slow paths are therefore the callee's own, and the host knows nothing about inlining. A callee that could fail
  after a write is not inlined.
- **Cold paths come free.** `ArrayList.get` is inlined although it can panic, and `add` although it can grow.
- **Guards.** A block of a copy that can fail ends in a branch to the call that is never taken as a branch
  (`br` without a register): the templates jump there. The edge keeps the arguments live through the block.
  An instruction that can fail is alone in its block, with a guard before it and one after it: the passes and
  the allocator take an edge to leave from the end of a block, so nothing else may run between the failure and
  that end. The call's block starts with no registers cached, and a template that runs with the pins off loads
  them again before it leaves.
- **Initialization.** A copy runs no initializer. Where `const.obj` or `const.entries` finds its class not yet
  initialized, it leaves for the call, and the program goes on from there.
- **Structs.** A callee's wide registers get storage of their own among the new slots, with the references in
  it in the frame's map. One the callee builds through byrefs rather than writing whole is zeroed first.
- **Registers** of the callee are new ones past the frame's slots, with the reference bits it had. Storage of
  a copy is not cleared when dead, so it can keep an object alive until the frame returns.
- **One level.** The copies' own calls are the way out, so nothing is inlined into a copy. A body gains at most 400
  instructions.

## Exceptions

The handler ranges stay in the IR, so compiled code carries only the offset of each handler block.

- The host names the handler blocks of a body, and the code sent back has the offset of each.
- A fault in a framed body needs no frame building: the stub passes kind and site to `Raise`.
- `ret` in a fallible body clears `rdx`, `ret.err` sets it, and a `.try` call branches on it.

## Generic instantiations

Generic code is shared between instantiations, so it holds no address of its own body. It reads a
**pool** through the frame, one word per value, mirroring a table word
([jit.md](../internals/jit.md#shared-generic-code)). The Kit JIT needs:

- a prologue that looks up the body and pool from the id in `eax`;
- one function that loads a value of the running process (`runtimeValue`), from the table next to the code or
  from the pool. Every template goes through it;
- the pool slot list in the code sent back.

The host says whether a body's code is shared, so `KIT_SHARE=0` holds for both compilers. Both share by
the same rule (equal bytes and pool slots), so a Kit template may put a constant that differs between
instantiations in the code, such as a field offset: that only keeps the code from being shared. An address
of the body's own must come from the pool; the host rejects shared code with a table reference.

## Wide values

A struct, an optional struct or primitive, and a byref take more than one slot. Their registers live in storage past
the register slots, as in C++ code, so both compilers' code can pass them to each other and the collector's
reference map covers the references inside. The templates are in [Wide.kit](../../jit/core/src/Wide.kit).

- **Description.** For each wide register the host sends its first slot, slots, size, the offset of the presence byte
  and payload if it is optional, its kind and the offsets of its references. Kit code never sees a type.
- **Prologue.** It zeroes the storage, since the collector reads byref bases and references in structs, and copies
  the wide parameters: an argument is the address of the caller's storage.
- **Results** are the address of the callee's storage, which the caller copies at once.
- **Stores** of a struct into an object or through a byref mark a card for each reference in it.
- **Byrefs** are an object (or null) and an offset, so the collector can move the object.
- **Frames.** A wide register alone asks for none ([above](#calls)).

## External functions

A C function, `exit` and a native of the runtime with a direct form are not compiled. Their code table entry is one
of three assembly routines ([stubs_sysv_x64.S](../../src/jit/os_cpu/sysv_x64/stubs_sysv_x64.S)), reached through a
few bytes that pass what to call in `r11`. No JIT is needed for them, so a precompiled program that binds C
functions starts none. The same file has the entry, unwind, slow-call and resume stubs.

## Stages

Each stage is one or a few commits, with its test program and sabotage checks.

1. **Frames and direct calls.** Framed prologue and epilogue, argument passing, call counter, faults
   in framed code, the runtime-address function.
2. **Loops.** Loop counter and OSR. Measure speed against C++ tier 0.
3. **Virtual and closure calls.**
4. **Generic instantiations.** Pools and shared code.
5. **Allocation and globals.** Inline bump allocation with a helper slow path, array and closure
   allocation, initialization checks, the remaining helper instructions, `switch` and `trap`.
6. **Exceptions.** Fallible results, then `throw` and handlers.
7. **Wide values.** Structs, byrefs and optionals.

Exceptions come late because they unlock few bodies here. Programs that use `try` or error results
more would rank them higher.

## Testing

- The comparison test (`tests/jit_kit.cmake`) grows one program per stage: same output as the C++
  JIT, including messages and stack traces, with `KIT_GC_VERIFY=1` and enough allocation to collect.
- It fails if the C++ JIT made any tier 0 code, and has every body of the compiler compiled.
- To show a missing write barrier, a program needs objects that are old (some 15 collections), a collection that finds
  no young reference in them, so that their cards are clean, and only then the store.
- Low tier thresholds force tier-up and OSR out of Kit code.
- The unit and language tests run with the Kit JIT as tier 0, which compiles lazily and so also works
  under `KIT_GC_STRESS`. Precompiled Kit code does not run under stress; `KIT_GC_VERIFY` covers it.

## Decided

- Generic instantiations come before allocation and exceptions.
- The Kit JIT is the tier 0 compiler of every run, so the existing tests check it
  ([jit.md](../internals/jit.md#who-makes-tier-0-code)).
- Kit code may be slower than C++ tier 0 at first.
