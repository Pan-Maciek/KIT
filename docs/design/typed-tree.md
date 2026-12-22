# Two trees: syntax and typed

**Status:** lowering takes literals, names, operators, calls, member reads, `is`, `as`, `if`, blocks, `while`,
variable declarations and `return` from typed nodes. The node shapes below are illustrative.

## Problem

The checker annotates the parser's AST and lowering reads the annotated nodes. So `Expr` carries eight mutable
fields, and many subclasses add nullable `sym`, `target`, `opCall` or `*Temp` fields that are valid only after
checking. The checker has to reset some of them when it checks a node, and lowering writes some too. Removing
stored trait fields ([traits-and-composition.md](traits-and-composition.md)) would force this shared state to move.

## Design

- **Syntax tree** (`compiler/syntax/`): what the user wrote. The parser builds it and nothing changes it.
- **Typed tree:** what it means. The checker builds it and lowering reads only it.

Both hold their common data as abstract trait properties satisfied by constructor parameters:

```kotlin
sealed trait Expr { val loc: SourceLoc }

sealed trait TExpr {
    val loc: SourceLoc
    val type: SemType
}
class TLocal(val loc: SourceLoc, val type: SemType, val sym: VarSym) : TExpr
class TCall(val loc: SourceLoc, val type: SemType, val target: FunSym, val args: ArrayList<TExpr>) : TExpr
class TBox(val loc: SourceLoc, val type: SemType, val value: TExpr) : TExpr
```

| `Expr` field today | In the new design |
|---|---|
| `type` | constructor parameter of every typed node |
| `desugared` | gone: operators become calls, templates become concatenations |
| `unboxed`, `adaptFrom` | explicit conversion nodes |
| `isErrorReturn` | a separate return-error node |
| `mutates` | computed from the typed children |
| `argumentName`, `refMarker` | a syntax-only `Argument` node |

Subclass annotations follow the same rule: a resolution result becomes a distinct node (`NameExpr` splits into
local, field, global and object reads) or a constructor parameter of one.

## Migration

Each step keeps the fixed point and the tests passing.

1. **Bridge (done).** `typedOf(e)` in `compiler/lowering/TypedBridge.kit` builds typed nodes from the annotated
   AST when lowering asks, and `TLegacy(expr)` stands for anything with no node yet. Lowering moves to the typed
   tree first; the checker builds it later, and the bridge is deleted.
2. **First slice (done):** literals, names and direct calls, in `compiler/lowering/LowerTyped.kit`. The output is
   byte-identical to the previous lowering's, and compile time did not change measurably. Lowering is not simpler
   yet: `TypedLowering` repeats the `gen`/`lower` rules of `FnLowerer` while both exist.
3. **The other expressions**, then statements and bodies. Still lowered from the AST: assignment, `for`, `when`,
   `try` and `throw`, lambdas and closure calls, object literals, indexing, safe access, `!!`, `?:`, destructuring
   and conversions. Most of these wait on typed places (`PlaceLowering.structAddr` matches on AST nodes) or on
   typed nodes for every kind a conversion can wrap.
4. **Build the tree in the checker**, then remove the bridge and the annotations. Point the remaining readers of annotations (analysis, queries,
   reachability) at the typed tree or at an explicit syntax-to-typed map.

Stored trait fields on `Expr` disappear at step 4. `IrInstr`, `SemType` and `Exception` are independent of this
work.

## Open questions

- Do declarations need typed nodes, or are the `*Sym` classes already enough?
- What do editor queries use to get from a syntax node to its typed node: a side table or a back reference?
- How are nodes with errors represented: one `TError` node, or partial typed nodes?
- What does the second tree cost once the checker keeps it? The bridge's short-lived nodes cost about 1.5% more
  peak memory when compiling `compiler/`.
