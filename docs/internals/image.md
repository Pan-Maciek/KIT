# kit module images and self-contained executables

The prototype uses **format version 34** for every image and executable footer.
Both readers reject any other version. Version 1 is reserved for the stable language.
When the layout changes, rebuild images and regenerate the bootstrap seed. Version 32
added source positions to function records, version 33 added constrained integer widths,
and version 34 adds packed struct metadata.
Module versions in the Modules section are independent of this format number.

[The compiler](../../compiler/image) writes and reads images. The native runtime
loads them through [image.cpp](../../src/image/image.cpp) and reads executable
footers through [exe.cpp](../../src/image/exe.cpp).

```sh
kit build app.kit -o app                  # self-contained executable
./app 20                                # runs main(20); no other files needed
kit build --image-only app.kit -o app.kimg  # just the module image (for debugging)
kit run app.kimg 20                     # run an image with the normal CLI
kit compile --emit-kir app.kit            # print the IR lowered from .kit source
kit ir inspect app.kimg                 # inspect pools, metadata, and disassembly
kit ir inspect --effects app.kimg main  # verify and show possible effects of main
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
| 8 | `u32` | format version (`kFormatVersion`, currently 34) |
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
up by kind, so their order does not matter. Each required kind must appear exactly once;
**unknown kinds are skipped**.

Load order of checks: size, magic (`not a kit image`), version (`unsupported image format
version N`), checksum, flags, section table bounds, section contents, link.

### Module parts

A separately compiled module (a library in a `.klib` bundle, docs/design/modules.md §4) is saved as a
**part**: header flag bit 0, same sections. Calls and implementation references carry an open
signature; classes, fields and globals still use names, so a part names declarations of other
parts without resolving their indices. `load` refuses a
part (`this image is a module part ...`) unless called with `LoadOptions::link = false`, which
skips linking and returns the part as is; the [linker](../../compiler/image/Linker.kit) merges parts,
rejects a name defined twice and two different `entry` names, links and checks the modules
([ir.md](ir.md) "Modules and metadata"); and verifies the whole program.

### Sections

Notation: `str` is a `u32` index into the string table, `type` a `u32` index into the type
table, `n × {...}` a `u32` count followed by that many records, and `meta` a declaration's
metadata: a `u8` with the visibility in bits 0–1 (public, internal, private),
the generated kind in bits 2–6 (the order of `GeneratedKind`) and, if bit 7 is set, followed
by `str owner, str provenance`.

**Strings (kind 1)** — `n × { u32 length, bytes }`. Every name (classes, fields,
functions, registers, labels, callees) and every string literal, deduplicated. Bytes are
stored as is (string literals are checked for UTF-8 by the verifier).

**Types (kind 2)** — `n × { u8 tag, payload }`, one entry per distinct `Type` used:

| tag | type | payload |
|---|---|---|
| 0–6 | `void i32 i64 f64 bool u8 ref` (the `TypeKind` value; 6 = untyped `ref`) | — |
| 8–13 | `i8 i16 u16 u32 u64 char` (the `TypeKind` value) | — |
| 16 | `ref<Class>`, `ref<Class<args>>` | `str` class name, `n × type` type arguments (each an *earlier* entry) |
| 17 | `ref<String>` | — |
| 18 | `ref<Array<E>>` | `type` element, which must be an *earlier* entry (so no cycles) |
| 21 | `ref<ImmutableArray<E>>` | as 18 |
| 22 | `ref<ReadOnlyArray<E>>` | as 18 |
| 19 | type parameter `T` | `str` name, `u32` index into the enclosing type-parameter list |
| 20 | `ref<fn<(P...) -> R>>` | `type` return type, `n × type` parameter types (all *earlier* entries) |
| 23 | `struct<S>` | `str` struct name, `u32 n`, `n × type` arguments (*earlier* entries), as 16 |
| 24 | `byref<E>` | `type` element, an *earlier* entry |
| 25 | `ref<fn<(P...) -> !R>>`, a fallible function type | as 20 |
| 26 | `iN` / `uN`, a constrained integer ([IR](ir.md#constrained-integers)) | `u8 width` (1..63, not 8, 16 or 32), `u8 signed` (0 or 1) |

Bit 7 (`0x80`) of a ref tag (6, 16, 17, 18, 20, 25) or of tag 19 marks the type nullable (`ref?`,
`ref<Node?>`, `ref<String?>`, `ref<Array<E>?>`, `ref<fn<...>?>`, `T?`); without it the type is non-null.
On tag 26 the bit makes the optional `iN?` / `uN?`. An array
element's and a type argument's nullability is part of its own (earlier) entry. The bit on any
other tag is corrupt.

A tag 26 entry, or a function type naming one, cannot be a type argument or an array element.
The native loader decodes it as its storage integer (`i8`..`u64`) with the logical width kept
on the `Type`, which layout and code generation ignore and type identity and signatures use.

Loading turns entries back into interned types (`RefType::class_` / `string` / `array`), so
`ref<Node>` from an image is the same `Type` as `ref<Node>` parsed from text. Class names are
checked (identifier syntax, not reserved) before interning, so a corrupt image cannot put a
bogus entry into the process-wide `RefType` table.

**Modules (kind 8)** — `n × { str name, str version, u8 implicit, n × str dependency }`
(names are unique and not empty).

**References (kind 9)** — `n × { str callee, str method, str sig }`, one entry per distinct
target of a call (`method` is `""` for `call`; `sig` is the open parameter
signature). Call sites refer to an entry by index.

**Classes (kind 3)** — `n ×` class records (classes and interfaces):

```
str  name
u8   flags                           (bit 0: is_interface, bit 1: is_abstract, bit 2: a box,
                                      bit 3: immortal)
str  parent                          ("" for none)
n × str                              super-interfaces (interfaces only)
n × { str name, type type, u8 flags, meta }           own fields (flags: bit 0 = readonly, bit 1 = inline array;
                                                      other bits must be 0)
n × { str name, str impl, type ret, n × type param,
      n × { str name, u32 bound }, meta, u8 flags }
                                             declared virtual methods (impl "" = abstract); the second
                                             list is a generic method's own type parameters,
                                             which the types here number after the class's. flags: bit 0 = fallible, other bits must be 0
n × { str class, str name, str sig, str impl }          overrides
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
u8   flags                           (mask 5: 0 body, 1 native, 4 C, 5 intrinsic; bit 1: fallible; other bits zero)
u16  num_this_tparams                (leading type parameters bound by the receiver)
n × { str name, u32 bound }          type parameters (bound: a type index, or 0xFFFFFFFF for none)
n × type                             closure capture types (Function::captures)
n × { str name, type type }          registers
n × str                              string literals (Function::strings)
str  extern binding name             (empty for bodies and implicit native bindings)
meta
n × { u32 ref, n × u16 reg, n × type arg, error edge }   call table (Function::calls; ref: index into References)
n × { str class, str field, n × type arg }                  member table (Function::members; field "" for `new`)
n × str                              global table (Function::globals)
n × type                             is.type / cast targets (Function::type_ops)
n × i64                              64-bit constant pool (Function::consts)
n × { u16 default, n × { i32 value, u16 target } }   switch tables (Function::switches)
n × { u16 start, u16 end, str class, u16 handler, u16 reg }   exception handlers, innermost first:
                                     blocks [start, end) (Function::handlers)
n × { str label, u32 n, u32 len, bytes }   blocks: n instructions in `len` bytes
n × str                              source files (Function::sources), at most 65536
u32  len, bytes                      source position table: the blocks' marks
```

The *source position table* ([ir.md](ir.md#source-positions)) is a stream of marks in instruction
order. Instructions are numbered through the function's blocks. Each mark is:

```
uvarint  step * 2 + changed     step: instructions since the previous mark (the first: since 0)
uvarint  file                   only when `changed`: index into the source files
svarint  line delta             against the previous mark (the first: against 0); line 0: no position
uvarint  column
```

The file before the first mark is 0. Only the first mark may have a step of 0; a mark's block and
index follow from its instruction number, so a block's marks are exactly those in its range. The
loader rejects a mark past the last instruction, a file, line or column out of range, and marks
out of order.

The *error edge* of a call table entry is `u16 err_reg`, 0xFFFF for a call that
cannot fail; a `.try` call follows it with `u16 ok_block, u16 err_block`
([ir.md](ir.md#error-values)). See also [exception handlers](ir.md#exceptions).

**Globals (kind 5)** — `n × { str name, type type, str init, meta }` (`init`: the lazy initializer,
empty for none), then `str entry` (Module::entry, the entry function; empty means
`main`).

**Structs (kind 7)** — `n × { str name, u32 size, u32 align, str equals, str hash, n × { str name, type type, u32 offset, meta }, meta, tparams, packed }`
(the count is 0 for a module without structs; `tparams`, as for functions). A generic
struct has size, alignment and offsets 0: the runtime lays out each instantiation. (Kind 6 is the
executable's `Code` section, §2.)

The `packed` tail starts with `u8 flags`: 0 for an ordinary struct, 1 for a
little-endian packed struct and 3 for a big-endian packed struct. A packed
struct has `u16 backingBits` (0 for inferred), followed by
`n × { str name, u32 typeIdx, u32 bitOffset, u16 bitWidth, u8 writable }`.
`n` is a nonzero `u32` count. `writable` is 0 for `val` or 1 for `var`.
Endianness describes the packed value's bits. Image integers are always encoded
little endian. The Kit verifier and native loader validate the byte fields,
logical field types and widths, storage extent, and overlay mutability.

**Resources (kind 10)** — optional section skipped by loaders that do not need it (such as
`kitrt`'s `image::load`), holding named binary blobs sorted by `name` for deterministic
builds: `u32 count`, then `count` entries of `{ u32 nameLen, u8[nameLen] utf8Name, u32 dataLen, u8[dataLen] data }`.

**Effects (kind 11)** — optional in a linked program, forbidden in a module part.
One `u8` per function in function-table order, with no count or padding inside the section.
Bits 0–5 indicate possible writes, mutable reads, identity-visible allocations, external
interactions, traps and divergence. Bits 6–7 must be zero. The Kit reader checks the
section length. After verifying the IR, the [verifier](../../compiler/verify/VerifyModule.kit)
recomputes every byte. It rejects missing effect bits and nonzero reserved bits.
Older producers can conservatively set extra known bits. Inspection and fresh
emission use the recomputed masks. An absent section conveys no guarantees.
Linking and executable pruning discard the old table and recompute it before emission.
The native loader skips this extension.

An `instr` is a variable-length record of a compact stream (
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
`dst, a, imm`. The loader rejects unknown opcodes,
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

Interfaces store virtual declarations. Classes store interface entries.
The linker assigns slots when it loads a program (see [trait dispatch](ir.md)).
The parent name, parent arguments and overrides must be empty. The reader
rejects the retired `call.virt` and `call.virt.try` opcodes.

The precompiled `Code` section maps exact bodies to code blocks, which instantiations may share
([jit.md](jit.md#shared-generic-code)). Neither a slot number nor a body ID defines an overload.

## 2. Self-contained executables

`kit build <file.kit|file.kimg> -o out` compiles/loads and verifies the input, precompiles its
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

The current format is a plain serialization: loading copies everything into `std::vector`s and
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
- **Sparse side tables for site metadata (planned, [ir-v2.md](../design/ir-v2.md) D4).** Optional
  site metadata, beside the source position tables each function already has.
- **Visibility metadata and stripped release images.** Record `private`/`internal` visibility on
  declarations so `.klib` dependents can type-check directly from `module.kimg` without bundling
  sources ([modules.md](../design/modules.md) §4), and strip register/block debug names from release
  executables (stack traces no longer need the block names).
- **Extra sections** for an embedded PGO profile (`--pgo`) and, later, AOT code. These are
  the kind of additions the section table and "skip unknown kinds" rule are there for.
