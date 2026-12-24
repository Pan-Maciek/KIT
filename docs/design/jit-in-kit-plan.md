# Plan: the whole JIT in Kit, working with AOT code

Status: proposal (2026-12-22), with three points [decided](#decided). Stages J1 to J5 are done and J6 is started
([progress](#progress)), except J4's checked-in seed ([left for before J7](#left-for-before-j7-a-checked-in-pair));
everything else is still to do.
It turns the direction in [self-hosted-jit.md](self-hosted-jit.md) into ordered work, and answers how
precompiled (AOT) code and the JIT share the job. Current state: [the Kit JIT so
far](../internals/jit-porting.md#the-kit-jit-so-far), [frames and calls](kit-jit-frames.md).

## Summary

1. **One compiler in Kit, used twice.** The same code generator runs in `kit build` (AOT) and at run time (JIT).
2. **The closed world replaces most speculation.** In our largest program 91% of executed trait calls have
   one possible target. The JIT proves about 2% of them today and guesses the rest from profiles.
3. **AOT code can be fully prelinked**, with no relocations in the code. Since J3, loading it is a mapping.
4. **Switching to JIT code needs no patching.** Calls keep going through the code table; a tier-up is one write.
5. **The C++ JIT can go before speculation is ported**, if the benchmarks in J0 confirm what we measured: bets
   gained nothing on these workloads.
6. **Struct and byref support comes first.** 64% of the Kit JIT's own live bodies need it, so without it the JIT
   can neither compile itself nor become fast.

## What was measured

Commit `35aa1ecd`, release build, i7-8700K, other work running on the machine. The runtime was instrumented
in a scratch copy. "The compiler" is `kit` itself (20,147 compiled bodies). It is one program, so treat
percentages as evidence, not as constants.

**Startup of `kit --help`.** With its AOT code: 325 ms, 155 MB. Ignoring that code and compiling lazily: 129 ms,
63 MB. `kit check hello.kit` takes about 0.74 s either way.

| Phase with AOT code | ms |
|---|---|
| Read the file and check its checksum | 37 |
| `image::load` and link | 64 |
| `load_reachable`: rebuild every body and type | 121 |
| Decode, check, patch, copy, fill pools | 42 |
| The rest (VM setup, running, exit), by subtraction | about 60 |

**Relocations in that code** (before J2). 8.8 MB of code has 234,971 relocations; their 64-bit immediates are 21% of it.

| Kind | Share | |
|---|---|---|
| `Pc` (an IR instruction's address) | 42% | could be a number |
| `Helper` | 38% | could be a load from the context |
| `Body`, `Counters` | 9% | known offsets in the image |
| Strings, immortals, type data | 11% | known offsets in the image |

**Trait calls while checking the compiler** (30.7 million, in tier 1 code; accessors compiled as field loads
are not counted):

| Possible targets in the closed world | Sites | Executed | Resolved without a guess today |
|---|---|---|---|
| One receiver class | 2741 | 68.5% | 0.0% |
| Several classes, one target body | 656 | 22.9% | 2.0% |
| 2 to 4 | 253 | 0.6% | 0.0% |
| 5 or more | 728 | 8.0% | 0.0% |

Profiles cannot recover the second row: only 10% of those calls see a single class, and the JIT bets on classes.
Today's proof (`sole_implementor`) skips every generic class and trait, and is used only in tiers 2 and 3.

**Reachability.** Tracing from `main` through types that are actually created leaves 8,916 of 20,147 bodies (56% of
the instructions). Types created by natives were approximated, so the exact count will differ.

**Tiers.** CPU seconds, best of two:

| | Default | Tier 0 only | No bets | No bets, SSA or inlining |
|---|---|---|---|---|
| `kit check compiler` | 9.3 | 9.9 | 8.9 | 8.8 |
| `collections` | 0.30 | 0.62 | 0.30 | 0.57 |
| `ssa` | 0.48 | 1.26 | 0.48 | 1.00 |
| `licm` | 0.27 | 0.83 | 0.27 | 0.72 |
| `collatz` | 1.18 | 1.71 | 1.18 | 1.60 |
| `binary_trees` | 12.2 | 10.4 | 12.3 | 10.4 |

- The compiler row says little about the optimizer: 57% of its samples are in one quadratic loop,
  `RegionRules.call` in [SemaRegions.kit](../../compiler/frontend/sema/SemaRegions.kit), and that body has a struct
  register, so SSA never sees it. Fix the loop before using this workload as a gate.
- `binary_trees` gets 18% *slower* with SSA and inlining. Find out why before copying either.
- C++ runtime code is 6% of the compiler's samples. The rest is compiled code and libc.

**The Kit JIT**, before J1. It compiles 14,194 of the compiler's 20,147 bodies and 367 of its own 719. All but 4 and 3 of the
rest are refused up front, for a struct, byref, handler or unresolved call. A cold `kit check hello.kit` that compiles 2,537 bodies with it takes
0.91 s against 0.53 s in C++, which includes compiling the Kit JIT itself on the way.

**A call,** in a loop calling a one-instruction leaf: through the code table 1.4 ns, direct 1.1 ns, direct with a
counter in the callee 1.35 ns.

## Review of the current Kit JIT

**Keep:**

- Bytes in, bytes out. A compilation is a pure function of its description. That makes requests easy to record,
  replay and compare, and lets another thread or `kit build` run the same code.
- The assembler as its own module, typed operands, and scratch memory in an arena per body.
- The same frame and register rules as C++, so the two mix freely during the move.
- One function (`runtimeAddress`) for every runtime address. J2 becomes a change in one place.

**Change:**

| Problem | Consequence | Change |
|---|---|---|
| The host decides things: frame elision, accessors, initialization checks, call targets | C++ keeps policy | Send facts, decide in Kit |
| Each body is described alone | No inlining, no whole-program facts | The compiler asks for callee bodies and facts by id |
| The result is code, relocations and a pool | No OSR, handlers or optimized frames | Add a site table, loop entries and handler offsets |
| Templates write straight to the assembler | Nothing to optimize or allocate registers for | Keep for tier 0; tier 2 gets its own pipeline (J6) |
| Output is an `ArrayList<UByte>` built byte by byte | Slow | Write into a caller-owned buffer |
| It runs in its own VM, compiled lazily by the C++ JIT | Cannot stand alone | J4 |

## Target architecture

```text
             kit build                                  at run time
  IR ──► world facts ──► Kit compiler ──► prelinked   ┌───────────────────────────────┐
              │          (T0 or T2)       image ─────►│ kitrt: GC, loader, helpers    │
              └── stored in the image ───────────────►│  app VM ──request──► JIT VM   │
                                                      │         ◄──code─────  (AOT,   │
                                                      │                    never JITs)│
                                                      └───────────────────────────────┘
```

- **C++ keeps** the GC, object layout, natives, unwinding, executable memory and the code table.
- **Kit gets** code generation for all tiers and every policy: when to tier up, what to inline, what to assume.
- **The JIT runs in its own VM** (heap, stack, types), as `KIT_JIT_KIT` does now. It never sees an application
  object, so a moving collection in the application cannot disturb it, and it can later run on its own thread.
- **The JIT is itself AOT code.** Its VM has no compiler: reaching an uncompiled body there is a fatal error, and
  the build proves there is none.

**Tiers:**

| | Made by | Uses | Role |
|---|---|---|---|
| T0 | JIT | Templates | First call in `kit run`; where a later failed guess resumes |
| T2 | `kit build`, or the JIT when hot | World facts, SSA, registers. No guesses | The normal code of a built program |
| T3 | JIT, or `kit build --pgo` | T2 plus profile bets | Only if measurements justify it (J8) |

## What the closed world allows earlier

**Yes: most of the strong optimizations do not need to wait for run time.** HotSpot must guess that a class has no
other implementor and be ready to undo it. Kit loads no modules after linking, so the same fact is permanent, holds
in AOT code, and needs no guard or deoptimization.

| Fact computed at link time | What it allows |
|---|---|
| Types ever created, methods ever reached | Fewer bodies; smaller dispatch tables and metadata |
| One target for a call | A direct call and then inlining, keeping only the null check |
| Two to four targets | Compare and call directly, with no "none of these" path |
| Fields never written after construction; globals with constant initializers | Reuse loads across calls; fold constants |
| What a call may write, allocate or throw ([effects](../internals/effects.md) already infers most) | Keep values in registers across calls |
| Arguments that never escape | Scalar replacement, frame allocation |
| Parameters that are never null or always one constant | Fewer checks |
| Final layouts and type ids | Constants in code instead of loads or relocations |

**What still needs a run:** hot and cold paths, common branch directions, which of five or more targets
dominates, loop counts, and the actual CPU.

**When the facts would be wrong.** Each of these must be handled before a fact is used:

- **Natives create objects.** A native has to declare the types it can return or store.
- **Endless generic nesting.** The walk stops at 8 levels and compiles deeper types on first call, so types can still
  appear at run time. Facts about such a generic family must hold per declaration, not per instantiation.
- **"Already initialized" is not a build-time fact** unless the initializer ran at build time.
- Facts belong to one image. [Live sessions](live-sessions.md) use a fresh VM per version, so they stay valid.
- `kit run` should not pay for a full analysis at each start. It computes cheap facts on demand; behaviour is the same.

## What this model gains and loses

**Gains**

- Fast start, once loading is a mapping (J3). Code pages are shared between processes and never written.
- Good code from the first call, with no warm-up and no deoptimization for facts the linker proved.
- Slow optimizations are affordable, since the build pays for them.
- The JIT only handles what a build cannot know, so it compiles much less.
- One code generator to test. An AOT bug and a JIT bug are the same bug, reproducible offline from a recorded request.
- Later, a program whose every body is compiled could ship without a JIT or writable code memory.

**Losses**

- No loading of code or plugins into a running program.
- AOT code must target a baseline CPU. Newer instructions need the JIT or a second version of a function.
- Without a profile, AOT code cannot tell hot from cold: larger code, plain block layout, cautious inlining.
- A small change can alter a fact used everywhere, so machine code caches poorly between builds.
- A second heap in each process that uses the JIT.
- Bootstrapping needs a native seed for each platform. A miscompiled JIT can miscompile its successor.
- C++ sanitizers and asmjit's listing no longer cover the compiler. We need our own.

## Can the AOT code be prelinked?

Yes, completely. The type tables already name each other by offset, which was the hard part.

| In code today | Prelinked form |
|---|---|
| Helper address | `call [r12 + n]`: a table in `JitContext` |
| `Pc` | A 32-bit site number stored in the frame |
| `Body`, counters, strings, immortals | Address relative to the instruction: data is mapped at a fixed distance from the code |
| Type offsets, field offsets, body ids | Constants: types are laid out by the build |
| Pools of shared generic code | Prebuilt tables of the same offsets and ids |

A **site number** indexes a table made with the code: source position, inlined callers, live references, handler.
The same table serves AOT and optimized code, and replaces the pointer into the IR, so a program that never tiers up
never has to decode its IR.

**The file** gets three mapped parts: code (read and execute, shared), constant metadata (read only, shared), and
initial data such as counters and immortal objects (private, copied on write). It works at any load address.

**How to produce it.** Do not rewrite layout in Kit first. `kit build` already loads the program into a VM to
precompile it, so save that VM's type arena, literals and body table. Three things in the arena still hold process
addresses and must become ids: type arguments (`Type::ref_type`), `InterfaceEntry::bodies`, and
`MethodTable::gvm_ids`.

**Pairing.** Prelinked code fits one runtime. Store a hash of the runtime ABI (context and object offsets, helper
order, frame rules, CPU baseline). On a mismatch, ignore the code and use the JIT, rather than stopping.

The existing design plans [native object files](self-hosted-jit.md#6-delivery-and-bootstrap) for a system linker.
This replaces them: nothing outside the image has to link against the code.

## How prelinked code hands over to JIT code

Every body has an entry in the code table, and compiled code calls `[r14 + id*8]`. Prelinked code does the same: the
id is a constant and the table is reached through a register, so nothing needs a relocation.

| Event | What happens |
|---|---|
| Start | Entries point at the AOT code, or at the stub that compiles on first call |
| A body gets hot | Its call or loop counter reaches the limit and calls `Hot`; the runtime sends a request to the JIT |
| New code is ready | One write to the table. Every later call uses it, from AOT or JIT code alike |
| A call is already running | It finishes in the old code, or moves over at its next loop header |
| A guess fails (T3 only) | It resumes in baseline code; the table entry goes back to the AOT code |

AOT code is never modified or freed, so there is no code patching and no synchronizing of instruction streams.

**Moving a running loop** is the one part that gets harder. Today both sides keep every value in its frame slot, so
only an address is needed. Optimized AOT code keeps values in registers, and may have merged or removed them. So each
loop header gets an entry in the site table saying where each live IR register is. Leaving code writes those values to
their plain slots; entering code loads from them. The slot layout is the common format between all versions, for
failed guesses too.

**Direct calls** between AOT bodies saved about 0.3 ns per call at best, and most of that goes to the counter.
Inlining is worth far more. Keep the table first; reconsider in J8. If they come, the callee's counter can also do the
redirecting: it stays past its limit, so an old direct caller falls into the stub that jumps through the table (2.4 ns).

## Work

Sizes are relative: S, M, L. J1 and J2 can overlap, and so can J3 and J5.

| Stage | Work | Done when |
|---|---|---|
| **J0 Measure** (S) | Fix the quadratic `RegionRules.call`. A benchmark set with long enough runs, including a program with truly mixed receivers. Keep the counters used above: coverage, relocations, startup phases, call targets | One command prints them; the `binary_trees` slowdown is explained |
| **J1 Finish tier 0** (L) | Structs, byrefs and optionals, `throw` and handlers, C binding stubs. | It compiles 20,147 of 20,147 bodies and all of its own; every test passes with no C++ tier 0 |
| **J2 Code without relocations** (M) | Helper table, site numbers, relative data. The C++ tiers adopt the new `pc`; C++ tier 0 also the rest when precompiling, so there is one format | No relocations left in AOT code; it is at least 10% smaller |
| **J3 Prelinked image** (M) | Save the VM state at build time, map it at start, create `FnBody` and decode IR on demand, check the ABI hash | `kit --help` starts faster with AOT code than without. Target: under 30 ms |
| **J4 The JIT stands alone** (M) | Embed the prelinked JIT in `kitrt`; make self-compilation fatal; small assembly file for the entry, unwind, slow-call and resume stubs; own executable memory; seeds in pairs | The Kit JIT is the default for tier 0, which runs with no asmjit call; a clean clone builds; two generations are identical |
| **J5 World facts** (M) | Whole-program analysis in Kit at link time, stored in the image, used for pruning and direct calls | At least 85% of executed trait calls in the compiler are direct; a debug mode checks every fact at run time |
| **J6 The optimizer** (L) | See below. First for AOT, where there is no OSR, then in the JIT | Matches or beats C++ tiers 2 and 3 on every J0 benchmark |
| **J7 Delete the C++ JIT** (S) | Remove `src/jit/cpu`, `ssa`, `inliner`, tier policy and asmjit | Roughly 8,000 lines of C++ gone; all tests pass |
| **J8 By evidence** | Profile-guided builds, bets and deoptimization, direct calls, compiling on another thread, programs without a JIT, a runtime that never reads IR | Each needs a benchmark that shows the gain first |

### Progress

**J0.** The quadratic loop is gone: a call site holds the index of its region records. `kit check compiler` went from
7.9 s to 4.7 s. The rest of J0 is open.

**J1.** The Kit JIT makes tier 0 code for every body of the compiler (20,891 of 20,891) and of its own image, and the
stubs of C functions and natives. A body it lacks is an error. The unit and language tests pass with it as the only
tier 0 compiler ([how it works](kit-jit-frames.md#wide-values)). What it costs, against C++ tier 0, in CPU time on a
release build with startup included:

| | Nothing tiers up | Normal run |
|---|---|---|
| `collections` | 1.17× | 1.08× |
| `ssa`, `licm` | 1.40× | not measured |
| `binary_trees` | 1.31× | 1.01× |
| `collatz` | 3.36× | 1.03× |
| `check compiler`, nothing precompiled | not measured | 1.12× |

The C++ templates keep values in registers within a block, and divide by constants without a division, which is
probably what `collatz` shows. The last row includes compiling the JIT itself.

**It became the default in J4** (decided), although `kit build` makes slower tier 0 code with it until it uses tier 2
(J6).

**J2.** Done. A frame records a site number, helpers are called through the context, and every other value is
loaded from one table in front of the code, which the build links. The code bytes are the same in every process.
For the compiler image:

| | Before | After |
|---|---|---|
| Code, C++ tier 0 | 8.77 MB | 7.67 MB (−12.5%) |
| Code, Kit tier 0 | 10.85 MB | 9.45 MB (−12.9%) |
| Places the loader writes in the code | 240,374 | 0 |
| Table words it fills | – | 15,566 |
| The `kit` executable | 24.5 MB | 18.6 MB |
| `kit --help`, CPU time | 316 ms | 285 ms |

Tier 0 code is not slower for the extra loads: 0.91× to 1.00× of the CPU time before, on the compiler, `collatz`
and `binary_trees`.

**J3.** Done. The build saves the types, literals, bodies and linked code of the VM it compiled in, and `kitrt` maps
them ([jit.md](../internals/jit.md#precompiled-code)). A body is made, and its function decoded, on its first call.

| | Before | After |
|---|---|---|
| `kit --help` | 285 ms | 13 ms |
| Its memory | 155 MB | 27 MB |
| A small program (`fib`) | 5.7 ms | 1.9 ms |
| `kit check` of the compiler, memory | 540 MB | 480 MB |
| The `kit` executable | 18.6 MB | 20.2 MB |

Without AOT code `kit --help` took 129 ms, so AOT code now pays off from the first start. Longer runs take the same
time as before. Code of another runtime build is ignored, by a hash of the runtime's sources. Two things differ from
the plan above:

- The type arena is copied (1.3 MB, under 1 ms), because it grows while the program runs.
- `kitrt` no longer compares the image's checksum at startup, since that reads the whole file.

What is left of the 13 ms is mostly decoding and linking classes (3.4 ms), making the types (2.6 ms) and the first
calls. Stack traces decode the function they name, so no separate table of sites is needed.

**J4.** Done, except for the seed. The Kit JIT is the tier 0 compiler of every program, `kit build` included, and
the runtime carries it precompiled ([jit.md](../internals/jit.md#who-makes-tier-0-code)). The entry, unwind,
slow-call, resume and external-function stubs are assembly and code goes into memory of our own, so tier 0 makes no
asmjit call (`KIT_NO_ASMJIT=1` checks it in the tests). The JIT's Vm compiles nothing at tier 0. The build makes the
JIT with the C++ JIT and then with itself; `jit_kit_generations` requires the next generation to be identical. A
clean clone builds as before, from `bootstrap/kit.kimg`.

Release build, i7-8700K, CPU time unless said otherwise. "Before" is J3:

| | Before | After |
|---|---|---|
| `kit --help` | 11.7 ms | 11.3 ms |
| `kit check` of the compiler | 4.33 s | 4.42 s |
| `kit test tests/language/*.kit`, which compiles as it runs | 2.27 s | 2.59 s (2.37 s with `KIT_JIT_KIT=0`) |
| `collatz`, built; no tier-up | 1.14 s; 2.06 s | 1.09 s; 8.30 s |
| `ssa`, built; no tier-up | 0.23 s; 0.60 s | 0.23 s; 1.15 s |
| `binary_trees 16`, built; no tier-up | 0.38 s; 0.41 s | 0.39 s; 0.56 s |
| `strings 100000 0`, built; no tier-up | 0.20 s; 0.28 s | 0.20 s; 0.61 s |
| `kit check` of one example (`fib`, `sort`, `split_bill`) | 0.54 s | 0.56 s |
| Loop of 100M calls of a C function (`popcount`) | 0.50 s | 0.56 s |
| Starting the JIT, then the first body | – | 0.8 ms, then 1.7 ms |
| Precompiling the compiler (packaging `kit`) | 2.6 s | 4.0 s |
| A small built program | 3.69 MB | 5.01 MB |
| The `kit` executable | 20.2 MB | 23.1 MB |

Tier 0 code made by the Kit JIT was the slower of the two (up to 4× where nothing tiers up). It now has a register
cache, constant division and jump alignment ([registers](kit-jit-frames.md#registers)), which brought the
no-tier-up times of the built benchmarks above to those of the C++ templates or within 20% of them.
The executables grew by the JIT segment, of which 0.87 MB is code.

**J5.** Tier 0 code of the Kit JIT makes trait calls with one possible method directly
([how](kit-jit-frames.md#calls)). Measured first: trait calls executed while checking the compiler (27.3 million at tier 0, C++ JIT, nothing
tiering up; accessors compiled as field loads are not counted), by the targets that class declarations alone allow,
with no analysis of which types are created:

| | Executed |
|---|---|
| One implementing class (all of them a generic class behind a generic trait, mostly `ArrayList` behind `List`) | 79.9% |
| Several classes, one target function | 10.1% |
| 2 to 4 targets | 0.7% |
| 5 or more | 8.5% |
| `Any` | 0.7% |

So the 85% target needs no reachability walk, and no declarations from natives. It does need the first row: the target
there is generic, and its body follows from the receiver's static type, as type arguments are invariant. The runtime
derives this from the classes it loads; a Kit analysis and an image section can wait for a fact that needs more, in J6.

In the compiler 4833 call sites became direct and 2 with a known target did not. Where nothing tiers up, parsing and
formatting the compiler took about 1.5% less CPU time (1201 to 1183 ms, one program); with tiering there is no
difference, as hot code is the C++ JIT's, which does not use these facts. The gain is expected from inlining them in J6.

**J6, first slice: registers.** `KIT_AOT_OPT=1` makes `kit build` pin hot IR registers to machine registers for
whole bodies ([how](kit-jit-frames.md#registers-across-blocks)). It is the allocator alone, over IR registers and
under the tier 0 templates, not yet SSA or a pipeline of its own. The compiler and the JIT built with it pass the
language tests under GC verification and make the same images. CPU time in ms of built programs, best of 5, on a
machine with other work on it, so read differences under 10% as noise:

| | Tier 0, no tier-up | With pins | Tier 0 and the C++ JIT's tiers |
|---|---|---|---|
| `sort 20000` | 394 | 215 | 236 |
| `licm` | 454 | 316 | 110 |
| `collatz` | 674 | 423 | 370 |
| `ssa` | 623 | 568 | 245 |
| `collections` | 786 | 771 | 400 |
| `primes` | 967 | 976 | 851 |
| `strings` | 349 | 354 | 236 |
| `binary_trees 16` | 606 | 648 | 554 |

Building the compiler takes 5 to 10% longer. To beat tiered code, and so to be on by default, it needs what the
C++ tiers have and it lacks: inlining (`collections`, `ssa`), and moving work out of loops (`licm`). Next:

**J6, second slice: SSA.** A body with a loop, no handler and no `.try` call now goes through SSA form before the
registers are pinned ([how](kit-jit-frames.md#ssa-form)): copy propagation, trivial phis, reuse of arithmetic, lengths
and loads, null checks already made, and loop-invariant code moved to preheaders. Loop headers are aligned to 16
bytes. The compiler built this way passes the language tests under GC verification and makes the same images. CPU
time in ms of built programs, best of 7, i7-8700K, with other work on the machine:

| | Tier 0, no tier-up | Pins alone | SSA and pins | Tier 0 and the C++ JIT's tiers |
|---|---|---|---|---|
| `ssa` | 610 | 557 | 356 | 238 |
| `licm` | 442 | 309 | 268 | 109 |
| `strings` | 322 | 274 | 245 | 207 |
| `primes` | 961 | 953 | 832 | 828 |
| `collatz` | 661 | 419 | 415 | 367 |
| `sort 20000` | 377 | 210 | 243 | 233 |
| `collections` | 689 | 680 | 697 | 377 |
| `binary_trees 16` | 434 | 506 | 539 | 409 |

Tight loops move by tens of percent with where their code lands: `sort` took 209 ms with headers aligned to 32 bytes,
which made `ssa` twice as slow, and 295 ms unaligned. `binary_trees` is slower than unoptimized code because more is
promoted: a slot keeps the reference it held until something else is written there.

**J6, third slice: inlining.** Calls in loops to small bodies are copied in, and a copy that would fault, call or
allocate goes to the call itself instead, before it has written anything ([how](kit-jit-frames.md#inlining)). It took
`collections` from 697 to 235 ms, under the 376 ms of the C++ JIT's tiers. The other benchmarks have no call in a
loop that qualifies and did not move. The compiler built with it runs in the same time and is 5% larger than without
`KIT_AOT_OPT`.

**J6, dead slots.** `binary_trees` was slower with the optimizer than without because it kept dead trees alive: pins
alone and SSA alone each did, and the live heap after a collection reached 33 MB against 20 MB. Optimized bodies now
[clear dead reference slots](kit-jit-frames.md#registers-across-blocks) before what may collect, and the live heap
and collections are those of tier 0. [`tools/bench.py`](../../tools/bench.py) reruns the tables above.

**J6, loads ahead of loops.** `licm` kept `scale.factor` in its loop, as `scale` came from a call, and pins went to
values that the cache already carried ([what moves](kit-jit-frames.md#ssa-form),
[what is pinned](kit-jit-frames.md#registers-across-blocks)). CPU time in ms, `tools/bench.py`:

| | Tier 0, no tier-up | `KIT_AOT_OPT` | Tier 0 and the C++ JIT's tiers |
|---|---|---|---|
| `licm` | 440 | 108 | 109 |
| `collections` | 692 | 188 | 375 |
| `ssa` | 608 | 340 | 238 |
| `collatz` | 668 | 405 | 366 |
| `sort` | 376 | 217 | 231 |
| `primes` | 547 | 448 | 470 |
| `strings` | 306 | 209 | 205 |
| `binary_trees` | 419 | 436 | 424 |

`ssa` is the one well behind.

**J6, code without loops.** Most of a large program's code has none, so the benchmarks said little about it. The
compiler formatting its sources (`compiler_fmt` in `tools/bench.py`) took 1.53 s of CPU built plain and 1.41 s
with `KIT_AOT_OPT`, nothing tiering up. Now every body without a handler or `.try` call goes through SSA form,
and calls are inlined up to 16 instructions, not 48:

| | ms, no tier-up | Binary, against plain |
|---|---|---|
| Loops only, 48 (before) | 1413 | +874 KB |
| Every body, 48 | 1331 | +545 KB |
| Every body, 16, call counters kept (now) | 1364 | +398 KB |
| Every body, 16, no counters | 1293 | +234 KB |
| Every body, no inlining, no counters | 1295 | −426 KB |

`collections` keeps what inlining gave it at 16. The counters cost 5%, and are kept so that hot code is still
found: with tier-up on, 1233 ms with them and 1274 without. Two pins in place of four made `ssa` 296 ms (from 343)
and `sort` 162 (from 189), and cost `collections` and the compiler: registers need a real allocator, not another
count.

**J6, register allocation.** A [linear scan](kit-jit-frames.md#registers-across-blocks) over all six cache
registers replaced the four pins. CPU time in ms, `tools/bench.py`, nothing tiering up in the first two:

| | Four pins | Linear scan | Tier 0 and the C++ JIT's tiers |
|---|---|---|---|
| `sort` | 188 | 156 | 232 |
| `collections` | 188 | 161 | 375 |
| `licm` | 108 | 94 | 108 |
| `ssa` | 343 | 295 | 239 |
| `collatz` | 405 | 403 | 364 |
| `primes`, `strings`, `binary_trees` | | within 3% | |

`compiler_fmt` did not move (within 1%). Allocating in bodies without loops gained nothing and added 220 KB, so
they keep the cache alone. What was left out: splitting ranges, and registers beyond the cache's six.

Next:

1. Inline what the loops of real programs call and this cannot: callees with loops, closures, fallible callees and
   calls inside copies. Calls that may fail after a write need the site table to record inlined callers.
2. More simplification on the SSA: value numbering of loads across blocks, bounds checks, induction variables (`ssa`).
   The call a copy leaves for counts as a write, so loads are not hoisted out of loops with inlined code.

#### Left for before J7: a checked-in pair

Without the C++ JIT, `kitrt` and a native seed of the JIT have to run `bootstrap/kit.kimg`. None is checked in: the
seed would go stale at once, as `runtime_abi()` hashes every C++ source and the build options. A pair needs:

- **An ABI identity of what compiled code depends on**, in place of that hash: the layout that `write_layout` gives the
  JIT and the other offsets compiled code holds (object headers, `MethodTable`, `Task::Frame`, `JitContext`), the
  helper order, `ValueKind` and `SavedBase`, the saved format and image versions, the frame, register and stub rules,
  and the CPU baseline. Debug and release runtimes must have the same one, which needs checking.
- **The seed** in `bootstrap/`: the JIT segment as it is (about 1.3 MB, through Git LFS). Linux and macOS have the same
  calling convention, so one x86-64 seed may serve both; that also needs checking.
- **The build**: append the seed to `kitrt` instead of precompiling with the C++ JIT, then build the next generation
  with it, as now.
- **Changing the ABI**: the old `kitrt` with the old seed compiles the new seed. The layout is already an input of the
  JIT; what it assumes and is not told (helper numbers, frame rules) has to change in two steps.
- **A way to promote and check it**, like `kitc-gen.sh`, and a clear message for a clone without LFS.

### J6: a new optimizer, not a translation

Translating `ssa.cpp` would carry over what limits it. It turns SSA back into IR and runs the templates, so values
return to their slots between blocks. It also refuses any body with a struct, byref or handler: 21% of the
compiler's live bodies and 64% of the JIT's. The passes and their tests are worth reusing. The pipeline is not.

```text
IR ──► SSA ──► simplify ──► inline (world facts) ──► simplify ──► checks, loops ──► registers ──► asm-x64
```

1. SSA from IR, with **structs split into fields from the start**, and errors and handlers as ordinary edges.
2. Inlining driven by world facts, repeated with simplification. The site table records inlined callers.
3. The passes that exist today: value numbering, load forwarding, null and bounds checks, loop-invariant code.
4. Linear-scan register allocation across blocks and calls. References are written to slots at calls and listed in
   the site table, so the moving GC needs nothing new.
5. Entering from a running loop (needed only in the JIT).

Use arena memory and dense numeric ids throughout. This is the arena work's first large user.

### J4: bootstrap

A clean clone today has `bootstrap/kit.kimg`, which contains only IR. Without the C++ JIT nothing could run it.

- **Check in one more seed per platform:** the prelinked JIT. `kitrt` plus that seed can run `kit.kimg`, which then builds
  everything else, so only the JIT must be native. Its code is 0.64 MB unoptimized and unpruned; expect the whole seed
  to be around 1 MB. Each promotion adds that to the repository's history.
- **Changing the ABI.** The old JIT gets the new runtime's layout as input, as it does now, and produces code for it. The
  previous `kitrt` and seed therefore build the next pair. Promote runtime ABI and seed in one commit; CI compares hashes.
- **Trust.** Build generation N+1 with N, then again with N+1, and require identical bytes. Keep previous pairs in
  `build/stage/`, and tag the last commit with a C++ JIT as the path from source.

## Testing without the C++ JIT

- The [recorded outcomes](../internals/jit.md#testing) stay the main oracle, now run with T0 and T2 and compared.
- **Recorded requests:** before J7, save requests from the test suite and the compiler, with results. Afterwards they
  are a fast regression set that needs no VM.
- Force every body to T2, and separately force a switch at every loop header.
- Keep `KIT_GC_VERIFY` runs over T2 code. A wrong site table is the likeliest serious bug.
- Print Kit's own listing from the assembler, since `KIT_JIT_DUMP` and two tests rely on asmjit's.

## Risks

| Risk | Response |
|---|---|
| Struct support is larger than it looks | It is first. Everything after J1 depends on it |
| Two JITs live side by side for a long time | No new features in the C++ JIT. J6 is measured against it, then it goes |
| Dropping bets hurts programs we did not measure | The mixed-receiver benchmark decides before J7. If it regresses, bets move from J8 into J6 |
| The JIT is slow until it optimizes itself | AOT T2 compiles the JIT first; track compile time per body from J1 |
| A wrong fact silently breaks a program | J5's checking mode runs in the test suite |

## Decided

1. **The C++ JIT is deleted before bets and deoptimization are ported.** It avoids porting the most intricate part
   first, for a gain we could not measure. The mixed-receiver benchmark of J0 still tells whether they come back.
2. **A native seed in git is fine, through Git LFS.** `.gitattributes` already sends everything in `bootstrap/` there,
   as `kit.kimg` is today, so the seed only has to live in that folder. A clone without LFS gets a small text file
   instead: the build should recognize one and say so.
3. **`kit build` compiles everything at T2 to start with.** An option for tier 0 comes if build time or size becomes a
   problem.
