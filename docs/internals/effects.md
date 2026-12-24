# Effects analysis

Status: P1a shipped. The analysis and its tooling exist. No code generator reads the results yet.
Contracts, purity and the optimizer plan (P1b onward) are in [proofs](../design/proofs.md).

## What it computes

Each function in a linked, verified image gets six may-effect bits. A clear bit is a guarantee.
The bits and their names (`compiler/image/effects/Effects.kit`):

| Bit | Name | Set when the function may |
|---|---|---|
| 1 | `write` | write existing memory, including through aliases, byrefs and captures |
| 2 | `read` | read mutable state (mutable arrays, non-readonly fields, globals) |
| 4 | `allocate` | allocate an identity-visible object |
| 8 | `external` | do I/O, call a native or C body, or exit |
| 16 | `trap` | throw or trap: checks, division, casts, unwraps, lazy initialization |
| 32 | `may-diverge` | loop or recursive cycle without a termination proof |

Bit 64 is diagnostic evidence for explicit stores (`Effect.ExplicitStore`). It is never serialized.

### Local rules (`compiler/image/effects/LocalEffects.kit`)

- Constants, moves, arithmetic, comparisons, conversions and control flow have no effect.
- A readonly field load on a class with no immortal instances, and a load from an immutable
  array, trap at most. A `ReadOnlyArray` may alias a mutable array, so its loads count as reads.
- A store into an object allocated in the same block is initialization, not a write. The
  search looks back at most 32 instructions and stops at any alias, escape or block edge.
- Native and C calls get all six bits, because a native handler can be replaced at run time.
  The `exit` intrinsic is `external | trap | may-diverge`.
- Lazy global initializers and immortal class initializers get all bits.
- Unclassified opcodes get all bits. The analysis fails closed.

### Calls and cycles

- Direct calls take the callee's summary. The analysis runs to a fixed point over the linked call graph.
- Trait calls take the union over every linked implementation of that interface slot
  (`compiler/image/effects/EffectTargets.kit`). Arrays and closures use `Any`'s defaults.
- Closure calls follow local closure definitions. An unknown source sets all bits.
- A back edge in the block walk, or a recursive call cycle, sets `may-diverge`
  (`compiler/image/effects/Effects.kit`).

## Where the results live

- **Image:** the optional Effects section (kind 11) holds one byte per function, in function-table
  order. Bits 0-5 are the mask. Bits 6-7 must be zero. Module parts may not carry the section.
  See [image](image.md#sections).
- **Compile and link:** `verifyAndSummarize` verifies the image, recomputes every mask and stores it.
  Tree shaking drops the section, because it renumbers functions.
- **Check:** `verifyImageEffects` rejects a stored mask that has the wrong count, a reserved bit
  or a missing bit. Extra bits are accepted as a conservative over-approximation.

## Tooling

- `kit ir inspect --effects IMAGE [NAME]` verifies the image and prints each function's effects.
- `kit query effects TARGET [--path P] [--explain] [--json]` answers for one symbol or a
  `FILE:LINE:COL` position (which picks an overload). A computed property answers for its getter.
  The command refuses to run while the workspace has errors. Its JSON has `symbol`, `effects`
  (empty when no bit is set) and, with `--explain`, `explanations` keyed by effect name. Each
  explanation is one chain ending in a local instruction, an extern, a CFG cycle or a recursive call.
- LSP hover shows a "Possible effects" line. The LSP caches the results per workspace snapshot.
- Warning `getter-writes`: a user-defined computed `val` whose getter has explicit store evidence.
  Unknown calls alone do not trigger it. It is skipped while the workspace has errors.
  `kit query diagnostics` and the LSP both report it.

## Tests

`tests/effects/Effects.kit` covers image round trips and conservative masks. The `getter-writes`
and `query effects` output is checked in `tests/unified_cli.cmake`.

## Not yet

- Nothing consumes the Effects section. The C++ JIT has its own local classification in
  `src/jit/ssa.cpp`, which does not read this section.
- No transformation uses the bits. Call CSE, dead-call removal and hoisting are P1b in
  [proofs](../design/proofs.md).
