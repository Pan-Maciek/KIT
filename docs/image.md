# kit module images and self-contained executables

Status: **implemented (format version 21)**. Code: `src/image/image.*` (module image) and
`src/image/exe.*` (executables, footer); the CLI side is `kit build` in `src/main.cpp`, the
runtime of built executables is `src/kitrt.cpp`.

```sh
kit build app.k -o app                  # self-contained executable
./app 20                                # runs main(20); no other files needed
kit build --image-only app.k -o app.kimg  # just the module image (for debugging)
kit run app.kimg 20                     # run an image with the normal CLI
kit fmt app.kimg                        # print the IR stored in an image
```

## 1. The module image

A module image is a verified `kit::Module` serialized to bytes. The contract:

- `load(save(m)) == m` (`Module::operator==`, which compares everything, including the
  interned `Type`s) for every verified module. The unit tests check this for every example
  and test module, and that `save(load(save(m)))` gives identical bytes (save is
  deterministic).
- `load` bounds-checks every count, index and offset, checks counts against the bytes left
  *before* allocating, and links the result (`Module::link`). A truncated or corrupt image
  yields an error (`corrupt image: ...`), never a crash or a huge allocation.
- `load` does not type-check the code, and running a module requires that. `load_verified`
  is `load` plus the IR verifier; `kit` uses it for every image file it is given. Plain
  `load` of a complete program is only for images that kit wrote and verified itself and
  carries in its own binary: the program in a built executable and the embedded `kitc`.
  The checksum covers accidental damage to those.

### Layout

All integers are little-endian. The image starts with a 32-byte header:

| offset | type | field |
|---|---|---|
| 0 | `u8[8]` | magic `"KITIMG\0\0"` |
| 8 | `u32` | format version (`kFormatVersion`, currently 21) |
| 12 | `u32` | flags: bit 0 = module part (below); other bits must be 0 |
| 16 | `u32` | section count |
| 20 | `u32` | reserved (must be 0) |
| 24 | `u64` | checksum: FNV-1a 64 of the whole image with these 8 bytes taken as zero |

Then the section table, one 24-byte entry per section:

| type | field |
|---|---|
| `u32` | kind |
| `u32` | flags (must be 0) |
| `u64` | offset from the start of the image |
| `u64` | size in bytes |

Section data follows, each section 8-byte aligned (zero padding). The loader looks sections
up by kind, so their order does not matter. Each known kind must appear exactly once;
**unknown kinds are skipped**, so new optional sections can be added without a version bump.
A change that old readers must not ignore bumps the version.

Load order of checks: size, magic (`not a kit image`), version (`unsupported image format
version N`), checksum, flags, section table bounds, section contents, link (then verify, in `load_verified`).

### Module parts

A separately compiled module (a library in a `.klib` bundle, docs/modules.md §4) is saved as a
**part**: header flag bit 0, same sections. Calls and implementation references carry an open
signature; classes, fields and globals still use names, so a part names declarations of other
parts without resolving their indices. `load` refuses a
part (`this image is a module part ...`) unless called with `LoadOptions::link = false`, which
skips linking and returns the part as is; `link_modules` (`src/ir/ir.h`) merges parts,
rejects a name defined twice and two different `entry` names, and links; the caller verifies
the whole program.

### Sections

Notation: `str` is a `u32` index into the string table, `type` a `u32` index into the type
table, `n × {...}` a `u32` count followed by that many records.

**Strings (kind 1)** — `n × { u32 length, bytes }`. Every name (classes, fields,
functions, registers, labels, callees) and every string literal, deduplicated. Bytes are
stored as is (string literals are checked for UTF-8 by the verifier).

**Types (kind 2)** — `n × { u8 tag, payload }`, one entry per distinct `Type` used:

| tag | type | payload |
|---|---|---|
| 0–6 | `void i32 i64 f64 bool u8 ref` (the `TypeKind` value; 6 = untyped `ref`) | — |
| 8–13 | `i8 i16 u16 u32 u64 char` (the `TypeKind` value; version 11+) | — |
| 16 | `ref<Class>`, `ref<Class<args>>` | `str` class name, `n × type` type arguments (each an *earlier* entry) |
| 17 | `ref<String>` | — |
| 18 | `ref<Array<E>>` | `type` element, which must be an *earlier* entry (so no cycles) |
| 21 | `ref<ImmutableArray<E>>` | as 18 |
| 22 | `ref<ReadOnlyArray<E>>` | as 18 |
| 19 | type parameter `T` | `str` name, `u32` index into the enclosing type-parameter list |
| 20 | `ref<fn<(P...) -> R>>` | `type` return type, `n × type` parameter types (all *earlier* entries; version 7+) |
| 23 | `struct<S>` | `str` struct name (version 19+) |
| 24 | `byref<E>` | `type` element, an *earlier* entry (version 19+) |

Bit 7 (`0x80`) of a ref tag (6, 16, 17, 18, 20) or of tag 19 marks the type nullable (`ref?`,
`ref<Node?>`, `ref<String?>`, `ref<Array<E>?>`, `ref<fn<...>?>`, `T?`); without it the type is non-null. An array
element's and a type argument's nullability is part of its own (earlier) entry. The bit on any
other tag is corrupt. (Version 5 added tag 19 and the type arguments of tag 16.)

Loading turns entries back into interned types (`RefType::class_` / `string` / `array`), so
`ref<Node>` from an image is the same `Type` as `ref<Node>` parsed from text. Class names are
checked (identifier syntax, not reserved) before interning, so a corrupt image cannot put a
bogus entry into the process-wide `RefType` table.

**Classes (kind 3)** — `n ×` class records (classes and interfaces, version 3+):

```
str  name
u8   flags                           (bit 0: is_interface, bit 1: is_abstract)
str  parent                          ("" for none)
n × str                              super-interfaces (interfaces only)
n × { str name, type type }          own fields
n × { str name, str impl, type ret, n × type param }   vtable slots (impl "" = abstract)
n × { str iface, n × str impl, n × type arg }          interface implementations (with the interface's type arguments)
n × { str name, u32 bound }          type parameters (bound: a type index, or 0xFFFFFFFF for none)
n × type                             parent's type arguments
n × (n × type)                       type arguments per super-interface
```

**Functions (kind 4)** — `n ×` function records:

```
str  name
type return type
u32  num_params                      (params are regs[0 .. num_params))
u8   flags                           (bit 0: is_extern; other bits must be 0)
u16  num_this_tparams                (leading type parameters bound by the receiver)
n × { str name, u32 bound }          type parameters (bound: a type index, or 0xFFFFFFFF for none)
n × type                             closure capture types (Function::captures; version 7+)
n × { str name, type type }          registers
n × str                              string literals (Function::strings)
n × { str callee, str method, str sig, n × u16 reg, n × type arg }   call table (Function::calls; method "" for `call`; sig: open parameter signature, version 21+)
n × { str class, str field, n × type arg }                  member table (Function::members; field "" for `new`)
n × str                              global table (Function::globals)
n × type                             is.type / cast targets (Function::type_ops)
n × i64                              64-bit constant pool (Function::consts; version 15+)
n × { u16 default, n × { i32 value, u16 target } }   switch tables (Function::switches; version 16+)
n × { str label, u32 n, u32 len, bytes }   blocks: n instructions in `len` bytes
```

**Globals (kind 5)** — `n × { str name, type type, str init }` (`init`: the lazy initializer,
empty for none; version 9+), then `str entry` (Module::entry, the entry function; empty means
`main`; version 8+).

**Structs (kind 7)** — `n × { str name, u32 size, u32 align, str equals, str hash, n × { str name, type type, u32 offset } }`
(version 19+; the count is 0 for a module without structs). (Kind 6 is the
executable's `Code` section, §2.)

An `instr` is a variable-length record of a compact stream (version 18,
[ir-v2.md](ir-v2.md) D6), not a copy of `kit::Instr`:

```
u8   opcode    base opcode; bit 7 means a modifier byte follows
u8   mod       TypeKind spelling (only when bit 7 is set)
...  operands  by shape (below)
```

Integers are LEB128: registers are `varint(r + 1)` with 0 for `kNoReg`, a block is a `varint`
index, a side-table index is an unsigned `varint`, and an inline immediate is a zigzag `varint`.
Operand `b`, when it may be an immediate, is a register `varint(r + 1)` or 0 followed by the
immediate (which sets `kImmB`). Per shape: Const writes `dst` then the immediate (none for
`const.null`/`default`); Mov/Unary write `dst, a`; Binary `dst, a, b`; Store `a, b, c`; Call and
ClosureNew `dst, imm`; Jmp `b`; Br `a, b, c`; Switch `a, imm`; Ret `a`; Trap `imm`; ConstStr `dst,
imm`; New `dst, imm`; FieldLoad `dst, a, imm`; FieldStore `a, imm, c`; GlobalLoad `dst, imm`;
GlobalStore `a, imm`; RefStore `a, c`; TypeOp `dst, a, imm`; Effect `a`; ClosureCap `dst, a, imm`; ClosureCall
`dst, a, imm`. Version 15 moved 64-bit constants into `Function::consts`, and version 17 split the
opcode into a base `op` plus the `mod` TypeKind spelling. The loader rejects unknown opcodes,
invalid `(op, mod)` pairs, out-of-range register/block/side-table indices, varint overflows and
streams that do not end exactly after `n` instructions (and the runtime-internal opcodes,
`$eq.virt` and the like); everything else is left to the verifier.

The resolved indices (`CallInfo::callee_index`, `MemberRef::class_index` / `field_index`)
are not stored: `link()` recomputes them from the names after loading.

### Structured linking metadata

**Planned, not the format above.** [P3.5 structured linking](modules.md#structured-linking)
keeps the section directory, string pool, indexed types and compact instruction stream.
Version the incompatible changes to part and executable images together. Use fixed-width
indexable records with offsets/counts into variable-length pools for signatures and
argument lists. Record indices are local to an image, never process pointers or public IDs.

- `ModuleDef`/`ModuleRef`: name, version and dependency edges. `TypeDef`/`TypeRef`:
  module, package, name and declaration metadata. Preserve ownership and visibility
  for functions, fields and globals too.
- `TypeSpec` and interned signatures: constructed types, parameter and result types,
  including nested nullability. Distinguish class and method type parameters by tag
  and ordinal. Keep their names for diagnostics only.
- `MethodDef`/`MethodRef`: owner, name, generic arity and open signature. `MethodSpec`
  pairs the selected declaration with its declaring type instantiation and method
  arguments. `MethodImpl` maps an overridden or implemented declaration to a body.

For `call.virt [io]Writer::append[ref<String>](%writer, %text)`, the part's call
table stores a reference to `Writer` in module `io`, method `append` with its
signature, and the two register indices. Multiple sites reuse the same `MethodRef`.
The instruction still encodes only opcode, destination (zero for no result) and
call-table index. At final link, remap targets to a direct function, a class slot
or an interface plus slot, retaining the type argument context for generic calls.

Keep optional precompiled `Code` metadata separate: map exact bodies to blocks
identified by implementation and structured shape tags, not printed `#T` names.
Validate bindings against the exact ABI, operations and GC layout before installation.
Round-trip both parts and linked images; reject invalid indices, wrong parameter
scopes and incompatible bindings. No physical slot or code shape defines an overload.

## 2. Self-contained executables

`kit build <file.k|file.kir|file.kimg> -o out` compiles and verifies the input, precompiles its
reachable functions ([jit.md](jit.md), "Precompiled code"), serializes both (the code as the
optional `Code` section, kind 6, which `load` skips), and writes

```
[ kitrt (the runtime, embedded in kit) | zero padding to 4 KiB | module image | 40-byte footer ]
```

to a temporary file in the output directory (`.out.tmp.XXXXXX`), `chmod 0755`, `fsync`,
then renames it over `out`, so a failed build never leaves a half-written executable.
The ELF loader ignores bytes past the program headers, so the result runs like `kitrt`.
(`strip` would cut the appended data off; don't strip built executables.)

`kitrt` (`src/kitrt.cpp`) is the VM, JIT, GC and image loader, without the compiler, the `.kir`
parser or the verifier: it starts in the precompiled code and compiles anything
else on first call. CMake builds it first and embeds it into `kit`, so `kit` is
still a single file and the runtime always matches the compiler that wrote the image.

Footer (the last 40 bytes of the file):

| offset | type | field |
|---|---|---|
| 0 | `u8[8]` | magic `"KITEXE\0\0"` |
| 8 | `u64` | image offset (from the start of the file; 4 KiB aligned) |
| 16 | `u64` | image size |
| 24 | `u32` | image format version |
| 28 | `u32` | reserved (0) |
| 32 | `u64` | FNV-1a 64 of the image bytes |

### Startup

`kitrt` opens `/proc/self/exe` and reads the last 40 bytes.

- No footer magic: an error (the bare runtime has no program).
- Footer present: check version, that offset + size + footer is exactly the file size, and
  the checksum; read the image, `load` it (not verified again), install the code, and call its `main` with the process's
  arguments (`argv[1..]`), converted to `main`'s parameter types exactly like `kit run` does.
  A non-void result is printed on stdout like `kit run`. Exit code 0 on success; on a bad
  argument, a damaged image or a runtime error the message goes to stderr (prefixed with the
  program name) and the exit code is 1.
- All arguments belong to the program, so GC options come from the environment only:
  `KIT_GC_STRESS=1` (collect at every allocation), `KIT_GC_STATS=1` (statistics on stderr),
  `KIT_HEAP_SIZE=BYTES` (initial young generation), `KIT_MAX_HEAP=BYTES`.

The entry point is always `main`; `kit build` refuses a module without one.

### What the executable depends on

`kit` and `kitrt` are linked with `-static-libstdc++ -static-libgcc` (CMake option
`KIT_STATIC_RUNTIME`, default ON; ignored with `KIT_SANITIZE`, whose runtimes are shared
libraries anyway) and asmjit is linked statically, so `ldd` shows only the glibc family:
`linux-vdso`, `libm`, `libc` and `ld-linux`. A fully static (musl) runtime is a later
roadmap item.

## 3. Future: an mmap-able image

Version 1 is a plain serialization: loading copies everything into `std::vector`s and
`std::string`s, and the VM then computes layouts and MethodTables and copies
string literals into the heap's image area (see [memory.md](memory.md), "image heap").
That costs time proportional to the module, which is fine for now.

A later version can be mapped in place instead:

- **Page-aligned sections.** The image already starts on a 4 KiB boundary inside the
  executable; sections would be page-aligned too, so the runtime can `mmap` the executable
  read-only (`MAP_PRIVATE`) and point into it.
- **Pre-baked image heap.** Because the world is closed, `kit build` can compute every class
  layout and emit the MethodTables, `String` objects for the literals and other constants
  in their final in-memory form (object header + payload), with pointers stored as
  image-relative offsets plus a relocation list (or the image mapped at a fixed address).
  The GC already treats any pointer outside the from-space as non-moving and unscanned, so
  objects inside the mapped image need no extra GC support.
- **Code in final form.** Instructions are already fixed-size records; the VM and the JIT
  could read them straight from the mapping, with call/member side tables holding resolved
  indices / field offsets instead of names.
- **Sparse side tables for site metadata (planned, [ir-v2.md](ir-v2.md) D4, P6).** Version 15
  removed per-instruction `site` and moved 64-bit constants into `Function::consts` (16-byte
  in-memory `Instr`); version 17 added the base opcode + `mod` byte, and version 18 replaced the
  fixed 15-byte record with a compact variable-length bytecode stream (orthogonal base opcode +
  modifier/prefix byte + LEB128 registers and immediates). The remaining step adds sparse source
  position tables and optional site metadata.
- **Visibility metadata and stripped release images.** Record `private`/`internal` visibility on
  declarations so `.klib` dependents can type-check directly from `module.kimg` without bundling
  sources ([modules.md](modules.md) §4), and strip register/block debug names from release
  executables once source-position tables handle stack traces.
- **Extra sections** for an embedded PGO profile (`--pgo`) and, later, AOT code. These are
  the kind of additions the section table and "skip unknown kinds" rule are there for.
