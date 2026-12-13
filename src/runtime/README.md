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
| `heap.h`, `heap.cpp` | Allocation, roots, barriers, handles, collections and heap policy |
| `scavenge.cpp` | Young-generation copying collection and promotion |
| `mark_compact.cpp` | Full-heap marking and sliding compaction |
| `gc_workers.cpp` | Parallel collection work |
| `log.h` | Runtime logging categories |

## Invariants

- Object and MethodTable offsets are also machine-code ABI: update the JIT with
  every layout change. MethodTable addresses stay stable for their lifetime,
  and exact nested nullability remains part of type identity.
- Allocation may collect and move objects. A raw `Object*` is valid only until
  the next allocation; use a `Handle` for any reference held across one.
- Every live reference must be in a registered root or reachable through the
  declared object layout. Register Task frames and static blocks, and keep
  their RefMaps and storage alive for the whole registration.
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
