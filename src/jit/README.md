# x86-64 JIT

The JIT compiles every quickened `FnBody` to x86-64; there is no interpreter. Tier 0 code is made by the
[Kit JIT](../../jit/) ([how](../../docs/internals/jit.md#who-makes-tier-0-code)), the rest by the C++ here.
`jit.h` is the public boundary used by the VM. See [the JIT design](../../docs/internals/jit.md),
[optimization catalog](../../docs/internals/jit-optimizations.md) and the
[Kit porting boundary](../../docs/internals/jit-porting.md).

## Where behavior lives

| Path | Responsibility |
|---|---|
| `jit.h`, `jit.cpp` | Public `Jit` facade and entry points used by the VM |
| `share/` | Portable JIT logic: `lifecycle.cpp` (tiering, installation, OSR and deoptimization), `runtime_helpers.cpp` (calls between compiled code and the VM/runtime), `saved_code.cpp` (precompiled programs), `kit_jit.cpp` (the Kit JIT as tier 0 compiler), `host.cpp` (what it is given), `code_memory.*` (executable memory), `exceptions.cpp`, `analysis.*` (shared analyses), and private headers `jit_internal.h`, `backend.h` (the target seam), `layout_offsets.h`, `os.h`, `platform.h` |
| `cpu/x64/` | x86-64 code generation: `body_compiler.*` (shared emitter state), `dispatch.cpp` (opcode dispatch), `registers.cpp`, `frames.cpp`, `calls.cpp`, `arithmetic.cpp`, `branches.cpp`, `heap.cpp`, `wide.cpp`, `backend_x64.cpp` (the `Backend`; its `compile_body` is the only use of asmjit), `asmjit_support.h`, and `abi_x64.h` (register convention) |
| `os/` | Operating-system services: `posix/`, `linux/`, `macos/` |
| `os_cpu/` | Code that needs both the OS and the CPU: `sysv_x64/`, the System V stubs in assembly for Linux and macOS |
| `inliner.*` | Inlined views for higher tiers |
| `ssa.*` | Transient SSA construction, folding and check elision |
| `precompiled.h` | Compiled code before it is linked, and the values it reads |

The layout follows the HotSpot-style split between portable code (`share/`),
CPU (`cpu/`), operating system (`os/`) and their intersection (`os_cpu/`).
[`cmake/jit_platform.cmake`](../../cmake/jit_platform.cmake) selects sources at
configure time: it adds only the `(os, arch)` backend and the matching OS and
`os_cpu` files to `KIT_JIT_SOURCES`, and stops with an error for an unsupported
target. Target-specific headers and several OS/CPU files start with the
`KIT_JIT_REQUIRE_*` guards defined in [`share/platform.h`](share/platform.h), which
also check that the compiler's `KIT_TARGET_*` defines match the actual platform.
Each `.cpp` is compiled as its own translation unit.

## Invariants

- A code-table entry and all type-dependent operations belong to one exact
  `FnBody` identity. Compatible machine code may be shared only without losing
  that body's generic context, RefMap or dispatch targets.
- Stored IR remains non-SSA. SSA and inlining operate on views, and the
  `kNonNull` / `kInBounds` view flags never appear in IR text or images.
- Preserve the frame and register conventions documented in
  [`cpu/x64/abi_x64.h`](cpu/x64/abi_x64.h). Cached values must be current in frame slots at safepoints, and
  every managed reference must remain discoverable by the moving GC.
- Fixed offsets emitted for objects and MethodTables must match
  `../runtime/object.h`. Checks may be removed only on a proof valid for every
  execution; failed speculation goes through deoptimization.
- A body of a precompiled program may not exist yet: go through `Vm::body(id)`, not
  `bodies_`. Only its address is known (`Vm::body_address`).
- Keep asmjit, executable memory and ABI stubs behind `share/backend.h`: portable
  files (`jit.*`, `precompiled.h`, `ssa.*`, `inliner.*`, `share/*`) must not
  include asmjit, `cpu/`, `os/`, `os_cpu/`, or compiler/tooling headers.
  `tools/check_jit_boundary.py` (`jit_portable_boundary` CTest) enforces this.

## Focused checks

```sh
build/kit_tests jit_
build/kit_tests ssa_
build/kit_tests jit_tier_up
KIT_GC_STRESS=1 build/kit_tests jit_
```

Use `KIT_JIT_DUMP=<fn|*>` and `KIT_LOG=jit` to inspect generated code and tier
transitions. Repeat allocation or root changes under GC stress.
