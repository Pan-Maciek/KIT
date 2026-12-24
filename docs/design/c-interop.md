# C interop and JIT intrinsics

Status: Stages 1, 2a, 2b and 3a shipped, with opaque pointers and `NativeHandle` adopt/release.
The open items are listed in [§7](#7-open-work). Related: [roadmap](../roadmap.md),
[language reference](../language/reference.md#1-files-packages-visibility-globals) (native usage),
[IR](../internals/ir.md), [image](../internals/image.md), [JIT](../internals/jit.md) and
[memory](../internals/memory.md).

## Status

| Area | Scope | State |
|---|---|---|
| Stage 1 | `@C` and `@Intrinsic` externs; scalar ABI (`Int`, `UInt`, `Long`, `ULong`, `Double`, `Unit`); `exit` intrinsic; bundled C library | Shipped (§2-§5) |
| Stage 2a | Owned `NativeBuffer` with GC-driven reclamation (§6) | Shipped |
| Stage 2b | Borrowing a `NativeBuffer` into a C call (§6) | Shipped |
| Opaque pointers | `NativePtr<T>` arguments and results (`p` and `P` codes) (§6) | Shipped |
| `NativeHandle` | Adopt and release of owned opaque resources (§6) | Shipped |
| Stage 3a | C-compatible struct layout, `sizeOf` and `alignOf` (§4) | Shipped |
| Open | Structs by value, narrow integer types, variadics, callbacks, buffer slices, `NativeBuffer` ownership transfer, dynamic linking | See [§7](#7-open-work) |

## 1. Direction

C interop starts with **statically linked C libraries**, not `dlopen`. A project names the
static libraries it needs in `kit.toml`; the compilation unit references symbols with
`@C("<symbol>") external fun`. Dynamic linking and loading are deliberately deferred.

Three declaration kinds are kept separate:

| Annotation | Meaning | Resolved by |
|---|---|---|
| `@Native("<name>")` | runtime-implemented handler, e.g. `kit.rt.*` | `Vm::natives_` C++ table |
| `@C("<symbol>")` | foreign C function in a static library | generated native symbol table + asmjit C-ABI stub |
| `@Intrinsic("<name>")` | JIT-recognized pseudo-function | JIT intrinsic registry; no symbol lookup |

`external fun` remains the declaration syntax. An unannotated `external fun` is a runtime native
bound by its Kit name, equivalent to `@Native` with that name. The three annotations are mutually
exclusive and only valid on bodyless, non-generic `external fun` declarations.

`@Intrinsic("exit")` lowers `exitProcess` to a direct intrinsic that requests VM exit and
unwinds. It must not kill the host process: embedded `kit test`, `precompiled` and `toolRunImage`
runs observe `Vm::exit_code()`.

Stage 1 also compiles a small set of C functions into a bundled native static library linked into
the runtime, giving an end-to-end target for `@C` without per-project relinking.

## 2. Declaration and IR representation

```kotlin
@C("native_add")
external fun nativeAdd(a: Int, b: Int): Int

@Intrinsic("exit")
external fun exitProcess(code: Int): Nothing
```

- `@C` takes a non-empty C/linker symbol name; the Kit function name is independent and may be
  overloaded or renamed. A symbol declared more than once across modules must have the same
  ABI signature; the linker merges compatible declarations and rejects conflicts.
- `@Intrinsic` takes a name from a fixed registry, which also fixes the required signature. An
  unknown name or mismatched signature is a compile or verify error. Intrinsics have no C or
  runtime symbol binding.
- A function's declaration identity is its Kit name and signature. Its **extern binding**
  identity is the kind plus binding name, and linking or deduplication compares both.
- `@C` calls are non-fallible and do not use Kit's error channel. C errors are ordinary return
  values or `errno`; safe wrappers decide how to expose them.
- Direct calls are the supported use. An intrinsic or C extern used as a function value is
  rejected until a real wrapper function is specified.

### IR and image

The extern binding kind and name replace the older `is_extern` + `native_name` pair:

```
native     kit.rt.stdoutWrite
extern fun [std]rtStdoutWrite(...)

c          native_add
extern fun [app]nativeAdd(%a: i32, %b: i32): i32

intrinsic  exit
extern fun [std]exitProcess(%code: i32): void
```

The image function record stores the kind with the binding string. The verifier enforces:

- `@C` parameters and results are ABI scalars (`i32`/`u32`, `i64`/`u64`, `f64`, `void`) or the
  native pointer forms in §6. Refs, arrays, strings, structs by value, byrefs, other nullable
  types, wide values, fallible returns and `Nothing` as a C result are rejected.
- `@Intrinsic` signatures are checked against the registry table.
- `Nothing` is allowed for an intrinsic that never returns normally. The JIT and precompiler must
  treat the call as non-returning, not merely as a `void` extern call.
- Existing extern rules remain: no generics, captures or bodies.

Image layout changes follow the [change recipe](../changes.md#change-the-ir-or-image-layout).

## 3. Static linking and `kit.toml`

```toml
[native]
static_libs = ["native/libmystuff.a"]
```

Paths are relative to the project directory (the directory containing `kit.toml`) and are passed
in order. Only static archives are accepted. Library modules may declare `@C` functions, but the
root app manifest supplies the archives until bundles carry a native dependency format.

### The packaging constraint

`kit build` copies the runtime prefix from the running `kit` executable and appends the `.kimg`
image. A static archive cannot be added to an already-linked executable, so:

- **Bundled native library:** CMake compiles the small C library and its `KitNativeSymbol` table
  and links them into `kitrt` and `kit`. `kitrt --image` and a pure-Kit `kit run` need no
  compiler, since those executables already contain the symbols.
- **Project static libraries:** `kit build` relinks. [NativeLink.kit](../../compiler/cli/NativeLink.kit)
  validates the archives, then links the startup object, runtime archives, the project's archives
  and the generated binding table into a new runtime executable, and appends the image. The build
  system exposes those runtime artifacts and the link line.
- A native project's `kit run` and `kit test` build and execute a temporary linked runtime rather
  than running the image in-process, because symbols cannot be added to a running `kit`. `kit check`
  and editor or query commands do not link. A bare `kitrt --image app.kimg` works only when the app
  needs no project archives.
- If the host toolchain is missing, the error names the missing compiler, linker or runtime
  archive instead of failing to resolve symbols later.

### Native toolchain distribution

CMake stages the startup object, static archives, binding header and toolchain configuration in
`kit-native/` beside `kit`. Distribute that directory with the compiler for native projects. Pure
Kit projects and the bundled C functions need only `kit`. A linked application has no dependency on
this directory.

On x86-64 Linux with glibc, CMake sets `KIT_BUNDLE_LLVM` when it finds Clang and LLD at configure
time. The [staging script](../../tools/stage-llvm.sh) copies both tools, their non-glibc dependencies,
Clang's freestanding `stdint.h`, startup objects and link libraries. This sysroot covers the generated
binding table; project C sources still compile into archives separately.

For `kit build`, `kit run` and `kit test`, Clang compiles the binding table with system include
search disabled, and LLD receives explicit paths for startup objects, runtime libraries and project
archives. The CLI compiles the project once and writes the image and a private JSON request into a
temporary link directory. The linked child resumes without reading sources or the manifest:

- `run` passes the resolved entry, arguments and VM options.
- `build` passes the pruned image and output path; the child precompiles and packages it.
- `test` passes the selected test references, display names, source locations and reporting options.

The parent waits, forwards the child's status and removes the workspace. Neither the request nor its
image is needed by a packaged application.

`CC` and `CXX` independently override the compiler and link driver (one executable name or path per
variable). Builds without bundled LLVM use `cc` and `c++`, including sanitizer builds that need
matching instrumentation libraries. A damaged LLVM bundle is an error, not a silent switch to host
drivers.

#### Pinned Ubuntu inputs

On Ubuntu 26.04 amd64 with `main` and `universe` enabled, the optional
[fetch script](../../tools/fetch-llvm.sh) prepares a pinned LLVM 21.1.8 toolchain before a fresh
Debug configure:

```sh
tools/fetch-llvm.sh build/llvm-pinned
bin="$PWD/build/llvm-pinned/llvm-21-input/usr/lib/llvm-21/bin"
cmake -S . -B build -DKIT_BUNDLE_LLVM=ON \
    -DKIT_CLANG="$bin/clang" -DKIT_LLD="$bin/ld.lld"
cmake --build build --target kit_exe -j1
ctest --test-dir build -R '^c_interop_project$' --output-on-failure
```

The script verifies packages by SHA-256 and needs no root access. Keep `build/llvm-pinned/debs/` to
repeat the extraction offline. It does not overwrite an existing extraction. This pins LLVM, not the
whole sysroot: the host still supplies GCC development files, glibc and non-LLVM shared libraries.

### Symbol table

Without `dlsym`, each native build generates a C table from the linked IR's reachable `@C`
declarations:

```c
#include "bundled.h"
#include <stdint.h>
extern int32_t native_add(int32_t, int32_t);
const KitNativeSymbol kit_project_symbols[] = {
  {"native_add", (void (*)(void))native_add, "iii"},
  {0, 0, 0}
};
```

The table is compiled and linked with the runtime and project archives, so the linker catches
missing symbols at build time. At runtime the table loads once; a missing entry is a deterministic
startup error.

Symbol addresses are not known when a `kit build` image's machine code is generated. Precompiled
calls go through a load-time-fixed slot table, in the style of the runtime-helper fixups, or through
a runtime helper that dispatches by binding index. JIT code installs per-binding stubs when compiled.

## 4. C ABI and call lowering

Target the System V x86-64 ABI first, the current JIT architecture.

| Kit | C / SysV |
|---|---|
| `Int` / `UInt` | `int32_t` / `uint32_t`, integer register low 32 bits |
| `Long` / `ULong` | `int64_t` / `uint64_t`, integer register |
| `Double` | `double`, `xmm0`..`xmm7`, returned in `xmm0` |
| `Unit` | `void` |
| `Nothing` | intrinsic-only non-returning control flow |
| `NativeBuffer`, `NativePtr<T>` (and `?`) | `uint8_t*` / `void*`; see §6 |

No implicit widening or narrowing between Kit types. Narrow integer types (`Int8`, `Short`,
`Byte`, `UShort`, `Boolean`, `Char`) join the ABI only after their register-extension and
return-truncation rules are tested. Kit has no `Float` type yet.

**Struct layout (Stage 3a).** Structs follow C rules: fields in declaration order, each aligned to
its size, explicit `@FieldOffset`s under `@StructLayout(LayoutKind.Explicit)`, alignment equal to the
widest field, and size rounded up to alignment (`layoutStruct` in
[SemaStructLayout.kit](../../compiler/frontend/sema/SemaStructLayout.kit)). `sizeOf<S>()` and `alignOf<S>()`
return `Long` for non-generic structs; a generic struct's layout varies per instantiation, so the
call is rejected at check time. Tests: [StructsLanguageTest.kit](../../tests/language/StructsLanguageTest.kit)
(`sizeOfAndAlignOfFollowCLayout`, `sizeOfDrivesNativeBufferViews`). Field access through
memory stays on `NativeBuffer` and `Array<UByte>` views (`asRef<S>(offset)`); `NativePtr` has no
typed reads, and `@C` struct parameters remain open.

Lowering uses asmjit to generate the C-ABI call stub:

1. **Bring-up path:** a per-signature, per-binding stub reads argument slots from a small array,
   loads the integer and `xmm` registers, places overflow arguments on the stack with 16-byte
   alignment, calls the symbol and returns the result bits. The existing slow-call helper path can
   invoke it first, which gives correct results without changing every tier's call lowering.
2. **Direct path (open):** JIT call sites would emit the ABI marshalling or call the stub through a
   fixed code-table slot. Calls currently go through the shared stub slots, which precompiled and JIT
   callers both use. Each tier (T0, T1, T2) and precompiled code must agree, and a binding with an
   unsupported signature is rejected at verification time.

GC safety rule: managed references are never passed as C pointers. Scalar signatures make this
automatic. Pointer forms go through the rooted paths in §6. C calls are not safepoints and must not
allocate on the Kit heap. Callbacks need their own boundary design.

## 5. Intrinsics in the JIT

An intrinsic is an extern declaration with an intrinsic binding. The `call` opcode stays the same,
but the JIT compiles the call specially instead of looking it up as a native:

- A registry maps the intrinsic name to its required IR signature and compilation behavior.
- Simple machine-instruction intrinsics (future bit operations, math) emit inline code and no
  call or safepoint.
- `exit` calls the runtime helper and control-flow sequence, requests VM exit and unwinds through
  the existing exit path. It does not call libc `exit()`.
- Intrinsics are handled in all tiers and in precompiled code. No slow-call fallback can look up a
  runtime native with the same name.
- The compiler, verifier and C++ runtime each need the registry. Unknown names are rejected during
  compilation. A missing runtime implementation is a load or compile error, never a crash.

The registry holds `exit` only. Existing bit-counting operations can move to intrinsics later.

## 6. Native memory and ownership (Stage 2)

Native allocations are represented by a built-in **GC-managed `NativeBuffer` wrapper**. The GC
recognizes the wrapper type and frees its C-heap allocation when the wrapper becomes unreachable.
This is internal cleanup, not a user-configurable finalizer.

Two ownership cases apply:

1. **Borrowed:** Kit owns the allocation and C borrows it for the duration of a call (shipped, 2b).
2. **Transferred:** C returns an allocation that Kit adopts, or Kit hands an allocation to C, which
   becomes responsible for freeing it. Neither side may free while the other owns it. Adoption of
   opaque resources ships through `NativeHandle`. Transfer of `NativeBuffer` is open (§7).

The user-facing API (buffer operations, C-string copies, `NativePtr` and `NativeHandle` usage,
and the rules for declaring and calling `@C` functions with these types) is in the
[language reference](../language/reference.md). This section records the design behind it.

### Owned buffers (Stage 2a, implemented)

[NativeBuffer](../../std/kit/native/NativeBuffer.kit) is a zero-initialized byte buffer with `Long`
sizes and indices, and `close()` is idempotent. Closing affects every alias. A closed buffer reports
`size == 0L`. An open zero-length buffer is distinct from a closed one.

### Wrapper representation and reclamation

The runtime reserves the fieldless `[std]NativeBuffer` class and marks its MethodTable. The 16-byte
wrapper has a hidden, non-reference slot after its header. Zero denotes a closed buffer. Otherwise
the slot indexes a per-heap table holding a weak owner, the allocation pointer and the byte count.
Kit code cannot manufacture a pointer or set the slot. The table is not scanned as roots. Only the
runtime allocation helper registers owners.

- After young evacuation, forwarding addresses identify live young owners. Old owners stay
  untouched. Full collections use the mark bitmap and computed slide destinations.
- Both collectors update weak owners after workers join. Null-owner entries form the deferred
  reclamation queue. `Heap::after_gc` drains it after copying or sliding, on the mutator thread,
  without allocating. Each removal moves the last entry into the vacated slot and updates the
  surviving wrapper. Explicit close removes an entry immediately. Heap teardown releases outstanding
  allocations, including in embedded test VMs.
- `HeapStats::native_bytes` counts outstanding payload bytes against the heap limit. Allocation
  roots the wrapper and retries once after a full collection under pressure. The heap verifier checks
  ownership and byte accounting. A future concurrent collector must defer cleanup until the liveness
  decision is final and no mutator can reach the owner.

### C borrowing (Stage 2b, implemented)

The call stub keeps each non-null `NativeBuffer` parameter rooted and passes only its payload
pointer to C (signature code `b`). A `NativeBuffer?` parameter uses code `B` and passes `NULL` for a
null reference. A closed buffer raises `IllegalStateException` before C runs.

### Opaque pointers

`NativePtr<T>` is a fieldless generic class with a hidden, untraced address word. The SysV stub
unwraps arguments as `void*`: `p` for required, `P` for optional. Only `P` is valid for pointer
results. After C returns, the stub maps NULL to null and wraps other addresses with the exact closed
type's method table. The wrapper can move during GC and has no cleanup responsibility. It exposes no
dereference, arithmetic or integer conversion, and the library defines the pointee's lifetime. The
typed access model in [pointers.md](pointers.md) is a proposal and does not grant field access.

### Owning opaque resources

[NativeHandle](../../std/kit/native/NativeHandle.kit) stores the owned pointer and its cleanup
lambda together. Closing or releasing detaches that state first, so cleanup runs at most once, even
if it throws. Ownership is a caller contract, because other copies of a `NativePtr` cannot be revoked.

The GC does not invoke Kit lambdas, so dropping an open handle leaks the resource. The GC fallback
for `NativeBuffer` is separate. The proposed [managed pointer design](pointers.md#synchronous-destruction)
adds synchronous `free()` and deferred cleanup for unreachable owners.

### Borrowing and safety rules

- A C function may borrow a buffer only for the duration of the call unless the wrapper stays
  reachable. If C stores the pointer in a global, a work queue or a long-lived object, the Kit side
  must keep the wrapper alive or transfer ownership. The GC cannot infer C-side liveness.
- C must not call `free` on a borrowed pointer.
- With no C callbacks, no GC safepoint runs during a C call, so a rooted borrow argument cannot be
  collected mid-call. Callbacks need the wrapper rooted across the C call and any nested Kit
  execution.
- A raw `Span` with a null GC base (the planned native-memory layout in
  [memory.md](../internals/memory.md)) does not root its owner. A pointer or span type used at a
  `@C` boundary must carry the wrapper reference, or be passed as a separately rooted argument.

### Tracking whether C freed an allocation

Kit-created buffers are freed only by Kit. A handle adopts a C resource only when the library
transfers ownership. The runtime cannot reliably observe a C library calling `free` directly on a
pointer Kit still owns, which would be a double free. Wrapping the allocator (for example linker
`--wrap=malloc/free`, a header before the payload, or a custom allocation table) helps in a
controlled build, but statically linked libraries may bind directly to libc. A debug allocator mode
can detect some double frees and leaks. The ownership contract remains required for correctness.

## 7. Open work

- **Structs by value** in `@C` signatures. Layout exists (§4); the ABI classification does not.
- **Narrow integer types** in `@C` signatures (see §4 for the list and the test requirement).
- **Variadic** C functions.
- **Callbacks**: C calling back into Kit, including rooting and reentrancy rules.
- **Buffer slices**: owner-retaining views that extend direct `NativeBuffer` borrowing.
- **`NativeBuffer` ownership transfer**: C takes or returns a buffer whose owner changes. Adoption
  of opaque pointers already ships through `NativeHandle`.
- **Dynamic linking** and `dlsym`.
- **`errno` helpers** for safe wrappers.
- **Direct call-site marshalling** in the JIT tiers (§4, item 2).
- **Grace period** for deferred `NativeBuffer` reclamation before a concurrent collector exists.
  The rule is settled: `NativeBuffer` cleanup is internal GC behavior, not a user finalizer.
- **Typed native access and managed owners** are proposals in [pointers.md](pointers.md), which
  also records an open question about adopting arbitrary pointers.
