# C interop and JIT intrinsics (draft)

Status: draft, 2026-12-16. This records the Stage 0/1 direction and the open questions that
remain before implementation. Related: [README](../../README.md#design-goals),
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

`extern fun` remains the declaration syntax. An unannotated `external fun` keeps its current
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

- **Bundled native library:** CMake compiles the small C library and links it into `kitrt` and
  `kit` directly. Stage 1 can resolve its symbols with a fixed table and needs no relink.
- **Project static libraries:** a project with `static_libs` must be **relinked**. The build
  system must expose linkable runtime artifacts (startup object + runtime/core archives and the
  required link line), and `kit build` runs the system linker over those artifacts, the
  project's static archives, and a generated binding table, then appends the `.kimg` image.
- Because symbols cannot be added to the already-running `kit` process, a native project's
  `kit run` and `kit test` must build and execute a temporary linked runtime executable rather
  than running the image in-process. `kit check` and editor/query commands do not need to link.
  If the toolchain is unavailable, the error should name the missing linker/archive artifacts.

Open implementation detail: how the single `kit` binary ships or locates the linkable runtime
artifacts (extracted from embedded resources, or an installation directory). The user-facing
project model should not depend on that choice.

### Symbol table instead of dynamic lookup

Without `dlsym`, each native build generates a small C table from the linked IR's reachable
`@C` declarations:

```c
typedef struct {
  const char* name;
  void* address;
} KitNativeSymbol;

static const KitNativeSymbol kit_native_symbols[] = {
  {"native_add", (void*)native_add},
  /* ... */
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

## 6. Native memory and ownership (Stage 2 problem, not solved here)

The first gap after scalar calls is memory passed to and from C. Two ownership cases must be
kept distinct:

1. **Kit-owned allocation passed temporarily to C.** The C call may read/write the bytes but
   the Kit side remains responsible for freeing them.
2. **Ownership transfer.** C allocates and returns memory (or Kit allocates and hands it to C,
   which will free it). Neither side may free while the other owns it.

### Recommended starting point: explicit, deterministic ownership

Start with a native pointer/buffer type separate from managed references and a standard
wrapper with explicit lifetime:

- A pointer/native-memory value must not be a GC reference. Use either the planned
  `byref`/`ref.from_addr` + native-base `Span<UByte>`/`ReadOnlySpan<UByte>` model, or a
  distinct raw pointer type that lowers to the same bytes; this is still a surface-syntax
  decision.
- `NativeBuffer`/`CPointer` wrappers own an allocation obtained through C `malloc` and expose
  a length and pointer for `@C` calls. `close()` calls C `free`; it is idempotent and marks the
  wrapper closed. A `release()` operation transfers ownership to C (or to the caller) and
  clears the owner so Kit never frees it later.
- Conversions from `String`/`Array`/`ImmutableArray` are explicit copies into native memory
  (and copy back when requested). Strings remain NUL-free; a C-string wrapper/buffer adds a
  terminator explicitly. Passing a managed array/string pointer directly is disallowed.
- C can allocate memory for Kit: a `@C("malloc")` / `@C("free")` binding or dedicated runtime
  helpers create the same wrapper. Ownership is clear because the wrapper was created by an
  allocator known to Kit.
- Forgetting to close leaks; it does not corrupt memory or leave a dangling pointer. A debug
  allocator/audit mode can report leaks without changing the safety model.

This fits the existing "no finalizers" decision and works with a moving/concurrent GC, because
nothing in C ever points into the GC heap.

### Automatic freeing is a later, separate design

A special managed pointer that frees its C-heap allocation when reference-lost is not part of
Stage 2. It conflicts with the current no-finalizers rule and has unresolved semantics:

- The GC would have to run or enqueue `free` deterministically and safely outside GC threads;
  a concurrent/moving collector introduces ordering and allocator-lock hazards.
- The runtime cannot know whether C retained the pointer, freed it itself, or expects a later
  callback to use it unless ownership is tracked. Auto-freeing after C `free` is a double free.
- Replacing `malloc` can only observe allocations routed through the replacement. Statically
  linked C code may bind directly to libc `malloc`/`free` at link time, so an interposed
  allocator is not a reliable ownership oracle (linker wrapping or a custom allocator could
  help for controlled libraries, not arbitrary ones).

If cleanup is added later, it should be a separate design: an object kind with an explicit
`close()`, a queued cleanup notification processed at a safe point (not a user finalizer), and
optional tracked allocation for buffers known to be Kit-owned. Explicit ownership should
remain available, and ownership transfer must always disable automatic cleanup.

## 7. Implementation checklist for Stage 1

1. **Front end:** parse/format `@C` and `@Intrinsic` alongside `@Native`; retain legacy
   unannotated externs; semantic/verifier validation and diagnostics.
2. **IR/image/linker:** extern binding kind + name, image round trip, linker merge/conflict
   rules, verifier checks, image version/seed update.
3. **Intrinsics:** registry and JIT lowering for `exit`; replace `rtExit`/`exitProcess` in
   `std/kit/io/IO.k` and remove the old `kit.rt.exit` native; update tests and bootstrap seed.
4. **Bundled native library and symbol table:** small C functions compiled by CMake and linked
   into `kitrt`/`kit`; generated/hand-maintained symbol table for resolution; tests covering
   JIT and precompiled executables.
5. **Asmjit C ABI stubs:** scalar signatures, register and stack arguments, `Double` returns,
   `Unit`; direct/slow-path integration and tests (`abs`-style functions, many arguments,
   mixed int/double, negative values). Verify `kit run` and `kit build` paths.
6. **Project static libraries:** parse `[native] static_libs`, implement the relink/temporary
   executable path for `kit build`/`kit run`/`kit test`, generated binding table, and clear
   diagnostics for missing archives/linker/unresolved symbols.

## 8. Open decisions

- Whether Stage 1 ships project `[native]` relinking immediately after the bundled library, or
  first exposes `[native]` parsing/validation and completes relinking in the next slice. (The
  bundled library alone can finish the syntax/intrinsic/C-call work earlier.)
- How `kit` locates/ships the linkable runtime artifacts for project-native builds.
- The exact native pointer surface API for Stage 2: raw pointer type vs `byref`/spans with
  absolute native base, and where `NativeBuffer`/C-string wrappers live in `std`.
- Whether automatic cleanup is ever wanted enough to revise the no-finalizers rule, and if so,
  what ownership-transfer rules are exposed in the language.
