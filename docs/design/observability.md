# Runtime Observability, Profiling, Heap Analysis & Debugging

**Status: design draft (2026-12-15).** Design #8 in [roadmap.md](../roadmap.md#design-track).
Companion to [tooling.md](tooling.md) (static/editor tooling: `kit fmt`, `kit lsp`, `kit doc`,
semantic CLI, VS Code). Relates to [jit.md](../internals/jit.md),
[jit-optimizations.md](../internals/jit-optimizations.md), [memory.md](../internals/memory.md),
[errors.md](errors.md), and [ir-v2.md](ir-v2.md) (P6 source positions).

## 1. Goals & Architectural Principles

Kit's runtime already tracks substantial internal telemetry—`JitStats` and asmjit listings
([src/jit/jit.h](../../src/jit/jit.h)), T1 `BranchProfile` / `ReceiverProfile` keyed by stable
`!site` IDs ([src/vm/profile.h](../../src/vm/profile.h)), and a precise GC with exact
`MethodTable` reference maps ([src/runtime/heap.h](../../src/runtime/heap.h)). Today those are
only exposed as ad-hoc stderr logs (`KIT_JIT_DUMP`, `KIT_LOG=gc,jit`, `--gc-stats`).

This design turns them into a cohesive observability suite built for **both human engineers and AI
coding agents**:

1. **Record once, query slices.** Runtime capture writes compact, versioned artifacts (`.kprof`
   for profiling/JIT/GC events, `.kheap` for heap snapshots). Query commands slice, aggregate, and
   diff those artifacts as compact text or `--json`—so an agent never has to ingest tens of
   thousands of lines of raw stderr assembly or a 100 MB heap dump.
2. **Unified with future PGO.** The `.kprof` profile format carries the exact T1 `BranchProfile`
   and `ReceiverProfile` data keyed by `!site` IDs that `kit build --pgo` will consume later.
3. **External to `std`.** Profiling, JIT dumping, and heap snapshots are controlled exclusively via
   CLI flags, runtime environment variables, OS signals, and `kit debug`—**not** exposed as `std`
   library APIs.
4. **Zero overhead when off.** Normal `kit run` and standalone executables pay nothing unless
   specific collectors are enabled.

---

## 2. Unified Profile Artifact (`.kprof`) & Query CLI (`kit prof`)

Profiling is enabled at launch (`kit run --profile out.kprof ...`, or `KIT_PROFILE=out.kprof` on
standalone executables), with opt-in collectors so overhead matches what is requested:

| Section | Collector | What it records |
|---|---|---|
| **CPU / Timing** | Sampling (default) and/or instrumented (`--time-methods`) | Self & inclusive execution time, call stacks, exact call counts & latency percentiles |
| **Memory / Allocations** | Allocation sampling (default) and/or per-method exact counters | Bytes & object counts allocated per `(method, allocated type)` and call stack |
| **JIT & Optimizations** | Always cheap when enabled | Tier transitions (T0→T1→T2/T3), OSR entries, code bytes, inlining decisions, checks elided, pinned loops, uniform accessors, deopt sites & reasons, optional generated code |
| **T1 Profiles (PGO)** | Collected from existing `Profile` tables | Per-`!site` branch taken/total counts and receiver `MethodTable` histograms |
| **GC** | Hooked into GC cycle boundaries | Per-collection pause times, gen (young/old), bytes reclaimed, promotion rates |

### Query interface (compact text by default, `--json` for agents/scripts)

```sh
kit prof top run.kprof                    # hottest methods by time, allocations, or call count
kit prof fn run.kprof <name>              # deep view: timing, allocs, branches, receivers, deopts
kit prof gc run.kprof                     # GC pause percentiles (p50/p95/p99/max) & churn
kit prof diff before.kprof after.kprof    # before/after delta: time, allocs, GC, tiers, code size
kit prof export run.kprof --format folded|chrome-trace   # FlameGraph / Speedscope / Perfetto
```

---

## 3. Method Execution Time & Per-Method Allocation Profiling

Two complementary collection modes serve different investigation needs:

### 3.1 Low-overhead sampling (default for `--profile`)
- **CPU sampling:** A periodic timer/signal (e.g. 1–4 ms) walks Kit's own `Task::Frames` stack
  directly, recording exact Kit function IDs (and source lines, from the images' position tables). Gives
  unbiased self time, inclusive time, and flamegraph call paths at ~1–2% overhead.
- **Allocation sampling:** Hooks TLAB / slow-path refills (or samples every N KB allocated) and
  attributes allocated bytes and object counts to the current `Task::Frames` stack and allocated
  `MethodTable`. Pinpoints which methods drive GC pressure without slowing down every bump-pointer
  allocation.

### 3.2 Targeted exact method measurement (`--time-methods <glob>`)
- Instruments entry and exit of functions matching `<glob>` (e.g. `--time-methods "parse*"` or
  `--time-methods "Sema.*"`):
  - Exact call count
  - Inclusive & self wall-clock / CPU time (total, min, p50, p95, p99, max)
  - Exact **bytes and objects allocated** inside the method (self & inclusive), computed cheaply by
    snapshotting the per-task allocation byte/object counter on entry and exit
  - Ideal for before/after micro-investigations and automated agent optimization loops.

---

## 4. JIT Code & Optimization Inspection

> **Note:** Exact subcommand/flag ergonomics here are still open and will be refined as Stage O1
> is prototyped. The core capability requirements are settled below.

### 4.1 Runtime-captured inspection (primary)
Most interesting JIT behavior—tier-up decisions, T1 receiver/branch bets, speculative inlining,
and deoptimizations—only happens under real workloads:

- Capture structured per-function JIT compilation records during a profiled run (into `.kprof` or
  a dedicated JIT report), recording for each compiled version:
  - Function name, generic instantiation/sharing info, tier (T0/T1/T2/T3), code size in bytes
  - Optimization summary: inlined callees (and rejection reasons), elided null/bounds checks,
    pinned loop registers, uniform-field devirtualizations, speculative guards
  - Deoptimization events: site (`!site` / block / source line), failed assumption (e.g. receiver
    mismatch, pruned branch taken), fallback tier
  - Generated x86-64 disassembly (from asmjit's listing) alongside the corresponding KIR / SSA view
- **Diffing (`before` vs `after`):** Compare two runs for a target function—tier reached, code
  bytes, check elisions, deopts, execution time, and assembly diff—giving agents tight feedback
  when tuning either Kit code or JIT passes.
- **Linux `perf` integration (`--perf-map`):** Emit `/tmp/perf-<pid>.map` on JIT compilation so
  system-level `perf record`/`perf report` can symbolize Kit JIT frames natively.

### 4.2 Offline / forced-tier inspection (secondary, nice-to-have)
- Compile a single function directly to a requested tier without running `main` (e.g.
  `kit jit inspect file.kit --fn fib --tier 2 [--json]`, optionally feeding an existing `.kprof`
  for tier-3 speculative compilation) for rapid compiler/JIT debugging and regression tests.

---

## 5. Heap Snapshots & Memory Analysis (`kit heap`)

Because Kit's GC is **precise** (`MethodTable` headers + exact object reference bitmaps), heap
analysis has exact type identity and exact pointer graphs with zero false positives.

Three escalating levels of detail, triggered via CLI flags, runtime env vars, OOM, OS signals
(`SIGUSR1`), or `kit debug` breakpoints (never via `std` APIs):

1. **Allocation profiling (in `.kprof`, §3.1–§3.2):**
   Attributes allocation rate (bytes & objects) by type and allocating method.
2. **Live heap histogram (`--heap-summary`):**
   A single GC-safe heap walk grouping live objects by `MethodTable`: instance count, shallow
   bytes, % of live heap, and young vs old generation breakdown. Fast, small, and directly
   consumable as JSON by an agent.
3. **Full heap dump (`.kheap` + `kit heap` query CLI):**
   Captures all GC roots (`Task::Frames` locals, globals) and the live object graph (object ID,
   `MethodTable`, size, compact primitive/string previews, outgoing reference edges).
   - `kit heap summary dump.kheap` — top types ranked by **shallow** and **retained** bytes
     (computed via dominator tree)
   - `kit heap path dump.kheap --to <Type|id>` — shortest GC root retaining chains explaining why
     objects stay alive
   - `kit heap diff before.kheap after.kheap` — leak detection: delta in live count and retained
     bytes per type between two snapshots
   - `kit heap export dump.kheap --format chrome` — export `.heapsnapshot` for visual exploration
     in Chrome DevTools / VS Code.

---

## 6. Agent-Capable Debugger (`kit debug`)

Native debuggers (`gdb`/`lldb`) do not understand Kit's moving GC, unboxed optionals, or the `rdx`
error channel, and their stateful TTY REPLs are brittle for AI coding agents.

### 6.1 Runtime prerequisites & debug engine
- **Depends on Roadmap Wave 1 #2:** source positions in IR & `.kimg` ([ir-v2.md P6](ir-v2.md#phases)),
  extended with a compact local-variable name/type table per function.
- **Debug-mode execution:** runs baseline JIT code with line/safepoint debug hooks (sharing
  safepoint concepts with Wave 3 #11 green threads) and disables destructive optimizations so
  every local variable remains live and inspectable across GC collections.
- **Kit-aware value inspection:** formats Kit values natively (`String`, structs, `Array`/`List`/
  `Map`, `T?`, `error object`/`error class`, call frames with `.kit` file:line).
- **Observability bridge:** debugger breakpoints can trigger live heap histograms (`--heap-summary`)
  or `.kheap` snapshots on demand.

### 6.2 Dual frontends over one engine
1. **VS Code / Editor frontend (`kit debug --dap`):**
   Standard Debug Adapter Protocol over stdio—line & function breakpoints, exception & error
   breakpoints, step in/over/out, call stacks, scopes/locals, watch expressions.
2. **Agent-native frontend (scriptable CLI / JSON mode):**
   Deterministic, non-TTY interface emitting compact structured JSON:
   - Break on `file:line`, function entry, uncaught exception, or **error-channel return**
     (`--break-on-error`, tailored to Kit's `E!T` model).
   - Bounded execution (`--max-steps`, breakpoint hit limits) so an agent never hangs on an
     infinite loop.
   - Single-command or JSON-RPC snapshots returning call stack, typed locals, and evaluated
     expressions at each stop.

---

## 7. Phasing & Dependencies

| Stage | Deliverables | Dependencies |
|---|---|---|
| **Stage O1 (Ready now)** | Structured runtime JIT report (IR/asm + `JitStats` + deopts + T1 `Profile`, text & `--json`), `--perf-map`, live `--heap-summary` histogram | Existing `src/jit/` & `src/runtime/`; `std/kit/json/Json.kit` ([tooling.md §2.3](tooling.md#23-minimal-runtime-io--stdkitjsonjsonkit)) for CLI formatting |
| **Stage O2 (`.kprof` + Timing & Allocs)** | Versioned `.kprof` format (shared with future `--pgo`), CPU sampling profiler (`Task::Frames`), allocation sampling, `--time-methods <glob>` (exact timing + per-method allocated bytes/objects), `kit prof top/fn/gc/diff/export`, optional offline `kit jit inspect --tier N` | Existing `Task::Frames` & `Profile`; gains line numbers automatically after Wave 1 #2 |
| **Stage O3 (`.kheap` Heap Dumps)** | Precise `.kheap` snapshot writer (roots + object graph, triggered at exit/OOM/signal), `kit heap summary` (dominators/retained size), `kit heap path`, `kit heap diff`, Chrome `.heapsnapshot` export | Existing precise GC object walk |
| **Stage O4 (`kit debug`)** | `.kimg` local-variable debug metadata, debug-mode JIT hooks, `kit debug --dap` (VS Code) + agent scriptable JSON mode (`--break-on-error`, bounded execution, breakpoint heap snapshots) | Roadmap Wave 1 #2 (source positions) + Wave 3 #11 (safepoints) |

### Open decisions
- Exact subcommand and flag grammar for JIT inspection (`kit jit ...` vs `kit prof jit ...`) and
  exact binary vs JSON/hybrid container encoding for `.kprof` / `.kheap` (to be settled when
  Stage O1/O2 begins).
