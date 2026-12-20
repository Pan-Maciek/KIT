# JIT porting boundary

Status: preparation for the [Kit JIT](../design/self-hosted-jit.md). The C++ JIT is not being
rewritten here; this page records what is portable, what the future Kit implementation must supply,
and the invariants that must survive the port.

## Portable and target code

`src/jit/` is split along the same lines as the planned Kit projects:

| Part | Responsibility | Porting target |
|---|---|---|
| `jit.h`, `jit.cpp`, `precompiled.*`, `ssa.*`, `inliner.*`, `share/*` | Portable JIT policy: tiering, views, SSA/view mapping, profile bets, precompiled code format, analysis, runtime helpers and exception selection | Translate to Kit with one shared implementation |
| `share/backend.h` | The only service interface between the portable core and a target | Implement in Kit over the Kit assembler/runtime |
| `cpu/x64/*` | x86-64 instruction templates and the current asmjit-backed backend | Replace with the Kit assembler and a Kit backend |
| `os/*`, `os_cpu/*` | OS memory, executable-code installation and System V entry/unwind/C-binding stubs | Replace with explicit Kit/OS services |

The portable files must not include asmjit, `cpu/`/`os/`/`os_cpu/`, or compiler frontend/tooling
headers. `tools/check_jit_boundary.py` (also run as the `jit_portable_boundary` CTest) enforces this.
The target-specific side owns:

- instruction encoding and label resolution;
- executable-memory allocation, installation and instruction-cache maintenance;
- the entry/unwind/slow-call/resume and C-binding stubs and their ABI registers;
- the helper address table (`Helper` IDs → callable addresses).

## Backend contract

`jit_backend::Backend` (`src/jit/share/backend.h`) is the port seam. Its methods are deliberately
data-oriented:

- `runtime_stubs()` returns the entry, unwind, slow-call and resume entry points.
- `binding_stub(fn)` returns the callable code for a C or intrinsic binding.
- `compile_body(j, b, tier, plan, share, dump)` returns a `BodyImage`: raw code bytes, symbolic
  `Reloc`s, the `PoolSlot` list when compiling shared generic code, one code offset per IR block,
  one offset per deopt plan point, and optional dump text.
- `install(bytes)` copies a finished code image (a body or a precompiled block set) into executable
  memory and returns its entry.

A Kit backend can implement the same shape without asmjit or a C++ runtime. The portable lifecycle
never sees a code buffer, label, assembler or executable allocator. Relocations are still symbolic;
the runtime resolves them (or the image writer serializes them). `patch_reloc` and `pad_code` stay
tiny and live with the backend.

## Runtime and ABI services still implicit in C++

These are the next boundaries to make explicit in Kit:

- **Layout ABI.** `share/layout_offsets.h` derives offsets with `offsetof` and hardcodes a few
  object fields. Generated code reads `Task::Frame`, `Task`, `JitContext`, `Heap::AllocState`,
  `Heap::BarrierState`, `MethodTable` and `InterfaceDispatch` by those offsets. A Kit port should
  consume a generated/host-checked layout descriptor rather than mirror C++ object layout.
- **Runtime service table.** Compiled code reaches `JitContext` fields, `Heap` allocation/barrier
  state, readiness arrays (`global_ready`, `immortal_ready`), helper functions and `Vm` callbacks.
  Define these as an explicit host interface (allocation/barriers, roots, init states, call
  resolution/dispatch, exception objects/traces, logging).
- **GC/safepoint contract.** The frame has one slot per IR register plus wide storage. At every
  safepoint/helper call, cached registers are flushed to slots and the frame's `RefMap` must let a
  moving GC update every reference. Inline loads/stores go through the load/store barrier hooks in
  `cpu/x64/body_compiler.h`. Native/C calls are currently non-safepoints; their arguments are not
  rooted across the C call, and callbacks are unsupported. Keep that contract explicit until the
  runtime roots them.
- **Exceptions and stack walking.** Each compiled activation with a frame currently consumes exactly
  16 bytes of native stack: 8 for `leaf_no_frame`, or 24 for a shared generic leaf that also pushes its
  body and pool. The unwinder derives a frame's `rsp` from that stride
  (`share/exceptions.cpp`) and skips handlerless leaves. Replace this convention with an explicit
  activation descriptor or CFI when the Kit backend owns stack layout.
- **Native helper ABI.** `Helper` IDs, argument/return register classes and the no-return flags are
  duplicated between `share/jit_internal.h`, `share/runtime_helpers.cpp` and the x64 emitter. Make
  one descriptor table for the Kit port.

## Data and ownership contracts

- Stored IR stays non-SSA. SSA and inlining build in-memory **views**; they never change the IR or
  image format.
- `FnBody::origin` owns the tier state, profile, counters, deopt list and retained views. A view's
  `FnBody` owns its merged `Function`, string copies and block metadata. Build views through one
  shared constructor when porting; `inliner.cpp`, `ssa.cpp` and `vm.cpp` currently each copy the
  field set manually.
- `InlineResolver` (`inliner.h`) is a plain callback struct with an opaque context, not a
  `std::function`; in Kit it is two optional function values.
- `Inlined::where` maps input block/instruction positions to output positions. It is composed across
  inlining and SSA rounds and drives deopt mapping. Synthetic edge blocks from SSA are part of the
  view: a branch bet's baseline resume target must be read from the final view's branch, because
  SSA can redirect its cold edge through a phi-copy block.
- `FnBody::osr_map` maps each loop header's view registers to origin registers; duplicated origin
  slots that copy propagation merged into one SSA value share one target register. `osr_map` keys
  are view block ids; OSR requires the header's live-in values to be covered.
- `PoolSlot` is the only runtime value shared generic code reads from its body. Code identity is
  `(function index, tier, pool slot list, bytes)`; the image stores closed type spellings so a
  loader can reject mismatched bodies.

## Compile-path cleanliness

The future JIT compile path should be usable under a no-managed-allocation/no-GC effect. Current
sources of allocation/formatting in otherwise portable logic are still being removed:

- `ssa.cpp` and `inliner.cpp` use `std::format` for fresh register/block names and `std::string`
  keys/debug labels; these should become debug-only or numeric/index-based.
- `std::map`/`std::unordered_map` are used for sparse SSA state; dense `Val`-indexed arrays and a
  small deterministic map helper will map cleanly to Kit arrays.
- `std::unique_ptr` owns `Function`/`FnBody` views; a Kit compilation unit should own origins and
  views in an arena with explicit indices.
- `cpu/x64/body_compiler.*` uses templates/lambdas/`std::function` deferred slow paths; that is
  target-specific and will be rebuilt against the Kit assembler.

## Open hazards and follow-ups

- `BodyCompiler` still uses asmjit operand/label/condition/instruction types directly and defers slow
  paths through `std::function<void()>` lambdas. The next backend step replaces these with explicit
  register/condition/memory types, assembler-reported fixup offsets and a tagged slow-path record
  list. `emit_runtime_ptr` currently assumes a `movabs` immediate starts at `offset - 8`.
- `BodyCompiler::emit_pc` locates an instruction's block by relational pointer comparisons across
  distinct block arrays; use block/instruction indices or offsets when porting.
- Wide `RefStore` and struct copies use the forward `copy_bytes` helper and assume non-overlapping
  source and destination. Reject aliasing or use an overlap-safe copy in the Kit backend.
- Uniform trait accessors emit inline field loads/stores under the `call.iface` instruction, so
  their trap traces name the call rather than the generated getter; decide whether parity is
  required or document the tradeoff.
- `emit_closure_cap` does not check a non-null reference capture or normalize a raw boolean capture;
  check whether the verifier/IR invariant covers this before the port.
- SSA local-value numbering identifies a field by `(MemberRef::class_index, field_index)`. That
  assumes resolved member references for trait/interface fields name the same physical field; make
  this identity conservative or canonical for trait storage when porting.
- The precompiled format is same-build only: it checks magic/version, closed argument spellings and
  structural relocation bounds, but has no architecture/ABI/layout/helper-table signature and
  relocation indices are validated only while resolving them. Add a versioned ABI/build key for
  bootstrap pairs.
- `h_immortal_init(done)` and `h_global` state assume generated-code pairing; add checked pairing
  diagnostics when the helper table moves into Kit.
- Native/C calls are not safepoints and their argument registers are not rooted across the call;
  callbacks are unsupported. Fix before enabling callbacks.
- `verify_ssa` does not reject uses of dead definitions and generic views carry open register types
  in `Function::regs` while closed types live in `FnBody::reg_types`; strengthen both in the port.

## Verification

```sh
build/kit_tests jit_
build/kit_tests ssa_
build/kit_tests sharing_
build/kit_tests trait_dispatch
ctest --test-dir build -R jit_portable_boundary
```

Run `KIT_GC_STRESS=1 build/kit_tests jit_` when changing roots, barriers, frames or unwinding.
`tools/check.sh` runs the full pre-commit tier; `--full` includes GC stress.
