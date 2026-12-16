# kit module images and self-contained executables

Status: **implemented (format version 30)**. Writers: [compiler/image/](../../compiler/image)
(default for `.k` compilation, `kitc`, and `.klib` bundles) and `src/image/image.*`
(C++ reader/verifier/writer); `src/image/exe.*`
handles executables and footers. The CLI side is `kit build` / `kit ir inspect` in
`src/cli/main.cpp`, and the runtime of built executables is `src/cli/kitrt.cpp`.

```sh
kit build app.k -o app                  # self-contained executable
./app 20                                # runs main(20); no other files needed
kit build --image-only app.k -o app.kimg  # just the module image (for debugging)
kit run app.kimg 20                     # run an image with the normal CLI
kit compile --emit-kir app.k            # print the IR lowered from .k source
kit ir inspect app.kimg                 # inspect pools, metadata, and disassembly
```

## 1. The module image

A module image is a verified `kit::Module` serialized to bytes. The contract:

- `load(save(m)) == m` (`Module::operator==`, which compares everything, including the
  interned `Type`s) for every verified module. The unit tests check this for every example
  and test module, and that `save(load(save(m)))` gives identical bytes (save is
  deterministic).
- `load` bounds-checks every count, index and offset, checks counts against the bytes left
  *before* allocating, and links the result (`link_module` in [src/ir/link.cpp](../../src/ir/link.cpp)). A truncated or corrupt image
  yields an error (`corrupt image: ...`), never a crash or a huge allocation.
- `load` does not type-check the code, and running a module requires that. The verifier is
  written in Kit ([compiler/verify](../../compiler/verify)); `kit` runs it on image files it
  is given. The C++ loader alone is only for images that kit wrote and verified itself:
  the program in a built executable and the embedded `kit.kimg`. The checksum covers
  accidental damage to those.

### Layout

All integers are little-endian. The image starts with a 32-byte header:

| offset | type | field |
|---|---|---|
| 0 | `u8[8]` | magic `"KITIMG\0\0"` |
| 8 | `u32` | format version (`kFormatVersion`, currently 30) |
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
version N`), checksum, flags, section table bounds, section contents, link.

### Module parts

A separately compiled module (a library in a `.klib` bundle, docs/design/modules.md §4) is saved as a
**part**: header flag bit 0, same sections. Calls and implementation references carry an open
signature; classes, fields and globals still use names, so a part names declarations of other
parts without resolving their indices. `load` refuses a
part (`this image is a module part ...`) unless called with `LoadOptions::link = false`, which
skips linking and returns the part as is; the [linker](../../compiler/image/Linker.k) merges parts,
rejects a name defined twice and two different `entry` names, links and checks the modules
([ir.md](ir.md) "Modules and metadata"); and verifies the whole program.

### Sections

Notation: `str` is a `u32` index into the string table, `type` a `u32` index into the type
table, `n × {...}` a `u32` count followed by that many records, and `meta` a declaration's
metadata (version 22+): a `u8` with the visibility in bits 0–1 (public, internal, private),
the generated kind in bits 2–6 (the order of `GeneratedKind`) and, if bit 7 is set, followed
by `str owner, str provenance`.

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
| 23 | `struct<S>` | `str` struct name (version 19+); version 26+: `u32 n`, `n × type` arguments (*earlier* entries), as 16 |
| 24 | `byref<E>` | `type` element, an *earlier* entry (version 19+) |
| 25 | `ref<fn<(P...) -> !R>>`, a fallible function type | as 20 (version 27+) |

Bit 7 (`0x80`) of a ref tag (6, 16, 17, 18, 20, 25) or of tag 19 marks the type nullable (`ref?`,
`ref<Node?>`, `ref<String?>`, `ref<Array<E>?>`, `ref<fn<...>?>`, `T?`); without it the type is non-null. An array
element's and a type argument's nullability is part of its own (earlier) entry. The bit on any
other tag is corrupt. (Version 5 added tag 19 and the type arguments of tag 16.)

Loading turns entries back into interned types (`RefType::class_` / `string` / `array`), so
`ref<Node>` from an image is the same `Type` as `ref<Node>` parsed from text. Class names are
checked (identifier syntax, not reserved) before interning, so a corrupt image cannot put a
bogus entry into the process-wide `RefType` table.

**Modules (kind 8)** — `n × { str name, str version, u8 implicit, n × str dependency }`
(version 22+; names are unique and not empty).

**References (kind 9)** — `n × { str callee, str method, str sig }`, one entry per distinct
target of a call (version 22+; `method` is `""` for `call`; `sig` is the open parameter
signature). Call sites refer to an entry by index.

**Classes (kind 3)** — `n ×` class records (classes and interfaces, version 3+):

```
str  name
u8   flags                           (bit 0: is_interface, bit 1: is_abstract, bit 2: a box, version 25+,
                                      bit 3: immortal, version 30+)
str  parent                          ("" for none)
n × str                              super-interfaces (interfaces only)
n × { str name, type type, u8 flags, meta }           own fields (flags: bit 0 = readonly, bit 1 = inline array, version 29+;
                                                      other bits must be 0)
n × { str name, str impl, type ret, n × type param,
      n × { str name, u32 bound }, meta, u8 flags }
                                             declared virtual methods (impl "" = abstract); the second
                                             list is a generic method's own type parameters (version 24+),
                                             which the types here number after the class's. flags
                                             (version 27+): bit 0 = fallible, other bits must be 0
n × { str class, str name, str sig, str impl }          overrides (version 23+)
n × { str iface, n × type arg, n × { str name, str sig, str impl } }   interfaces and their entries
n × { str name, u32 bound }          type parameters (bound: a type index, or 0xFFFFFFFF for none)
n × type                             parent's type arguments
n × (n × type)                       type arguments per super-interface
meta
type boxed, str field                only for a box (flag bit 2): the value type it holds, and the field
u32 count, str init                  only for an immortal class (flag bit 3): the number of instances
                                     (1 to 65535) and their initializer ("" for none)
```

**Functions (kind 4)** — `n ×` function records:

```
str  name
type return type
u32  num_params                      (params are regs[0 .. num_params))
u8   flags                           (bit 0: is_extern; bit 1: fallible, version 27+; other bits must be 0)
u16  num_this_tparams                (leading type parameters bound by the receiver)
n × { str name, u32 bound }          type parameters (bound: a type index, or 0xFFFFFFFF for none)
n × type                             closure capture types (Function::captures; version 7+)
n × { str name, type type }          registers
n × str                              string literals (Function::strings)
str  native binding                  ("" = the name; only for an extern function)
meta
n × { u32 ref, n × u16 reg, n × type arg, error edge }   call table (Function::calls; ref: index into References)
n × { str class, str field, n × type arg }                  member table (Function::members; field "" for `new`)
n × str                              global table (Function::globals)
n × type                             is.type / cast targets (Function::type_ops)
n × i64                              64-bit constant pool (Function::consts; version 15+)
n × { u16 default, n × { i32 value, u16 target } }   switch tables (Function::switches; version 16+)
n × { u16 start, u16 end, str class, u16 handler, u16 reg }   exception handlers, innermost first:
                                     blocks [start, end) (Function::handlers; version 28+)
n × { str label, u32 n, u32 len, bytes }   blocks: n instructions in `len` bytes
```

The *error edge* of a call table entry (version 27+) is `u16 err_reg`, 0xFFFF for a call that
cannot fail; a `.try` call follows it with `u16 ok_block, u16 err_block`
([ir.md](ir.md#error-values)). `ret.err` and the `.try` opcodes need version 27, `throw` and
the handler table version 28 ([ir.md](ir.md#exceptions)).

**Globals (kind 5)** — `n × { str name, type type, str init, meta }` (`init`: the lazy initializer,
empty for none; version 9+), then `str entry` (Module::entry, the entry function; empty means
`main`; version 8+).

**Structs (kind 7)** — `n × { str name, u32 size, u32 align, str equals, str hash, n × { str name, type type, u32 offset, meta }, meta, tparams }`
(version 19+; the count is 0 for a module without structs; `tparams`, as for functions, version 26+). A generic
struct has size, alignment and offsets 0: the runtime lays out each instantiation. (Kind 6 is the
executable's `Code` section, §2.)

**Resources (kind 10)** — optional section skipped by loaders that do not need it (such as
`kitrt`'s `image::load`), holding named binary blobs sorted by `name` for deterministic
builds: `u32 count`, then `count` entries of `{ u32 nameLen, u8[nameLen] utf8Name, u32 dataLen, u8[dataLen] data }`.

An `instr` is a variable-length record of a compact stream (version 18,
[ir-v2.md](../design/ir-v2.md) D6), not a copy of `kit::Instr`:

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
imm`; New `dst, imm` (`const.obj` adds the instance index, an unsigned `varint`;
`const.entries` is a plain New); FieldLoad `dst, a, imm`; FieldStore `a, imm, c`; GlobalLoad `dst, imm`;
GlobalStore `a, imm`; RefStore `a, c`; TypeOp `dst, a, imm`; Effect `a`; ClosureCap `dst, a, imm`; ClosureCall
`dst, a, imm`. Version 15 moved 64-bit constants into `Function::consts`, and version 17 split the
opcode into a base `op` plus the `mod` TypeKind spelling. The loader rejects unknown opcodes,
invalid `(op, mod)` pairs, out-of-range register/block/side-table indices, varint overflows and
streams that do not end exactly after `n` instructions (and the runtime-internal opcodes,
`$eq.virt` and the like); everything else is left to the verifier.

The resolved indices (`CallInfo::callee_index`, `MemberRef::class_index` / `field_index`)
are not stored: `link()` recomputes them from the names after loading.

### Structured linking metadata

[Structured linking](../design/modules.md#structured-linking) L2 is in the format above: modules,
declaration metadata, native bindings and shared call references. Records are variable
length and names, including signatures, are string-pool indices; module identity is the
`[module]` prefix of a name. A referenced declaration's type arguments stay with each call
site. At final link, references are resolved to program indices, which are not stored.

Since version 23 (L3) classes store virtual declarations, overrides and interface entries,
not tables: `link()` assigns the slots when the image is loaded as a program
([ir.md](ir.md) "Trait (interface) dispatch"). Since stage 2E-2 the reader rejects a class with a non-empty
parent, overrides or `parent_args` as corrupt, and the opcodes `call.virt` / `call.virt.try` (below) as retired; the
sections keep their layout (the writer emits an empty parent and a zero override count) so images stay readable.

Version 24 added generic virtual methods' type parameters. Readers still accept version 23.

Version 27 added error values: the `fallible` flags of functions and virtual methods, type tag
25, the error edge of call table entries, and the opcodes `ret.err`, `call.try`, `call.virt.try`,
`call.iface.try` and `closure.call.try`. Older images load as before, with nothing fallible.

Version 28 added exceptions: the `throw` opcode and each function's handler table. Readers accept
version 23 and later, so the bootstrap seed does not have to be promoted for it.

Version 29 added inline array fields: bit 1 of a field's flag byte (which was the `readonly` byte) and the
opcodes `new.inline`, `field.array.len`, `field.array.load.*` and `field.array.store.*`
([ir.md](ir.md#inline-array-fields)). Readers still accept versions 23 to 28, so the bootstrap seed
does not have to be promoted for the format; a version 28 image with the bit set is corrupt.

Version 30 added immortal classes: bit 3 of a class's flags with its trailing count and initializer, and the
opcodes `const.obj` and `const.entries` ([ir.md](ir.md#immortal-classes)). Readers still accept versions 23
to 29 (the bootstrap seed need not be promoted); an older image with the bit or the opcodes is corrupt.

The precompiled `Code` section maps exact bodies to code blocks, which instantiations may share
([jit.md](jit.md#shared-generic-code)). Neither a slot number nor a body ID defines an overload.

## 2. Self-contained executables

`kit build <file.k|file.kimg> -o out` compiles/loads and verifies the input, precompiles its
reachable functions ([jit.md](jit.md), "Precompiled code"), serializes both (the code as the
optional `Code` section, kind 6, which `load` skips), and writes

```
[ kitrt (the runtime, embedded in kit) | zero padding to 4 KiB | module image | 40-byte footer ]
```

to a temporary file in the output directory (`.out.tmp.XXXXXX`), `chmod 0755`, `fsync`,
then renames it over `out`, so a failed build never leaves a half-written executable.
The ELF loader ignores bytes past the program headers, so the result runs like `kitrt`.
(`strip` would cut the appended data off; don't strip built executables.)

`kitrt` (`src/cli/kitrt.cpp`) is the VM, JIT, GC and image loader, without the compiler or the
verifier: it starts in the precompiled code and compiles anything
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
- **Sparse side tables for site metadata (planned, [ir-v2.md](../design/ir-v2.md) D4, P6).** Version 15
  removed per-instruction `site` and moved 64-bit constants into `Function::consts` (16-byte
  in-memory `Instr`); version 17 added the base opcode + `mod` byte, and version 18 replaced the
  fixed 15-byte record with a compact variable-length bytecode stream (orthogonal base opcode +
  modifier/prefix byte + LEB128 registers and immediates). The remaining step adds sparse source
  position tables and optional site metadata.
- **Visibility metadata and stripped release images.** Record `private`/`internal` visibility on
  declarations so `.klib` dependents can type-check directly from `module.kimg` without bundling
  sources ([modules.md](../design/modules.md) §4), and strip register/block debug names from release
  executables once source-position tables handle stack traces.
- **Extra sections** for an embedded PGO profile (`--pgo`) and, later, AOT code. These are
  the kind of additions the section table and "skip unknown kinds" rule are there for.
