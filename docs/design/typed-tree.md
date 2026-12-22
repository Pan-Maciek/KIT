# Two trees: syntax and typed

**Status:** the checker builds the typed tree: each expression's node as it finishes checking it, and the bodies
and initializers once the program has checked. Lowering and reachability read only that. The builder still makes the
nodes from annotations the checker puts on the AST. Editor queries no longer read those: the checker records what
they need in `AnalysisCollector`. The node shapes below are illustrative.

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

1. **Bridge (done).** `typedOf(e)` in `compiler/typed/TypedBuilder.kit` builds typed nodes from the annotated
   AST when lowering asks. Lowering moves to the typed tree first; the checker builds it later, and the bridge is
   deleted.
2. **First slice (done):** literals, names and direct calls, in `compiler/lowering/LowerTyped.kit`. The output is
   byte-identical to the previous lowering's, and compile time did not change measurably.
3. **The rest of lowering (done),** with byte-identical output. The nodes still name the checker's `TempExpr` temps
   (compound assignment, `compareTo`, `contains`), and `TClosureCall` its `CallTarget`.
4. **The checker builds the tree (done),** with byte-identical output: `FunSym.typedBody`, `GlobalSym.typedInit` and
   `ClassSym`'s defaults and entry arguments hold what lowering and reachability walk (`buildBodies`).
5. **Remove the annotations (in progress).**
   - **Editor features (done),** with identical language server answers. Queries, rename and completion read the
     `AnalysisIndex`, which `AnalysisBuilder` builds from the written syntax and the checker's record of what each
     name, member, call, literal and local resolved to
     ([AnalysisCollector](../../compiler/analysis/AnalysisCollector.kit)). It does not use the typed tree: analysis
     runs on programs with errors, and the tree drops written forms such as type and package receivers. The builder
     still reads `Expr.type`, and the symbols on declarations.
   - **First constructs built where they are checked (done):** casts, `throw`, `try`, `if`, `when`, comparisons with
     an operator function or custom `equals`, `for`, assignments, `.size`, packed constructions, and `println`,
     `sizeOf`, `alignOf` and `hashOf`. The fields that only carried their resolution to the builder are gone.
   - **Next:** the other calls, members and object literals, then what is left of the builder. Names, call targets
     and a few others stay on the syntax tree for as long as the checker reads them back: region inference walks the
     syntax tree, also in programs with errors, where there are no typed nodes.

What building during checking has to respect:

- A node may only be built once everything it takes is checked. A constructor literal takes the initializers of the
  trait fields it leaves out, which are therefore checked before it.
- A node is stored without the conversion (`unboxed`, `adaptFrom`) that the expression's parent asks for later; the
  wrapper goes on when the parent takes the node. A conversion never changes an expression's children.
- Region inference runs after every body is checked, and decides which constructions allocate in an arena and which
  calls pass one. It records that in the call's `TCallSite`, the one part of a node filled in after it is built.
- A few checks change the type of an already checked name (`is` and `as` take back a struct smart cast, a type name
  used as a receiver). Each must drop the stored node.

`Expr`, `IrInstr` and `SemType` no longer store fields: each implementor holds one object (`ExprInfo`, `InstrInfo`,
`TypeCache`) that the trait's properties forward to. `ExprInfo` shrinks as step 5 removes annotations. The compiler stores
`Exception`'s `cause` and `stackTrace`, so no trait outside the tests declares a stored field.

## Open questions

- Do declarations need typed nodes, or are the `*Sym` classes already enough?
- How are nodes with errors represented: one `TError` node, or partial typed nodes?
- The second tree costs about 4% more peak memory and 1% more time when compiling `compiler/`. Is it worth building
  bodies only as they are reached?
