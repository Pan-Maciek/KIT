# x86-64 JIT

The JIT compiles every quickened `FnBody` to x86-64; there is no interpreter.
`jit.h` is the public boundary used by the VM. See [the JIT design](../../docs/internals/jit.md)
and [optimization catalog](../../docs/internals/jit-optimizations.md).

## Where behavior lives

| Path | Responsibility |
|---|---|
| `jit.cpp`, `jit_internal.inc` | Shared compilation state and the public `Jit` facade |
| `jit_impl_lifecycle.inc` | Tiering, installation, OSR and deoptimization lifecycle |
| `jit_impl_runtime_helpers.inc`, `jit_runtime_helpers.inc` | Calls between compiled code and the VM/runtime |
| `jit_codegen.inc`, `codegen/` | Body emission, dispatch, frames, registers and heap operations |
| `inliner.*` | Inlined views for higher tiers |
| `ssa.*` | Transient SSA construction, folding and check elision |
| `precompiled.*` | Code-section encoding, identity checks and relocations |

The handwritten `.inc` files currently form one translation unit rooted at
`jit.cpp`; include them only as described there.

## Invariants

- A code-table entry and all type-dependent operations belong to one exact
  `FnBody` identity. Compatible machine code may be shared only without losing
  that body's generic context, RefMap or dispatch targets.
- Stored IR remains non-SSA. SSA and inlining operate on views, and the
  `kNonNull` / `kInBounds` view flags never appear in IR text or images.
- Preserve the frame and register conventions documented at the top of
  `jit.cpp`. Cached values must be current in frame slots at safepoints, and
  every managed reference must remain discoverable by the moving GC.
- Fixed offsets emitted for objects and MethodTables must match
  `../runtime/object.h`. Checks may be removed only on a proof valid for every
  execution; failed speculation goes through deoptimization.
- Validate a precompiled section's module and closed body identities before
  applying process-specific relocations.

## Focused checks

```sh
build/kit_tests jit_
build/kit_tests ssa_
build/kit_tests jit_tier_up
KIT_GC_STRESS=1 build/kit_tests jit_
```

Use `KIT_JIT_DUMP=<fn|*>` and `KIT_LOG=jit` to inspect generated code and tier
transitions. Repeat allocation or root changes under GC stress.
