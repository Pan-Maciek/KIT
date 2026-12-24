# Two trees: syntax and typed

**Status:** done. The checker builds the typed tree: each expression's node as it finishes checking it, and the bodies
and initializers once the program has checked. Region inference, lowering and reachability read it. The syntax tree
is not written to after parsing: what the checker finds out about a node is in `Notes`
([Notes.kit](../../compiler/frontend/sema/Notes.kit)), by node id. The node shapes below are illustrative.

## Problem

Before this change, the checker annotated the parser's AST and lowering read the annotated nodes. So `Expr` carried eight mutable
fields, and many subclasses added nullable `sym`, `target`, `opCall` or `*Temp` fields that were valid only after
checking. The checker had to reset some of them when it checked a node, and lowering wrote some too. Traits hold no state
([traits-and-composition.md](traits-and-composition.md)), so this shared state needs a home.

## Design

- **Syntax tree** (`compiler/frontend/syntax/`): what the user wrote. The parser builds it and nothing changes it.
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

| `Expr` field before | In the typed tree |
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

1. **Bridge (done, since removed).** `typedOf(e)` built typed nodes from the annotated
   AST when lowering asked. Lowering moves to the typed tree first; the checker builds it later, and the bridge is
   deleted.
2. **First slice (done):** literals, names and direct calls, in `compiler/frontend/lowering/LowerTyped.kit`. The output is
   byte-identical to the previous lowering's, and compile time did not change measurably.
3. **The rest of lowering (done),** with byte-identical output. The nodes still name the checker's `TempExpr` temps
   (compound assignment, `compareTo`, `contains`), and `TClosureCall` its `CallTarget`.
4. **The checker builds the tree (done),** with byte-identical output: `FunSym.typedBody`, `GlobalSym.typedInit` and
   `ClassSym`'s defaults and entry arguments hold what lowering and reachability walk (`buildBodies`).
5. **Remove the annotations (done),** with byte-identical output.
   - **Editor features:** queries, rename and completion read the `AnalysisIndex`, which `AnalysisBuilder` builds from
     the written syntax and the checker's record of what each name, member, call, literal and local resolved to
     ([AnalysisCollector](../../compiler/frontend/sema/AnalysisCollector.kit)). It does not use the typed tree: analysis
     runs on programs with errors, and the tree drops written forms such as type and package receivers.
   - **The checker builds the nodes** where it resolves each construct.
   - **Region inference walks the typed tree.** A program with errors has no typed nodes, so region errors are
     reported only once it has no other errors.
   - **The syntax tree is not written to.** Types, symbols, call targets and the rest of the checker's working state
     are in `Notes`, one record per node, as are the members it gives a class (an object's `toString` and `hashCode`,
     a numeric enum's field and methods).

What building during checking has to respect:

- A node may only be built once everything it takes is checked. A constructor literal takes the initializers of the
  fields it leaves out, which are therefore checked before it.
- A node is stored without the conversion (`unboxed`, `adaptFrom`) that the expression's parent asks for later; the
  wrapper goes on when the parent takes the node. A conversion never changes an expression's children.
- Region inference runs after every body is checked, and decides which constructions allocate in an arena and which
  calls pass one. It records that in the call's `TCallSite`, the one part of a node filled in after it is built. It also marks the lambdas that capture an arena.
- A few checks change the type of an already checked name (`is` and `as` take back a struct smart cast, a type name
  used as a receiver). Each must drop the stored node.

`Expr`, `IrInstr` and `SemType` store no fields: each implementor holds one object (`ExprInfo`, `InstrInfo`,
`TypeCache`) that the trait's properties forward to. The compiler stores
`Exception`'s `cause` and `stackTrace`, and no other trait brings a field.

## Open questions

- Do declarations need typed nodes, or are the `*Sym` classes already enough?
- How are nodes with errors represented: one `TError` node, or partial typed nodes?
- The second tree costs about 4% more peak memory and 1% more time when compiling `compiler/`. Is it worth building
  bodies only as they are reached?
