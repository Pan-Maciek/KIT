# C interop and JIT intrinsics (draft)

Status: Stages 1, 1b and 1c implemented, 2026-12-17. Native memory remains a proposal. Related: [README](../../README.md#design-goals),
[roadmap](../roadmap.md), [IR](../internals/ir.md), [image](../internals/image.md),
[JIT](../internals/jit.md), and [memory](../internals/memory.md).

## 1. Direction

C interop starts with **statically linked C libraries**, not `dlopen`. A project names the
static libraries it needs in `kit.toml`; the compilation unit references symbols with
`@C("<symbol>") external fun`. Dynamic linking and loading are deliberately deferred.

Three declaration kinds are kept separate:

| Annotation | Meaning | Resolved by |
|---|---|---|
| `@Native("<name>")` (existing) | runtime-implemented handler, e.g. `kit.rt.*` | `Vm::natives_` C++ table |
| `@C("<symbol>")` | foreign C function in a static library | generated native symbol table + asmjit C-ABI stub |
| `@Intrinsic("<name>")` | JIT-recognized pseudo-function | JIT intrinsic registry; no symbol lookup |

`external fun` remains the declaration syntax. An unannotated `external fun` keeps its current
meaning: a runtime native bound by its Kit name (equivalent to `@Native` with that name).
The three annotations are mutually exclusive and only valid on bodyless, non-generic
`external fun` declarations.

The first intrinsic replaces the `rtExit` + `exitProcess` wrapper pair:

```kotlin
@Intrinsic("exit")
external fun exitProcess(code: Int): Nothing
```

The call is lowered to a direct intrinsic call that requests VM exit and unwinds; it must not
kill the host process (embedded `kit test`, `precompiled`, and `toolRunImage` runs depend on
observing `Vm::exit_code()`). The old `rtExit` native and wrapper loop are removed.

Stage 1 also compiles a small set of C functions into a bundled native static library and
links it into the runtime, giving an end-to-end test target for `@C` without per-project
relinking.

## 2. Declaration and IR representation

Source form:

```kotlin
@C("native_add")
external fun nativeAdd(a: Int, b: Int): Int

@Intrinsic("exit")
external fun exitProcess(code: Int): Nothing
```

- `@C` takes a non-empty C/linker symbol name; the Kit function name is independent and may be
  overloaded or renamed. A symbol declared more than once across modules must have the same
  ABI signature; the linker merges compatible declarations and rejects conflicts.
- `@Intrinsic` takes a name from a fixed registry. The registry also fixes the required
  signature. An unknown name or mismatched signature is a compile/verify error, not a runtime
  failure. Intrinsics have no C/runtime symbol binding.
- A function's declaration identity remains its Kit name/signature; its **extern binding**
  identity is the kind plus binding name. Linking/deduplication must compare both.
- `@C` calls are non-fallible and do not use Kit's error channel. C errors are ordinary return
  values or `errno`; safe wrappers decide how to expose them.
- Direct calls are the supported use. If an intrinsic or C extern is used as a function value,
  it is rejected until a real wrapper function is specified.

### IR and image

Replace the current `is_extern` + `native_name` pair with an extern binding kind and name:

```
native     kit.rt.stdoutWrite
extern fun [std]rtStdoutWrite(...)

c          native_add
extern fun [app]nativeAdd(%a: i32, %b: i32): i32

intrinsic  exit
extern fun [std]exitProcess(%code: i32): void
```

The image function record stores the kind alongside the binding string. The verifier enforces:

- `@C` parameters/results are ABI scalar types only in Stage 1: `i32`/`u32`, `i64`/`u64`,
  `f64`, and `void` (no refs, arrays, strings, structs, byrefs, optionals, wide values,
  fallible returns, or `Nothing` as a C result).
- `@Intrinsic` signatures are checked against the registry table.
- `Nothing` is allowed for an intrinsic whose implementation never returns normally; `exit` is
  the first such intrinsic. The call must be understood as non-returning by the JIT and
  precompiler, not merely as a `void` extern call.
- Existing extern rules remain: no generics, captures, or bodies.

Changing the function record changes the image layout and toolchain. Standard library/compiler
sources that adopt the new annotations require a bootstrap seed promotion first.

## 3. Static linking and `kit.toml`

Manifest shape:

```toml
[native]
static_libs = ["native/libmystuff.a"]
```

Paths are relative to the project directory (the directory containing `kit.toml`) and are
passed in order. Only static archives are accepted initially. Library modules may declare
`@C` functions, but the root app manifest supplies the archives until bundles carry a native
dependency format.

### The packaging constraint

Today `kit build` copies the runtime prefix from the running `kit` executable and appends the
`.kimg` image; it does not invoke a linker. A static archive cannot be added to an
already-linked executable. Therefore:

- **Bundled native library:** CMake compiles the small C library and its `KitNativeSymbol`
  table and links them into `kitrt` and `kit` directly. Running `kitrt --image` or a pure-Kit
  `kit run` needs no compiler: those executables already contain the symbols.
- **Project static libraries:** a project with `static_libs` must be **relinked**. The build
  system must expose linkable runtime artifacts (startup object + runtime/core archives and the
  required link line), and `kit build` links those artifacts, the project's static archives,
  and the generated binding table into a new runtime executable, then appends the `.kimg`
  image.
- Because symbols cannot be added to the already-running `kit` process, a native project's
  `kit run` and `kit test` must build and execute a temporary linked runtime executable rather
  than running the image in-process. `kit check` and editor/query commands do not need to link.
  A bare `kitrt --image app.kimg` only works when the app needs no project static libraries
  beyond what is already linked into that `kitrt`; a project-specific runtime is a relinked
  `kitrt` variant with the app image appended.
- If the host toolchain is unavailable, the error should name the missing compiler/linker or
  runtime archives rather than silently failing to resolve symbols.

### Native toolchain distribution

CMake stages the startup object, static archives, binding header, and toolchain configuration
in `kit-native/` beside `kit`. Distribute the matching directory with the compiler to support
native projects. Pure Kit projects and the standard library's bundled C functions work with
just `kit`. A linked application has no dependency on this directory.

On x86-64 Linux with glibc and the default static C++ runtime, CMake enables
`KIT_BUNDLE_LLVM` when it finds Clang and LLD at configure time. The
[staging script](../../tools/stage-llvm.sh) copies both tools, their non-glibc dependencies,
Clang's freestanding `stdint.h`, startup objects, and link libraries. Use a compatible glibc
host. This minimal sysroot covers the generated binding table. Project C sources still
need to be compiled into archives separately.

For `kit build`, `kit run`, and `kit test`, Clang compiles the table with system include
search disabled. LLD receives explicit paths for startup objects, runtime libraries, and
project archives. The CLI compiles the project once (Stage 1c). It writes the
same image used to generate bindings and a private JSON request into the temporary link
directory. The linked compiler resumes without reading sources or the manifest:

- `run` passes the resolved entry, arguments and VM options.
- `build` passes the already-pruned image and output path; the child precompiles and packages it.
- `test` passes selected test references, display names, source locations and reporting options.

The parent waits for the child, forwards its status and removes the workspace. Neither the
request nor its image is needed by a packaged application.

`CC` and `CXX` independently override the compiler and link driver (one executable name
or path per variable). Builds without bundled LLVM use `cc` and `c++` by default, including
sanitizer builds that require matching instrumentation libraries. A damaged LLVM bundle
reports an error instead of silently switching to host drivers.

#### Pinned Ubuntu build inputs

On Ubuntu 26.04 amd64 with `main` and `universe` enabled, use the optional
[fetch script](../../tools/fetch-llvm.sh) before configuring a fresh Debug tree:

```sh
tools/fetch-llvm.sh build/llvm-pinned
bin="$PWD/build/llvm-pinned/llvm-21-input/usr/lib/llvm-21/bin"
cmake -S . -B build -DKIT_BUNDLE_LLVM=ON \
    -DKIT_CLANG="$bin/clang" -DKIT_LLD="$bin/ld.lld"
cmake --build build --target kit_exe -j1
ctest --test-dir build -R '^c_interop_project$' --output-on-failure
```

This downloads, verifies by SHA-256 and extracts Clang, LLD, Clang headers,
libclang-cpp and libLLVM from the same LLVM 21.1.8 package revision. No root
access is required. Preserve `build/llvm-pinned/debs/` to repeat the extraction
in a fresh tree without network access or if the revision leaves the apt index.
The script does not overwrite an existing extraction. This pins LLVM, **not**
the entire sysroot: the build host still provides GCC development files, glibc
and non-LLVM shared dependencies. The integration test relocates the staged
bundle and exercises `run`, `test` and `build` with no tools on `PATH`.

### Symbol table instead of dynamic lookup

Without `dlsym`, each native build generates a small C table from the linked IR's reachable
`@C` declarations:

```c
#include "bundled.h"
#include <stdint.h>
extern int32_t native_add(int32_t, int32_t);
const KitNativeSymbol kit_project_symbols[] = {
  {"native_add", (void (*)(void))native_add, "iii"},
  {0, 0, 0}
};
```

The generated file is compiled and linked with the runtime and project archives. The linker
therefore catches missing symbols at build time. The prototype declaration must match the ABI
mapping so taking the address does not trip C diagnostics (`extern int32_t native_add(int32_t,
int32_t);` or an appropriate header/prototype). At runtime the table is loaded once; a missing
entry is a deterministic startup/load error.

For precompiled code in a `kit build` image, symbol addresses are runtime/link-specific and
are not known when the image's machine code is generated. Precompiled calls must go through a
load-time-fixed slot/stub table (in the same style as the existing runtime-helper fixups), or
through a runtime helper that dispatches by binding index. JIT code can install/use per-binding
asmjit stubs when compiled.

## 4. C ABI and call lowering (Stage 1)

Target the System V x86-64 ABI first (the current JIT architecture).

Stage 1 type mapping:

| Kit | C / SysV |
|---|---|
| `Int` / `UInt` | `int32_t` / `uint32_t`, integer register low 32 bits |
| `Long` / `ULong` | `int64_t` / `uint64_t`, integer register |
| `Double` | `double`, `xmm0`..`xmm7` / returned in `xmm0` |
| `Unit` | `void` |
| `Nothing` | intrinsic-only non-returning control flow |

No implicit widening or narrowing between Kit types. Narrow integer types (`Byte`, `Short`,
`UByte`, `UShort`, `Boolean`, `Char`) are added only after their register-extension and
return-truncation rules are tested. No `Float` type exists in Kit yet. Structs, variadic
functions, callbacks, and pointers are later stages.

Use asmjit to generate the actual C-ABI call stub:

1. **Bring-up path:** a per-signature/per-binding stub reads argument slots from a small array,
   loads integer registers and `xmm` registers, puts overflow arguments on the stack with the
   required 16-byte alignment, calls the symbol address, and returns the result bits. The
   existing slow-call/helper call path can invoke it first; this gets correctness without
   changing every JIT tier's call lowering at once.
2. **Direct path:** JIT call sites emit the ABI marshalling directly or call the generated stub
   through a fixed code-table slot. Precompiled images reference the binding slot described in
   §3. Each tier (T0/T1/T2) and precompiled code must agree; a binding with an unsupported
   signature is rejected at verification time.

GC safety rule: managed references are never passed as C pointers. Stage 1 has scalar-only
signatures, so this is automatic. C calls are not safepoints and must not allocate on the Kit
heap; when callbacks or pointer arguments arrive later, the boundary rules need their own
design.

## 5. Intrinsics in the JIT

An intrinsic is an extern declaration carrying an intrinsic binding; the `call` opcode remains
the same, but the JIT compiles the call specially instead of looking it up as a native:

- A registry maps intrinsic name to required IR signature and to compilation behavior.
- Simple machine-instruction intrinsics (future bit operations, math) emit inline code and no
  call/safepoint.
- `exit` emits a call to the appropriate runtime helper/control-flow sequence, requests VM
  exit, and unwinds through the existing exit path. It does not call libc `exit()`.
- Intrinsics are handled in all tiers and across precompiled code; there is no slow-call
  fallback that could accidentally look up a runtime native with the same name.
- The compiler/verifier and C++ runtime each need the registry. Unknown names are rejected
  during compilation, and the runtime treats a missing implementation as a load/compile error,
  never a crash.

Stage 1 registry: `exit` only. The existing bit-counting operations can be migrated to
intrinsics later if useful.

## 6. Native memory and ownership (Stage 2)

Direction (2026-12-16): native allocations are represented by a built-in **GC-managed
`NativeBuffer` wrapper**. The GC recognizes the wrapper type and frees its C-heap allocation
when the wrapper becomes unreachable. This is internal ownership cleanup implemented by the
GC, **not** a user-configurable finalizer or a general finalization hook.

The two ownership cases remain distinct:

1. **Borrowed:** Kit owns the allocation and lets C borrow it for the duration of a call.
2. **Transferred:** C returns an allocation that Kit adopts, or Kit hands an allocation to C
   and C becomes responsible for freeing it. Neither side may free while the other owns it.

### Initial API direction (not implemented)

Start with an owned `kit.native.NativeBuffer` with `allocate(size: Long)`, zero-initialized
storage, bounds-checked `UByte` access and idempotent `close()`. For the first C borrow,
accept `NativeBuffer` directly as a parameter: keep the wrapper rooted and pass only its
payload pointer to C. Reject closed buffers before entering C. Defer pointer types, slices,
ownership transfer and explicit C-string copies to later slices.

### Wrapper representation

- `NativeBuffer` is a built-in, final runtime type (not user-definable as an owner). It has a
  fixed hidden payload, separate from managed references:
  - C pointer (`u64`/raw pointer),
  - byte length/capacity,
  - state/ownership flags.
- The GC recognizes it by object kind or a `MethodTable` flag, not by a naming convention on an
  arbitrary user class. It is an ordinary GC object for marking/moving purposes; its payload is
  not scanned as a reference, and C memory never points into the GC heap.
- Construction allocates with the C allocator (`malloc`/`calloc`) through a runtime helper or
  `@C` binding and initializes the wrapper as owned. C-returned pointers can be adopted into a
  wrapper by a runtime helper that marks the allocation as owned.
- Explicit operations remain useful for deterministic release:
  - `close()` frees immediately, clears the pointer and marks the wrapper closed (idempotent).
  - `release()` transfers ownership to C (or to the caller): clears the wrapper's pointer and
    owned state so the GC will never free it.
- `unsafe`/raw address access is not the normal API. A borrowed pointer/span passed to C must
  carry the owner wrapper reference (so the GC sees the buffer as live during the call), not
  just an integer address.

### Reclamation by the GC

- During young evacuation/sweep or full mark/compact, the GC identifies unreachable
  `NativeBuffer` wrappers the same way it identifies any dead object.
- The GC does **not** call `free` from GC worker threads. It enqueues the pointer of each dead,
  still-owned wrapper into a deferred reclamation queue. A wrapper is enqueued once; closed or
  released wrappers have a null pointer/ownership flag and are skipped.
- The queue is drained on the mutator thread after the collection (or at a safe point outside
  the parallel GC phase), calling the C deallocator once per entry. This keeps allocator locks
  and arbitrary `free` behavior out of GC workers. A future concurrent GC must delay draining
  until the liveness decision is final and the object is no longer accessible to any mutator;
  the queue is the collector hook where that grace period belongs.
- The GC heap also tracks external/native byte counts for collection policy and out-of-memory
  behavior. A huge native allocation cannot be hidden behind a small wrapper; allocation
  failure may trigger a collection and retry before reporting an error. Heap teardown/process
  exit does not need to free every buffer because the OS reclaims the process memory; tests can
  hook the deallocator to verify collection.

### Borrowing and safety rules

- A C function may borrow a buffer only for the duration of the call unless the wrapper stays
  reachable. If C stores the pointer in a global, work queue, or long-lived object, the Kit
  side must keep the wrapper alive or transfer ownership; the GC cannot infer C-side liveness.
- C must not call `free` on a borrowed pointer. To give ownership to C, call `release()`
  (which disarms automatic cleanup) and let C free it; to receive ownership, adopt the returned
  pointer into a wrapper.
- With no C callbacks initially, no GC safepoint runs while a C call is active, so a rooted
  borrow argument cannot be collected during the call. Callbacks/reentrancy later require
  keeping the wrapper rooted across the C call and any nested Kit execution.
- Conversions from `String`/`Array`/`ImmutableArray` remain explicit copies into native memory
  (and copy back when requested). Strings have no trailing NUL; a C-string buffer adds one
  explicitly, either managed or freed with the buffer.
- Note that a raw `Span` with a null GC base (the planned native-memory layout in
  [memory.md](../internals/memory.md)) does not root the owning wrapper. The pointer/span type
  used at `@C` boundaries must either carry the wrapper reference or be passed as a separate
  rooted argument so the GC cannot reclaim the buffer mid-call.

### Tracking whether C freed an allocation

Adoption/transfer covers the normal cases: Kit-created buffers are freed only by Kit or after
`release()`, and C-returned buffers are adopted with known ownership. The runtime cannot
reliably observe a C library that calls `free` directly on a still-owned pointer (a double free
waiting to happen). Replacing or wrapping the allocator can help in a controlled build — for
example linker `--wrap=malloc/free`, a header before the payload, or a custom allocation table
— but statically linked libraries may bind directly to libc and cannot all be instrumented. A
debug allocator mode can detect some double frees/leaks; the ownership contract remains
required for correctness.

## 7. First implementation stage (Stage 1 vertical slice)

**Goal:** call bundled C functions directly from Kit with scalar arguments/results, and make
`@Intrinsic("exit")` a real JIT-handled extern. No project-supplied libraries, no native
memory, and no dynamic linking.

In scope:

1. **Front end:** parse/format `@C` and `@Intrinsic` alongside `@Native`; retain legacy
   unannotated externs; semantic/verifier validation and diagnostics.
2. **IR/image/linker:** extern binding kind + name, image round trip, linker merge/conflict
   rules, verifier checks, image version/seed update.
3. **Intrinsics:** registry and JIT lowering for `exit` in every tier/precompiled code; replace
   `rtExit`/`exitProcess` in `std/kit/io/IO.k` and remove the old `kit.rt.exit` native; update
   tests and bootstrap seed.
4. **Bundled native library and symbol table:** a small C static library compiled by CMake and
   linked into `kitrt`/`kit`; a `KitNativeSymbol` table compiled with it; runtime name → address
   map; tests covering JIT and precompiled executables.
5. **Asmjit C ABI stubs:** scalar signatures, register and stack arguments, `Double` returns,
   `Unit`; begin by invoking the stub from the existing slow-call/helper path so all tiers and
   precompiled images work without per-tier call lowering. Direct call-site code generation is
   a follow-up optimization. Tests include many arguments, mixed int/double, and negative
   values, through both `kit run` and `kit build`.

Explicit non-goals for this slice:

- `[native] static_libs` manifest, relinking runtime artifacts, and requiring a host C
  compiler/linker at `kit run`/`kit build` time (next slice).
- Pointers, strings, arrays, native memory/`NativeBuffer`, and GC reclamation.
- Structs by value, variadics, callbacks, narrow integer types, `errno` helpers.
- Dynamic linking/`dlsym`.
- Intrinsics other than `exit`.

Suggested landing order: (a) front-end/IR/image metadata for binding kinds, (b) `@Intrinsic`
registry + `exit` and the std/bootstrap migration, (c) bundled native library + table + asmjit
scalar stub and C-call tests.

### Implementation notes

Image version 31 stores the binding kind in the function flags. The runtime validates
[bundled signatures](../../src/native/bundled.c) at image load. When creating a function
body it installs a [SysV stub](../../src/jit/os_cpu/sysv_x64/stubs_sysv_x64.cpp) directly
in the shared code table. This avoids argument copying through the native helper. Both
precompiled and JIT callers use the same slots. The exit stub requests VM exit and
unwinds without returning to the call site.

## 8. Later slices and open decisions

- **Stage 2 — native memory and GC managed buffers**, as described in §6.
- How owner-retaining slices and C-string helpers should extend direct `NativeBuffer` borrowing.
- The exact GC wrapper layout and reclamation queue/grace-period details, especially before
  concurrent GC arrives. The language-level rule is settled: `NativeBuffer` is GC-recognized
  internal cleanup, not a user finalizer.
