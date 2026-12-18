# C interop and JIT intrinsics (draft)

Status: Stages 1 through 2b and Stage 3a implemented, 2026-12-17. Opaque pointers are supported. Opaque handles support explicit ownership transfer. Related: [README](../../README.md#language--runtime),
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

### Owned buffers (Stage 2a, implemented)

```kotlin
import kit.native.*

val buffer = NativeBuffer.allocate(16L)
buffer[0L] = 255.toUByte()
buffer.close()
```

[NativeBuffer](../../std/kit/native/NativeBuffer.kit) provides zero-initialized bytes,
`Long` sizes and indices, `UByte` elements and idempotent `close()`. Negative sizes
raise `IllegalArgumentException`; invalid indices raise `IndexOutOfBoundsException`.
Closing affects all aliases. A closed buffer reports `isClosed == true` and `size == 0L`;
reading or writing raises `IllegalStateException`. An open zero-length buffer is distinct.

### Wrapper representation and reclamation

The runtime reserves the fieldless `[std]NativeBuffer` class and marks its MethodTable.
The 16-byte wrapper has a hidden, non-reference slot after its header. Zero denotes a
closed buffer; otherwise the slot indexes a per-heap table containing a weak owner,
allocation pointer and byte count. Kit code cannot manufacture a pointer or set the slot.
The table is not scanned as roots. Only the runtime allocation helper registers owners.

- After young evacuation, forwarding addresses identify live young owners. Old owners
  stay untouched. Full collections use the mark bitmap and computed slide destinations.
- Both collectors update weak owners after workers join. Null-owner entries form the
  deferred reclamation queue. `Heap::after_gc` drains it after copying or sliding, on the
  mutator thread, without allocating. Each removal moves the last entry into the vacated
  slot and updates the surviving wrapper. Explicit close removes an entry immediately.
  Heap teardown releases outstanding allocations, including in embedded test VMs.
- `HeapStats::native_bytes` counts outstanding payload bytes against the heap limit.
  Allocation roots the wrapper and retries once after a full collection under pressure.
  The heap verifier checks ownership and byte accounting. A future concurrent collector
  must defer cleanup until the liveness decision is final and no mutator can access the owner.

### C borrowing (Stage 2b, implemented)

The call stub keeps each non-null `NativeBuffer` parameter rooted and passes only its
payload pointer to C (signature code `b`). A `NativeBuffer?` parameter uses code `B`
and passes a null reference as C `NULL`. Closed buffers raise `IllegalStateException`
before C runs. See the [language reference](../language/reference.md) for explicit
UTF-8 C-string copies. Buffer slices and buffer ownership transfer remain proposals.

### Opaque pointers

`NativePtr<T>` is a fieldless generic class with a hidden, untraced address word.
The SysV stub unwraps arguments (`p` for required, `P` for optional) as `void*`.
Only `P` is valid for pointer results. After C returns, the stub maps NULL to null
and wraps other addresses using the exact closed type's method table. The wrapper
can move during GC and has no cleanup responsibility. It exposes no dereference,
arithmetic or integer conversion. The library must define the pointee's lifetime.

See [single-object native pointers](pointers.md) for the proposed typed access
model. It does not grant field access through an opaque resource tag.

### Owning opaque resources

[NativeHandle](../../std/kit/native/NativeHandle.kit) stores the owned pointer and its
cleanup lambda together. Closing detaches both before invoking the lambda. Reentrant
or repeated closes cannot invoke it twice, even if cleanup throws. Releasing detaches
the same state and returns the pointer without calling the lambda. Ownership is a
caller contract because other copies of a `NativePtr` cannot be revoked.

Use `handle.use` for scoped cleanup. The lambda runs in ordinary Kit execution.
The GC does not invoke Kit lambdas, so dropping an open handle leaks the resource.
The existing GC fallback for `NativeBuffer` is separate.
The proposed [managed pointer design](pointers.md#synchronous-destruction)
combines synchronous `free()` with deferred native cleanup for unreachable
owners. See the [implementation plan](pointers-plan.md).

### Borrowing and safety rules

- A C function may borrow a buffer only for the duration of the call unless the wrapper stays
  reachable. If C stores the pointer in a global, work queue, or long-lived object, the Kit
  side must keep the wrapper alive or transfer ownership; the GC cannot infer C-side liveness.
- C must not call `free` on a borrowed pointer. The proposed transfer API would call `release()`
  (which disarms automatic cleanup) and let C free it.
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

Kit-created buffers are freed only by Kit. A handle may adopt a C resource only
when the library transfers ownership. The runtime cannot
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
   `rtExit`/`exitProcess` in `std/kit/io/IO.kit` and remove the old `kit.rt.exit` native; update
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

## 7a. C-compatible struct layout (Stage 3a)

**Status: implemented.** Struct layout already follows C rules: fields in declaration order, each
aligned to its size, explicit `@FieldOffset`s on `@StructLayout(LayoutKind.Explicit)`, alignment
equal to the widest field, size rounded up to alignment (`layoutStruct`, `compiler/sema/SemaStructLayout.kit`).

Stage 3a adds:

- `sizeOf<S>()` and `alignOf<S>()` builtins returning `Long`, from the struct's computed
  `structSize` and `structAlign`. They take a non-generic struct type only: a generic struct's
  layout is per instantiation, so the value is not a constant at check time (rejected with a diagnostic).
- Pointer-based field access stays on `NativeBuffer`/`Array<UByte>` views (`asRef<S>(offset)`).
  `NativePtr<T>` remains opaque: it has no dereference, arithmetic or integer conversion.

Non-goals: typed reads through `NativePtr`, generic struct sizes, and `@C` struct parameters.

Tests: `tests/language/StructsLanguageTest.kit` (`sizeOfAndAlignOfFollowCLayout`,
`sizeOfDrivesNativeBufferViews`).

## 8. Later slices and open decisions

- **Stage 2b — direct C borrowing** and **Stage 2c — ownership transfer**, as described in §6.
- How owner-retaining slices should extend direct `NativeBuffer` borrowing.
- The grace period for deferred reclamation before concurrent GC arrives. The language-level rule is settled: `NativeBuffer` is GC-recognized
  internal cleanup, not a user finalizer.
