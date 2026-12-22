# Objects, layout and garbage collection

This directory owns heap object representation, MethodTables, allocation and
the moving collector. The VM in `../vm/` owns calls, tasks, globals and native
entry points. The object and memory contracts are in
[memory.md](../../docs/internals/memory.md).

## Where behavior lives

| Path | Responsibility |
|---|---|
| `object.h` | Object headers, arrays, closures, MethodTables and runtime subtype tests |
| `layout.h`, `layout.cpp` | Field layout, exact type instantiation and MethodTable construction |
| `heap.h`, `heap.cpp` | Allocation, barriers, handles, collections and heap policy; owns the `RootRegistry` (`heap.roots()`) |
| `roots.h` | Root contract: `RefMap` (which slots hold refs), `RootVisitor`, `RootRegistry` and move-only RAII `RootRegistration` |
| `scavenge.cpp` | Young-generation copying collection and promotion |
| `mark_compact.cpp` | Full-heap marking and sliding compaction |
| `gc_workers.cpp` | Parallel collection work |
| `saved.h`, `saved.cpp` | The saved state of a precompiled program, and the types in it |
| `log.h` | Runtime logging categories |

## Invariants

- Object and MethodTable offsets are also machine-code ABI: update the JIT with
  every layout change. MethodTable addresses stay stable for their lifetime,
  and exact nested nullability remains part of type identity.
- Allocation may collect and move objects. A raw `Object*` is valid only until
  the next allocation; use a `Handle` for any reference held across one.
- Every live reference must be in a registered root or reachable through the
  declared object layout. Register roots through `heap.roots()`:
  `add_source(obj)` for an object that enumerates its own slots (a Task, via
  `visit_roots`), and `add_block(slots, map)` for a fixed slot block such as the
  globals. Hold the returned `RootRegistration` for as long as the roots must stay
  registered; it unregisters on destruction. Declare it after the storage and the
  heap it refers to, so it is destroyed first. The runtime has no dependency on
  `src/vm/`: the VM owns its frame and global layouts and describes them to the
  collector through `RootVisitor`.
- Every reference store into a heap object goes through `Heap::store_ref` or
  the equivalent JIT card mark. Roots do not need this old-to-young barrier.
- Forwarding bits, age flags and image-object flags have distinct meanings;
  never treat an image object as a movable GC-heap object.

## Focused checks

```sh
build/kit_tests layout_
build/kit_tests heap_
build/kit_tests gc_
build/kit_tests objects_
KIT_GC_STRESS=1 KIT_GC_VERIFY=1 build/kit_tests gc_
```

The full CTest suite also runs every unit-test shard with collection at every
allocation. See the [GC recipe](../../docs/changes.md#jit-optimization-and-garbage-collection).
