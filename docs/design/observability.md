# Runtime Observability, Profiling, Heap Analysis & Debugging

Status: design, not implemented. Stages are listed in [§7](#7-phasing--dependencies).
Companion to [tooling.md](tooling.md) (static/editor tooling). Relates to [jit.md](../internals/jit.md),
[jit-optimizations.md](../internals/jit-optimizations.md), [memory.md](../internals/memory.md), and
[errors.md](errors.md). Existing runtime telemetry and its environment variables are described in
[src/runtime/README.md](../../src/runtime/README.md), [src/jit/README.md](../../src/jit/README.md),
and the source headers they name.

## 1. Principles

Built for **both human engineers and AI coding agents**:

1. **Record once, query slices.** Runtime capture writes compact, versioned artifacts (`.kprof`
   for profiling/JIT/GC events, `.kheap` for heap snapshots). Query commands slice, aggregate, and
   diff them as compact text or `--json`, so an agent never ingests raw stderr or a 100 MB heap dump.
2. **Unified with future PGO.** The `.kprof` format carries the exact T1 `BranchProfile` and
   `ReceiverProfile` data keyed by `!site` IDs that `kit build --pgo` will consume later.
3. **External to `std`.** Profiling, JIT dumping, and heap snapshots are controlled by CLI flags,
   runtime environment variables, OS signals, and `kit debug`, not by `std` APIs.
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
- **CPU sampling:** A periodic timer/signal (e.g. 1–4 ms) walks Kit's own `Task::Frames` stack,
  recording Kit function IDs and source lines from the image's position tables. Gives unbiased self
  time, inclusive time, and flamegraph call paths at ~1–2% overhead.
- **Allocation sampling:** Hooks TLAB / slow-path refills (or samples every N KB allocated) and
  attributes allocated bytes and object counts to the current stack and allocated `MethodTable`.
  Pinpoints which methods drive GC pressure without slowing every bump-pointer allocation.

### 3.2 Targeted exact method measurement (`--time-methods <glob>`)
- Instruments entry and exit of functions matching `<glob>` (e.g. `--time-methods "parse*"` or
  `--time-methods "Sema.*"`):
  - Exact call count
  - Inclusive & self wall-clock / CPU time (total, min, p50, p95, p99, max)
  - Exact **bytes and objects allocated** inside the method (self & inclusive), computed by
    snapshotting the per-task allocation counters on entry and exit
  - Ideal for before/after micro-investigations and automated agent optimization loops.

---

## 4. JIT Code & Optimization Inspection

> **Note:** Subcommand and flag ergonomics are open and will be refined when Stage O1 is prototyped.
> The capability requirements below are settled.

### 4.1 Runtime-captured inspection (primary)
Most interesting JIT behavior (tier-up decisions, T1 receiver/branch bets, speculative inlining,
and deoptimizations) only happens under real workloads. A profiled run captures, for each compiled
version:

- Function name, generic instantiation/sharing info, tier (T0/T1/T2/T3), code size in bytes
- Optimization summary: inlined callees (and rejection reasons), elided null/bounds checks,
  pinned loop registers, uniform-field devirtualizations, speculative guards
- Deoptimization events: site (`!site` / block / source line), failed assumption (e.g. receiver
  mismatch, pruned branch taken), fallback tier
- Generated x86-64 disassembly (from asmjit's listing) alongside the corresponding IR view

**Diffing (`before` vs `after`)** compares two runs for a function: tier reached, code bytes, check
elisions, deopts, execution time, and assembly diff, so tuning Kit code or JIT passes gets tight feedback.

**Linux `perf` (`--perf-map`):** emit `/tmp/perf-<pid>.map` on JIT compilation so `perf` can symbolize
Kit JIT frames.

### 4.2 Offline / forced-tier inspection (secondary, nice-to-have)
- Compile a single function directly to a requested tier without running `main` (e.g.
  `kit jit inspect file.kit --fn fib --tier 2 [--json]`, optionally feeding an existing `.kprof` for
  tier-3 speculative compilation) for compiler/JIT debugging and regression tests.

---

## 5. Heap Snapshots & Memory Analysis (`kit heap`)

Because Kit's GC is **precise** (`MethodTable` headers and exact reference maps), heap analysis has
exact type identity and exact pointer graphs.

Three levels of detail, triggered by CLI flags, runtime env vars, OOM, OS signals (`SIGUSR1`), or
`kit debug` breakpoints:

1. **Allocation profiling (in `.kprof`, §3):** allocation rate (bytes & objects) by type and allocating method.
2. **Live heap histogram (`--heap-summary`):** one GC-safe heap walk grouping live objects by
   `MethodTable`: instance count, shallow bytes, % of live heap, and young vs old breakdown. Fast, small,
   and consumable as JSON.
3. **Full heap dump (`.kheap` + `kit heap`):** captures GC roots (`Task::Frames` locals, globals) and the
   live object graph (object ID, `MethodTable`, size, compact previews, outgoing reference edges).
   - `kit heap summary dump.kheap`: top types by **shallow** and **retained** bytes (dominator tree)
   - `kit heap path dump.kheap --to <Type|id>`: shortest GC root retaining chains
   - `kit heap diff before.kheap after.kheap`: per-type delta in live count and retained bytes (leaks)
   - `kit heap export dump.kheap --format chrome`: `.heapsnapshot` for Chrome DevTools / VS Code

---

## 6. Agent-Capable Debugger (`kit debug`)

Native debuggers (`gdb`/`lldb`) do not understand Kit's moving GC, unboxed optionals, or the `E!T`
error channel, and their stateful TTY REPLs are brittle for AI coding agents.

### 6.1 Runtime prerequisites & debug engine
- **Dependencies:** source positions are in place (image format v32+, see [ir.md](../internals/ir.md#source-positions)).
  Still needed: a compact local-variable name/type table per function in the image.
- **Debug-mode execution:** runs baseline JIT code with line/safepoint hooks (sharing safepoint
  concepts with the green-thread work in [roadmap.md](../roadmap.md)) and disables destructive
  optimizations so every local stays live and inspectable across GC.
- **Kit-aware value inspection:** formats `String`, structs, `Array`/`List`/`Map`, `T?`,
  `error object`/`error class`, and call frames with `.kit` file:line.
- **Observability bridge:** breakpoints can trigger a live heap histogram or a `.kheap` snapshot.

### 6.2 Dual frontends over one engine
1. **Editor frontend (`kit debug --dap`):** Debug Adapter Protocol over stdio: line and function
   breakpoints, exception and error breakpoints, step in/over/out, call stacks, scopes/locals, watches.
2. **Agent-native frontend (scriptable CLI / JSON mode):** deterministic, non-TTY, compact JSON:
   - Break on `file:line`, function entry, uncaught exception, or **error-channel return**
     (`--break-on-error`, tailored to `E!T`).
   - Bounded execution (`--max-steps`, breakpoint hit limits) so an agent never hangs.
   - Single-command or JSON-RPC snapshots of call stack, typed locals, and evaluated expressions per stop.

---

## 7. Phasing & Dependencies

| Stage | Deliverables | Dependencies |
|---|---|---|
| **O1** | Structured runtime JIT report (IR/asm + `JitStats` + deopts + T1 `Profile`, text & `--json`), `--perf-map`, live `--heap-summary` histogram | Existing `src/jit/` & `src/runtime/`; `std/kit/json/Json.kit` for CLI formatting |
| **O2** (`.kprof` + timing & allocs) | Versioned `.kprof` format (shared with future `--pgo`), CPU sampling profiler (`Task::Frames`), allocation sampling, `--time-methods <glob>`, `kit prof top/fn/gc/diff/export`, optional offline `kit jit inspect --tier N` | Existing `Task::Frames` & `Profile`; line numbers from image source positions |
| **O3** (`.kheap` heap dumps) | Precise `.kheap` snapshot writer (roots + object graph, triggered at exit/OOM/signal), `kit heap summary` (dominators/retained size), `kit heap path`, `kit heap diff`, Chrome `.heapsnapshot` export | Existing precise GC object walk |
| **O4** (`kit debug`) | `.kimg` local-variable debug metadata, debug-mode JIT hooks, `kit debug --dap` (VS Code) + agent JSON mode (`--break-on-error`, bounded execution, breakpoint heap snapshots) | Local-variable metadata; safepoints (roadmap) |

### Open decisions
- Exact subcommand and flag grammar for JIT inspection (`kit jit ...` vs `kit prof jit ...`), and
  binary vs JSON/hybrid encoding for `.kprof` / `.kheap`. Settle when Stage O1/O2 begins.
