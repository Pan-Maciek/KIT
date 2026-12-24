# Compressed references

Status: proposal, not implemented. The direction is wanted; the open questions below are not decided.
Today every reference is a raw 8-byte pointer ([memory.md](../internals/memory.md)).

> **Conflict with the ZGC plan.** The planned collector ([design.md](design.md) §4) keeps
> colored pointers in ref slots: metadata bits live in the 64-bit pointer, and the load barrier
> reads them. A 32-bit compressed ref has no room for those bits, so the two plans cannot both
> hold as written. Choose before the ZGC collector is built: fit color bits into 32-bit refs (a smaller heap),
> go back to 64-bit refs, or use another barrier design. Open question 2 covers the choice.

## Limits and later GC work

- **The heap is limited to 32 GiB for now.** A compressed ref is 32 bits counting 8-byte units,
  so everything a ref can name, including the image area and the collector's headroom, lies in one
  32 GiB range. `max_size` is capped at 16 GiB today (`kMaxHeap`, `src/runtime/heap.cpp`), so no
  supported setting is lost, but raising that cap stops being a local change.
- HotSpot's ZGC does not compress references. Keep that in mind when weighing the ZGC conflict above.

## Representation

One rule: **a ref stored in the GC heap, or in bytes laid out like heap data, is compressed.
A ref held as a plain value is a full pointer.**

| place | form |
|---|---|
| class fields, `Array<T>` elements of ref type, closure captures, image objects | 32-bit |
| ref fields inside structs, wherever the struct is (heap or frame) | 32-bit |
| scalar registers and parameters, the base slot of a byref, globals, GC `Handle`s, `kit::Value` | 64-bit |

"Handle" here means the C++ GC root `Handle` in `src/runtime/heap.h`. It is not
`NativeHandle`, the Kit type for owned native resources
([C interop](c-interop.md#owning-opaque-resources)). Compression does not affect `NativeHandle`.

Structs in frames are compressed because a `byref<ref<X>>` may point into a class field or into a
struct local, and `ref.load.ref` / `ref.store.ref` must work for both.

Unchanged: the object header (`mt_off` is already a 32-bit offset), and the forwarding word
(a full address `| 1`).

## Encoding

`ref = p == null ? 0 : (p - base) >> 3`, `p = ref == 0 ? null : base + (ref << 3)`.

`base` is the start of the heap's reservation, whose first page is never used, so no object
encodes as 0.

A zero-based encoding (`p = ref << 3`, heap placed below 32 GiB, no base and no null test) is
cheaper, but AddressSanitizer on x86-64 Linux only leaves addresses below 2 GiB and above 16 TiB
to the program: `mmap` at 4, 8 or 24 GiB fails in an ASan binary. It could only be a second mode,
and the sanitizer build would then not test the code that ships.

## Reservation

`[ guard page | image area | old | survivor 0 | survivor 1 | eden ]`

- The image area moves in from its separate `std::make_unique` chunks. It needs a fixed reserved
  size (proposed: 256 MiB); running out aborts, as the MethodTable arena does.
- The whole reservation must fit in 32 GiB. It is larger than `max_size` (promotion headroom and
  two edens), and a large `--heap-size` raises `young_max_`: at the 16 GiB cap this can reach about
  49 GiB. `young_max_` must be clamped so that the total fits.

## GC

- There are two slot kinds: wide (roots) and narrow (heap, structs). Every `GcRun` of a
  MethodTable or `ValueLayout` names narrow slots, so object scanning has one kind.
- `RefMap` gains a second bitmap for the frame slots that hold a narrow ref (struct locals). Byref
  bases and scalar registers stay in the wide one.
- Card marking is unchanged: it works from the slot address.

## Stages

Each stage builds and passes on its own.

1. **Preparation, refs still 8 bytes.** Move the image area into the reservation. Put every
   ref-slot read and write (GC, natives, `runtime_helpers`, JIT) behind one `RefSlot` type and one
   pair of JIT emitters.
2. **Compress.** 32-bit refs in class fields, ref arrays, captures and structs. Struct ref fields
   keep their 8-byte-aligned offsets and use the low 4 bytes, so kitc's layout, the image format
   and the bootstrap seed do not change.
3. **Pack structs.** Ref fields take 4 bytes with 4-byte alignment. This touches
   `compiler/frontend/sema/SemaStructLayout.kit`, the verifier, explicit-layout rules, 4-byte granularity in
   the `RefMap`, and needs a new seed.

## Open questions

1. **Encoding.** Proposed: base-relative only. Alternative: zero-based in normal builds, with a
   second mode for ASan.
2. **ZGC conflict.** Choose among 32-bit refs with color bits (smaller heap), 64-bit refs, or
   another barrier design. See the note at the top.
3. **Stage 3.** Is packing structs worth it? Without it, structs and struct arrays with refs do not
   shrink.
4. **Switch.** Proposed: no flag to turn compression off; two representations would double the JIT
   and GC paths. A before/after measurement uses two builds.
5. **Payoff.** Unmeasured. A heap census of the self-hosted compiler compiling itself (live bytes
   that are refs, and object sizes after 8-byte rounding) should come before stage 1. A class with
   one ref field and nothing else stays at 16 bytes.

## Cost

A ref load gains a shift, an add and a null test; a store the reverse. The base comes from
`JitContext` unless a register is reserved for it. Skipping the null test for non-null types needs
care, because freshly allocated memory is zero.
