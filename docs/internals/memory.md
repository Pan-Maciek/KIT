# kit memory model and object layout

Status: **partly implemented (GC v2)**. Sections marked **[implemented]** describe what
the code does today; everything else is still the design draft. This document fixes the
shapes the heap, the GC and the IR share, so the VM, the JIT and the GC can be
built against one plan.

## Implementation status

| area | status | code |
|---|---|---|
| object header (§2) | implemented: 8 bytes, `u32 mt_off` and `u32 flags` (there is no identity hash) | `src/runtime/object.h` |
| class instances (§2) | implemented for fields of primitive / ref / struct type, with inheritance (parent-prefix field layout) | `src/runtime/layout.cpp` |
| arrays (§2) | implemented for `i32 i64 f64 bool i8 u8 i16 u16 u32 u64 char`, struct and ref elements | `object.h`, `heap.cpp` |
| `String` (§2) | implemented as an SDK class (`std/kit/core/String.kit`) with a `private inline val` byte array: one object, bytes at `+12`, no trailing NUL, 0 ref slots; literals live in the image area | `std/kit/core/String.kit`, `object.h`, `heap.cpp` |
| [NativeBuffer](../design/c-interop.md#owned-buffers-stage-2a-implemented) | implemented: hidden weak allocation table index, no managed fields; native bytes charged to the heap | `src/runtime/heap.cpp`, `scavenge.cpp`, `mark_compact.cpp` |
| `ImmutableArray<T>`, `ReadOnlyArray<T>` (§2) | implemented as array types, not structs | `src/ir/type.*`, `layout.cpp` |
| structs and byrefs (§1–3) | implemented for structs (sequential and explicit layouts, reference fields, nested structs, generic structs, nullable structs `Point?`), inline in frames, fields and arrays, structs as type arguments and closure captures, in-place byte views, `ValueLayout` descriptors and verified box links ([ir.md](ir.md) "Structs and byrefs"); no struct interfaces, `readonly struct`, `ref struct` or `ref` parameters yet | `src/runtime/layout.cpp`, `src/jit/cpu/x64/wide.cpp` |
| `StringView`, spans (§1–3, §6) | not implemented | |
| MethodTable (§4) | implemented: plain data in a per-`TypeTable` arena; kind, element kind, sizes, element MT, `GcRun` list, `parent` (closures and arrays only), `itables` (`itables_fast`), `dispatch_ids`, generic `type_args`, name | `object.h`, `layout.h` |
| GC (§5) | generational, parallel, stop-the-world: copying young collection, card-marking store barrier, mark-compact full collection; stress mode, verifier, poisoning | `src/runtime/` |
| statics | implemented: module globals (`Module::globals`), static GC root blocks, `__kit_init` | `src/runtime/heap.*`, `src/vm/vm.*` |

Deviations from the draft, decided while implementing:

- **Layout is computed at load time**, not at build time: the module image (version 1,
  [image.md](image.md)) stores only the IR; pre-baked layouts are future work.
  `TypeTable` (`src/runtime/layout.h`) builds one MethodTable per class, for `String`, and
  for every array type the module mentions (register, return and field types). Instantiations
  of generic classes (`Box<i32>`, `Box<String>`, `Box<String?>`) get their own MethodTable and layout, created
  on first use (ir.md "Generics"). The outer nullable bit of a reference does not get a table of its own.
- **The "image heap" is a stand-in:** a non-moving, never-scanned chunk list owned by the
  `Heap` (`alloc_image_string`), filled when the VM loads a module. Image objects
  have no header bit of their own: they are recognised by address.
- **Immortal instances** (`class C immortal N`, [objects.md](../design/objects.md) §4) are made when the VM loads
  the module, `align8(size)` apart, with headers like any object: in the image area if the class has no ref field,
  else in a second non-moving area of the `Heap` (`alloc_immortal_instances`) whose ref slots the VM registers with
  the `RootRegistry`, one block per class, as for globals. So a ref field of an immortal object needs no card: the
  store barrier's range test skips it and every collection scans it. `ImmutableArray<C>` of the entries is an image
  array (`alloc_image_array`), made on first use; it only names immortal objects.
- **Recognising non-heap pointers:** the GC only evacuates pointers that fall into the
  from-space; anything else (null, image objects, objects already copied) is left alone.
  This replaces the draft's "pointer in the image range" test and costs two compares.
- **Typed refs in the IR are nominal and exact** (`ref<Node>`, `ref<Array<i32>>`, `ref<String>`;
  see [ir.md](ir.md)): no implicit conversions yet, `const.null` fits any ref type.
- **`array.new.T` takes the array type from its destination register** (`%a: ref<Array<Node>>`),
  not from the mnemonic; `T` is the storage kind (`i32 i64 f64 bool u8 ref`).

The overall model is copied from C# / the CLR and simplified where a toy VM can get
away with it. Where kit differs, the difference is called out.

All sizes assume x86-64: 8-byte pointers, little-endian, 8-byte object alignment.

## 1. Kinds of values

| kind | examples | where it lives | copied by | GC sees |
|---|---|---|---|---|
| primitive | `Int` (`i32`), `Long`, `Double`, `Boolean`, `Byte` and the other sized integers | registers, fields, array elements | value | nothing |
| reference | class instances, `Array<T>`, `ImmutableArray<T>`, `String`, boxed structs | the heap; the variable holds a pointer | pointer | the pointer |
| struct (value type) | `struct Point`, `StringView`, `Nullable<T>` | inline: registers, fields, array elements | value (all fields) | the ref fields inside it |
| ref struct | `Span<T>`, `ReadOnlySpan<T>` | **registers / stack only** | value | the base ref inside it |
| byref (IR v2) | `ref` to an array element or field | registers / stack only | value | the base ref inside it |

### Structs (C# design)

```kotlin
struct Point(var x: Int, var y: Int)
readonly struct Rgb(val r: Byte, val g: Byte, val b: Byte)
```

- **Copy semantics.** Assignment, argument passing and return copy all fields.
- **No inheritance.** A struct is implicitly final. It can implement interfaces.
- **Default value is all zeros.** `Array<Point>(n)` gives `n` zeroed points and no
  constructor runs, exactly as in C#.
- **Stored inline (flat)** in locals, class fields, other structs and array elements.
  `Array<Point>` is one header followed by `x,y,x,y,...`.
- **Boxing.** Converting a struct to `Any` or to an interface allocates a heap copy
  (a *boxed struct*) whose method table is the struct's method table. Unboxing copies
  back out.
- **Nullable ([D7](../design/ir-v2.md#d7-prefix-types-and-nullability)).** `T?` lowers to `opt $T`.
  Flatten during substitution, then use a single pointer (`0` = null) for references
  or an inline presence flag and payload for primitives and structs (never boxed).
- **Mutation in place.** `pts[i].x = 5` writes into the array element through a
  byref (see §6). Without byrefs, `pts[i]` would be a copy and the write would be lost.
  This is the well-known C# mutable-struct pitfall. `readonly struct` avoids it.
- **Generics (reified, see [design.md](../design/design.md) §3).** Generic code over a struct `T`
  never boxes it. The VM runs quickened per-instantiation bodies over any layout, using a
  per-instantiation frame layout, and the JIT compiles/specializes hot instantiations to the flat
  fast path.

### Ref structs

`Span<T>` and `ReadOnlySpan<T>` are `ref struct`s, as in C#. The type checker
rejects any use that could move them to the heap:

- a field of a class or of a normal struct
- capture by a lambda or a `spawn { }` block
- boxing, or conversion to `Any` or an interface
- use as a generic type argument
- elements of an array

Ref structs can be locals, parameters, return values, and fields of other ref structs.

### No implicit conversions

`Array<T>` → `Span<T>` → `ReadOnlySpan<T>`, and `ImmutableArray<T>` → `ReadOnlySpan<T>`
are explicit calls (`a.asSpan()`, `s.asReadOnly()`, `ia.asSpan()`).

## 2. Heap object layout

**[implemented]** for class instances (boxed structs included: a box is a class instance with the struct as its field), arrays and `String`.

Every heap object starts with an 8-byte header:

```
offset  size  field
+0      4     u32 mt_off           type of the object: MethodTable = mt_base + mt_off
+4      4     u32 flags            GC age (bits 8-11); the other bits are spare
+8      ...   payload
```

The two fields are read and written together as one `u64 header_word`. Objects are 8-byte
aligned, sized in multiples of 8 and at least 8 bytes (an instance of a class without fields
is the header alone).

- **`mt_base`** is the start of the `TypeTable`'s metadata arena (§4). `Heap` and the JIT's
  `JitContext` carry it, and `mt_off` is meaningless without it. Code that only asks "is this
  exactly class C" (leaf-class `is.type` / `cast`, tier 3 receiver guards) compares `mt_off`
  with a constant and never decodes; `new`, `array.new`, `closure.new` and `array.freeze`
  just store it.
- **Forwarding.** The copying GC overwrites the whole header word with `new_address | 1`.
  `mt_off` is 8-byte aligned, so bit 0 tells a forwarded object from a live one.
- **Fillers.** The gaps GC allocation buffers leave behind hold `mt_off` values no table has:
  8 for a one-word filler, 16 for a longer one, whose byte size is the `u64` at `+8`. 0 is
  never a header, and tables start at offset 24.
- **Differences from the CLR.** C# keeps a sync-block index in front of the `mt` pointer.
  kit has no monitors, because green threads will use channels instead of `lock`, so the
  header holds only the type and the GC flags.

### Class instances

```
+0   header (8)
+8   fields
```

Field layout is computed at build time (closed world, so it is baked into the module image;
**today: at load time**, see the status table):

1. **Reference fields first**, contiguous. A class's ref fields then form one run, so the
   GC descriptor is usually a single `(offset, count)` pair. Classes are final and have no
   parent, so only trait fields (the uniform-offset prefix) come first.
2. Then struct fields that contain refs, then the other fields, ordered by alignment
   (8, 4, 2, 1) to minimize padding.

**[implemented]** without inheritance and structs: ref fields first in declaration order
(one `GcRun`), then 8-, 4- and 1-byte fields (`bool` and `u8` are 1 byte), each group in
declaration order; the instance size is rounded up to 8. Example: `{a: u8, b: i64,
c: ref<X>, d: i32}` gives `c`@8, `b`@16, `d`@24, `a`@28, size 32.

**[implemented]** A class may end in an **inline array** (`private inline val`, [inline-fields.md](../design/inline-fields.md)),
an `Array` or `ImmutableArray` of a primitive whose elements live in the object. The array is not a slot: the
fixed fields are laid out as above (ending at `end`), then `+align4(end)` a `u32` element count (`inline_len_off`)
and, from `data_off = align(inline_len_off + 4, element size)`, the elements. The MethodTable has
`base_size = data_off` and `component_size` = the element size, like an array's header part, and every kind
of object is sized by one rule, `align8(base_size + component_size * count)` (`object_size`). A class with
an inline array is final, and its parent has none, so no field offset of a subclass depends on the count.

### Arrays: `Array<T>`

```
+0   header (8)
+8   u32 length
+12  u32 (padding)
+16  elements, length × element_size, each element aligned to its own alignment
```

- The method table of an array type stores its element type once: the element size, the
  element method table, and whether elements are primitives, refs or structs.
- **Element kinds:**
  - primitive (`Array<Int>`): raw values with no refs, so the GC never scans the payload
  - reference (`Array<Foo>`): 8-byte pointers, each one a root
  - struct (`Array<Point>`): flat elements. If the struct contains refs, the GC walks
    `length ×` the element's ref offsets
- **Arrays are invariant** (like Kotlin, unlike C# and Java). `Array<String>` is not an
  `Array<Any>`, so stores need no covariance check.
- The length is fixed. Growth belongs to the collections API (`List<T>` and friends).

### `ImmutableArray<T>` and `ReadOnlyArray<T>`

Both are array types, not wrappers (unlike C#'s `ImmutableArray<T>` struct):

```
ReadOnlyArray<T>        read-only view: no object has this type
 ├─ Array<T>
 └─ ImmutableArray<T>
```

- All three have the array layout above, so reading is the same code for each,
  and passing an array as a `ReadOnlyArray<T>` costs nothing.
- `Array<T>` and `ImmutableArray<T>` objects have different MethodTables, so
  no cast makes an immutable array writable. The read-only view is the
  `parent` of both, which is what `is ReadOnlyArray<T>` follows.
- `unsafeFreeze()` (IR `array.freeze`) turns an `Array<T>` into an
  `ImmutableArray<T>` by rewriting the header's `mt_off` (the flags stay). Nothing
  checks that the old reference is no longer used to write. Both MethodTables
  describe the same size and references, so the GC does not care.
- The runtime does not exploit immutability yet: the baseline JIT does no load
  elimination or constant folding.

### `String`

`String` is a regular final class defined in the SDK (`std/kit/core/String.kit`) whose bytes are a
`private inline val` array stored in the object itself
([inline-fields.md](../design/inline-fields.md)): one heap object, no separate byte array:

```
+0   header (8), type = String (ObjectKind::Class, component_size = 1, ref_runs = {})
+8   u32 byteLength        (MethodTable::inline_len_off)
+12  u8  bytes[byteLength] (MethodTable::base_size = 12), no trailing NUL; the object is padded to 8
```

(`StringObject` in `object.h`; a module without `class String` gets this same layout from `TypeTable`, and
the verifier accepts no other.)

- **No special GC kind:** `String` is an ordinary class with a dynamic tail. It has no reference
  slots, so the GC never scans it, and a literal or a string is a single allocation (24 bytes for
  1–8 bytes of text, 16 for the empty string). String literals live in the non-moving image heap.
- **Immutable and always valid UTF-8**, checked whenever a string is created from bytes
  (`stringFromBytes`).
- **No trailing NUL.** Natives copy the bytes (`string_view`) when they need a C string; with a
  moving collector a heap address cannot be handed to a blocking C call anyway.
- **`String` owns its own byte storage.** `substring()` copies into a new `String`, so a
  small substring never keeps a large parent alive.
- **Indexing is by byte offset (`byteAt`)**, and `Char` is a 32-bit Unicode scalar value.

### `StringView`

A normal (non-ref) struct, 16 bytes:

```kotlin
struct StringView(val str: String, val offset: Int, val length: Int)   // byte offsets
```

- Slicing doesn't allocate. Bounds are checked to fall on code point boundaries.
- Strings are immutable, so a `StringView` is a truly immutable view. That makes it safe
  to store in fields (unlike `Span`). Storing one does keep the whole parent `String` alive.
- `toString()` copies the viewed bytes into a new `String`.

### Boxed structs

```
+0   header (8), type = the struct's method table
+8   the struct's fields, in the struct's own field layout
```

## 3. Spans

Spans are **pure `.kit` stdlib `ref struct`s** built on `byref<T>` (no `span.*` IR opcodes, as in
.NET/CIL):

```kotlin
readonly ref struct Span<T>(val data: byref<T>, val length: Int)
readonly ref struct ReadOnlySpan<T>(val data: byref<T>, val length: Int)
```

Because `byref<T>` is `(base: ref?, offset: Long)` (see §6), a `Span<T>` has the exact 3-slot
representation `(base, offset, length)`:

- **`base`** is the object that owns the memory (an array or a `String`), and is the only
  thing the GC sees. A span never holds an interior pointer, so the moving GC needs no
  interior-pointer support.
- **`offset`** is a byte offset from the start of `base`, header included, so `ref.add data, i`
  advances `offset` by `i * size(T)` while keeping `base` unchanged. The same formula works for
  arrays and strings.
- **Native memory (C interop).** If `base` is `null` (via `ref.from_addr`), `offset` is an absolute
  address, so `Span<Byte>` can cover a native buffer.
- **`length`** is counted in elements.
- **`ReadOnlySpan` has the same layout.** Read-only is enforced only by the type system.
- **JIT freedom.** A span never reaches the heap, so the JIT may cache `base + offset` as a
  raw pointer *between safepoints*. At a safepoint only `base` and `offset` are
  authoritative.

## 4. Method tables (type metadata)

**[implemented]**: see `struct MethodTable` in `src/runtime/object.h` and `TypeTable` in
`src/runtime/layout.h`.

**Arena.** A `TypeTable` bump-allocates its MethodTables, and everything they name (ref
runs, interface entries, dispatch caches, type arguments, field offsets, name), from
one reservation of 256 MiB of address space, committed by the OS as it is touched. So
addresses are stable for the table's life, an object's type fits in the 32-bit `mt_off`, and
instantiations made at run time go after the ones made at load time. A MethodTable is plain
data, with nothing to destroy. Running out of arena space aborts the process.

**Offsets.** Tables name arena data as objects name tables: by 32-bit byte offset from
`mt_base` (`0` = null / empty), never by address. `parent_off`, `element_off`,
`dispatch_ids_off` and the interface offsets are single offsets; arrays are `MetaSpan<T>`
(`u32 off`, `u32 count`). C++ reads them through helpers that take `mt_base`: `parent()`,
`element()`, `name_view()`, `MetaSpan::span()`. The one raw pointer in a
table is `gvm_ids`: the table of generic virtual methods grows after creation, so it lives
beside the arena in the `TypeTable`.

The fields JIT code reads come first, in the first 40 bytes:

```
+0   u32 parent_off          closures: the fn<...> table; arrays: ReadOnlyArray; 0 = none (classes never have a parent)
+4   u32 (unused)
+8   u32 itables_fast.off    { u32 iface_off, u32 body_ids_off }[count]
+12  u32 itables_fast.count
+16  u32 gvm_count
+20  u32 mt_off
+24  const u32* gvm_ids
+32  u32 dispatch_ids_off    u32[num_dispatch_colors]: cached body id per interface slot color (CallInfo::color), 0 = none
```

The rest of this section is the design draft, where all tables are built at build time and
live in the module image (the offset encoding carries over: an `mmap`ed metadata section
would sit at `mt_base`).

```
struct MethodTable {
  u32 flags;              // kind: class / struct / array / string; has_refs; is_value_type; ...
  u32 base_size;          // instance size incl. header (class), header size (array/string)
  u32 component_size;     // array element size, 0 otherwise
  const MethodTable* parent;      // closures and arrays only
  const MethodTable* element;    // arrays: element type
  const GcDesc* refs;            // offsets of ref slots in the payload (see §5)
  const InterfaceMap* ifaces;    // implemented interfaces -> their method slots
  const char* name;
};
```

- **There are no class vtables** (removed in stage 2E-2): classes are final, and every dynamic call is a
  trait call. Method entry points are per-method stubs: they first point at "compile this method", and
  when the method moves up a tier the runtime patches the entry to the JIT-compiled code, like the CLR's
  precode fixups. Direct calls use the same per-method entry.
- **Trait dispatch:** implemented as selector coloring (`dispatch_ids_off`, one indexed load); the design draft's
  first scheme looked the interface up in `ifaces` and then indexed its slot block, which `itables_fast` still
  does for uncolored interfaces. PGO-driven inline caches are a later step.

## 5. GC v2: generational, parallel, stop-the-world

**[implemented]** in `src/runtime/`: `heap.{h,cpp}` (spaces, allocation, roots, policy,
verifier), `scavenge.cpp` (young collection), `mark_compact.cpp` (full collection),
`gc.h` / `gc_workers.cpp` (worker threads, work lists). It is shaped like the JVM's
Parallel GC: Parallel Scavenge for the young generation, Parallel Old for the whole heap.
It is precise and moving, as decided. The long-term target is still the ZGC-style collector of
[design.md](../design/design.md) §4.
Compressed references are proposed ([compressed-refs.md](../design/compressed-refs.md)): they
would limit the heap to 32 GiB and conflict with that collector's colored 64-bit refs.

- **When it runs:** only at an allocation. With one mutator thread that is the only safepoint
  needed; the poll at calls and loop back-edges comes with green-thread preemption. All
  mutator code is stopped while GC workers run.
- **Roots:** every frame of every registered Task (the ref slots named by the function's
  `RefMap`), static root blocks, and C++ `Handle`s (`HandleScope` + `Handle<T>`; a raw
  `Object*` is only valid until the next allocation).
- **Scanning:** the MethodTable's `GcRun`s; all elements of a ref array; nothing for others.
- **The image heap** (literals) is outside the GC heap, never moved or scanned. Image objects
  never point into it.

### Spaces

One virtual reservation, committed by the OS as it is touched:
`[ old generation | survivor 0 | survivor 1 | eden ]`.

- **Allocation** bumps a pointer in eden (inline in compiled code). An object larger than half
  of eden (and than 2 KiB) is allocated directly in the old generation.
- **Sizes.** `HeapOptions::initial_size` (default 4 MiB, `--heap-size`) is the initial young
  generation, split 8:1:1 into eden and survivors. It grows to half the size of the old
  generation, up to 64 MiB (or the initial size, if larger) and never beyond a third of the
  heap. `max_size` (default 1 GiB, `--max-heap`) limits young and old together; when a full
  collection leaves too much live data, allocation returns null and the VM reports
  `out of memory` with a kit stack trace.

### Young collection (scavenge)

Copies what is live in eden and the occupied survivor space into the other survivor space.
An object that has survived 7 collections is **promoted** to the old generation; the threshold
drops when survivors would fill more than half their space, and a full survivor space promotes
too. Workers copy into private allocation buffers, claim an object by a CAS of its forwarding
address into the header word (`new | 1`), and balance the scanning through a shared work
list (large arrays are split). The age is in the header's flags (bits 8-11).

**Remembered set: a card table** over the old generation, one byte per 512 bytes. The store
barrier (`Heap::store_ref`, and the same inline sequence in JIT code) marks the card of every
slot it writes in the old generation. A scavenge treats the marked cards as roots, scanning only
the slots inside them, and re-marks those that still point at young objects. A table of
object starts per card makes the old generation walkable from any card.

### Full collection (mark-compact)

Runs when the old generation passes its trigger (twice the live size after the last full
collection, and at least 16 times the initial young generation), or when a scavenge could not be sure to stay within the limit.

1. **Mark** the whole heap in parallel into two side bitmaps: object starts and live words.
2. **New addresses** from the live-word bitmap: an object goes after all live words before it.
3. **Adjust** every ref, in parallel.
4. **Compact:** slide the objects, in address order, to the start of the old generation. This
   step is single-threaded (the one place it is simpler than Parallel Old).

Afterwards the young generation is empty and the old one has no gaps.

### Threads, debugging, statistics

- **Threads:** one per hardware thread up to 4 (`HeapOptions::threads`, `KIT_GC_THREADS`;
  1 makes it a serial collector), started at the first collection that needs them. Collections of less than 512 KiB run on the
  allocating thread alone.
- **Stress mode** (`HeapOptions::stress`, `kit run --gc-stress`, `KIT_GC_STRESS=1`, which applies
  to every heap; CTest runs the unit tests and examples both ways): every allocation collects,
  every 8th time fully.
- **Verification** (`HeapOptions::verify`, `KIT_GC_VERIFY=1`, always on under stress): before
  each collection, every ref must point at an object and every old-to-young slot must be on a
  marked card. A missed store barrier aborts here instead of corrupting the heap later.
- **Poisoning** (debug and sanitizer builds, `HeapOptions::poison`): evacuated memory is filled
  with `0xDB` and, under ASan, marked unaddressable. Eden alternates between two areas so it
  stays poisoned until the next collection.
- **Statistics:** `Heap::stats()`; `kit run --gc-stats` prints them to stderr.
- **Log:** `KIT_LOG=gc` or `kit run --log gc` (`HeapOptions::log`, `runtime/log.h`) prints one line per
  collection to stderr, JVM-style: `[0.076s][gc] Pause Young: 3.2M->3.2M (heap 68.0M), promoted 2.8M,
  survivors 409K, 3.102 ms` (used before->after, sizing, bytes promoted, pause); `Pause Full` shows the
  old generation instead.

## 6. Registers, structs and the IR

**Packed struct locals (updated 2026-12-12).** Scalar registers hold 64-bit slots today. Struct and
ref-struct locals in baseline T0 use the **same packed byte layout** as heap fields and array
elements (aligned to 8 bytes in the frame so ref fields inside them sit at 8-byte-aligned slots):

- Because locals, fields, and array elements share one layout, a `byref<Point>` works identically
  whether it came from `ref.local`, `ref.field`, or `ref.elem` — no layout mismatch and no 8x blowup
  for structs of narrow fields.
- T2's SSA pass performs **scalar replacement (SROA)** on non-address-taken structs so hot structs
  and `Span<T>` live purely in CPU registers.
- **GC root maps remain per-slot** (at 8-byte slot granularity): the per-instantiation bitmap marks
  every ref slot in the frame, including ref fields inside struct locals and the `base` slot of a
  `byref<T>` / `Span<T>`.

**Byrefs (IR v2, CIL model).** A `byref<T>` is `(base: ref?, byte offset: i64)`, two 8-byte slots in
registers or on the stack. It follows the same escape rules as ref structs and is what makes both
in-place mutation (`pts[i].x = 5`) and pure-stdlib `Span<T>` work. There are never interior pointers
into the GC heap; the JIT may form `base + offset` only between safepoints.

**Opcode sketch** (to be finalized in ir.md under the orthogonal x86-style encoding in [ir-v2.md](../design/ir-v2.md)
D6–D7; type-driven memory ops replace the per-width `.i32`/`.t` suffix explosion, and there are **no
`span.*` or `struct.get`/`struct.set` ops**):

```
%o = new Foo                          ; class instance, zeroed
%v = field.load %o, Foo::x            ; works on class ref, byref<Struct>, or struct value
     field.store %o, Foo::x, %v       ; ref stores go through the write barrier
%a = array.new %n                     ; element type from %a's ref<Array<E>>
%n = array.len %a
%v = array.load %a, %i                ; bounds-checked
     array.store %a, %i, %v
%r = ref.local %p                     ; byref<Point> to a local (base = null, offset = &p)
%r = ref.field %o_or_r, Foo::p        ; byref<Point> to a field inside a class or struct
%r = ref.elem %a, %i                  ; bounds-checked byref<E> to array element
%r = ref.add %r, %i                   ; scaled offset (for stdlib Span<T>)
%v = ref.load %r                      ; load T through byref (GC load barrier if ref)
     ref.store %r, %v                 ; store T through byref (GC store barrier if ref)
%b = box %p   /   %p = unbox %b, Point
%n = opt.none / %o = opt.lift %v / %b = opt.is_none %o / %v = opt.unwrap %o
%s = const.str "hello"                ; literal in the image heap
```

## 7. Open questions

- **Byref syntax** in `.kit`: byrefs are decided (IR v2); the surface syntax (`ref` locals,
  parameters and returns, and C#-style `scoped` escape rules) is still open.
- **Generic context passing** (done, [jit.md](jit.md#shared-generic-code)): the body ID passed to
  shared code selects the exact `FnBody` and frame RefMap. Code is shared only when its bytes are
  equal, so only across compatible slot layouts; the context is not a managed reference slot.
- **Color bits:** which pointer bits ZGC-style coloring uses, and whether ref slots in the
  image heap (which the GC never scans) need colors at all.
- **Interface dispatch** after v1: selector coloring vs inline caches.
- **Finalizers:** none, by decision ([design.md](../design/design.md) §6); weak references only.
- **Large objects:** their own non-moving regions above some size threshold (GC stage 2; today
  they are allocated in the old generation and slid with it).
