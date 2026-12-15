// AST definitions for the self-hosted kit compiler.

class TypeNode(
    val name: String,
    val loc: SourceLoc,
    val args: ArrayList<TypeNode>,
    var nullable: Boolean
) {
    var isFunc: Boolean = false
    var retType: TypeNode? = null
    // Return types only, on the success type `T`: the `E` of `E!T`, or `!T`,
    // whose error set is inferred (docs/design/errors.md).
    var errors: TypeNode? = null
    var inferredErrors: Boolean = false
    // An error set written out (`{ A, B }`); its members are `args`.
    var isErrorSet: Boolean = false
    fun isFallible(): Boolean = errors != null || inferredErrors
}

// The shape of a tuple: its field names, or `_0`, `_1`, ... for `(1, 2)`. Each
// shape is a hidden generic class (`__tuple.x.y<T0, T1>`; unnamed:
// `__tuple.2<T0, T1>`), so a tuple type is an instance of it.
class TupleShape(val fields: ArrayList<String>, val named: Boolean, val loc: SourceLoc) {
    fun className(): String = tupleClassName(fields, named)
}

fun tupleClassName(fields: ArrayList<String>, named: Boolean): String {
    val sb = StringBuilder()
    sb.append("__tuple")
    if (named) for (f in fields) sb.append(".").append(f)
    else sb.append(".${fields.size()}")
    return sb.toString()
}

// `type Name = Type`.
class TypeAliasDecl(
    var name: String,
    val loc: SourceLoc,
    val target: TypeNode,
    val isPrivate: Boolean,
    val isInternal: Boolean
)

class TypeParam(
    val name: String,
    val loc: SourceLoc,
    val bound: TypeNode?
) {
    // `error E`: a set of errors rather than a type (docs/design/errors.md §2.4).
    var isError: Boolean = false
    // `error E = {}`: may be left out, and is the empty set if nothing gives it.
    var emptyDefault: Boolean = false
}

enum class UnaryOp { Neg, Plus, Not }

enum class BinaryOp {
    Add, Sub, Mul, Div, Rem,
    Eq, Ne, Lt, Le, Gt, Ge,
    AndAnd, OrOr,
    In, NotIn,
    Identical, NotIdentical
}

enum class RangeKind { Inclusive, Until, DownTo }

enum class Builtin {
    StructView,
    None,
    ToInt, ToLong, ToDouble, ToByte, ToChar,
    ToUByte, ToShort, ToUShort, ToUInt, ToULong,
    CharCode,
    Inv,
    And, Or, Xor, Shl, Shr, Ushr,
    Not,
    StringLength,
    ArraySize, ArrayLastIndex, ArrayIndices,
    Println,
    NewArray, ArrayOf,
    AllocArray, DefaultValue, HashOf,
    ArrayInit, ClosureInvoke,
    ArrayFreeze, ArrayToImmutable, ArrayToArray
}

enum class WhenCondKind { Value, In, NotIn, Is, NotIs }

sealed trait Expr {
    val loc: SourceLoc
    lateinit var type: SemType  // set by the checker
    // The struct this expression gives before it is boxed into `type`.
    var unboxed: SemType? = null
    // The type this expression gives where `type` needs other code to make it
    // (TypeRelations.adapts).
    var adaptFrom: SemType? = null
    var mutates: Boolean = false
    // The value of a `return` (or of an expression body) that goes out on the error channel.
    var isErrorReturn: Boolean = false
}

enum class TryKind {
    Propagate,  // `try f()`
    OrNull,     // `try? f()`
    OrTrap,     // `try! f()`
    Catch       // `try f() catch { ... }`
}

// The consumption of a fallible call. `handler` is the `catch` block: a `when`
// on the implicit `ex`.
class TryExpr(val loc: SourceLoc, val kind: TryKind, val operand: Expr, val handler: WhenExpr?) : Expr {
    var exSym: VarSym? = null
}

// How a `==` on references compares them, when not by reference: through the
// `operator fun equals` `fn` of the lhs's class `cls` (`test`: the rhs may not
// be of its parameter type), or, with a null `fn`, through `Any.equals`.
class Equality(val fn: FunSym?, val cls: ClassSym?, val test: Boolean)

class IntLitExpr(
    val loc: SourceLoc,
    val magnitude: Long,
    var negative: Boolean,
    val longSuffix: Boolean,    // magnitude is an unsigned 64-bit value
    val unsignedSuffix: Boolean
) : Expr {
    fun signedValue(): Long = if (negative) -magnitude else magnitude
}

class DoubleLitExpr(val loc: SourceLoc, var value: Double) : Expr
class BoolLitExpr(val loc: SourceLoc, val value: Boolean) : Expr
class StringLitExpr(val loc: SourceLoc, val value: String) : Expr
class CharLitExpr(val loc: SourceLoc, val value: Int) : Expr
class NullLitExpr(val loc: SourceLoc) : Expr

// A string with templates. `parts` are the literal chunks and embedded
// expressions in order; Sema builds `concat`, the String expression that
// converts and joins them, which is what gets lowered.
class TemplateExpr(val loc: SourceLoc, val parts: ArrayList<Expr>) : Expr {
    var concat: Expr? = null
}

class ThisExpr(val loc: SourceLoc) : Expr {
    var sym: VarSym? = null
}

class SuperExpr(val loc: SourceLoc) : Expr

class NameExpr(val loc: SourceLoc, val name: String) : Expr {
    var sym: VarSym? = null
    var prop: PropSym? = null
    var global: GlobalSym? = null
}

class UnaryExpr(val loc: SourceLoc, val op: UnaryOp, val operand: Expr) : Expr

class BinaryExpr(val loc: SourceLoc, val op: BinaryOp, val lhs: Expr, val rhs: Expr) : Expr {
    var equality: Equality? = null  // `==` / `!=`
}

// `a < b <= c`: every adjacent pair must hold, and each operand is evaluated at
// most once. `ops[i]`, at `opLocs[i]`, joins `operands[i]` and `operands[i + 1]`.
class ChainExpr(
    val loc: SourceLoc,
    val operands: ArrayList<Expr>,
    val ops: ArrayList<BinaryOp>,
    val opLocs: ArrayList<SourceLoc>
) : Expr

class IncDecExpr(
    val loc: SourceLoc,
    val increment: Boolean,
    val prefix: Boolean,
    val target: Expr
) : Expr

class CallExpr(
    val loc: SourceLoc,
    val callee: String,
    val typeArgs: ArrayList<TypeNode>,
    val args: ArrayList<Expr>
) : Expr {
    var fn: FunSym? = null
    var implicitThis: Boolean = false
    var builtin: Builtin = Builtin.None
    var hashOwner: ClassSym? = null
    var closureVar: VarSym? = null
    var closureProp: PropSym? = null
    var closureGlobal: GlobalSym? = null
    var closureType: SemType? = null
    var printed: Expr? = null  // `println`'s argument as a String, if converted
}

class LambdaParam(val loc: SourceLoc, val name: String, val typeNode: TypeNode?)

class LambdaExpr(
    val loc: SourceLoc,
    val params: ArrayList<LambdaParam>,
    val hasArrow: Boolean,
    val body: BlockExpr
) : Expr {
    val paramSyms: ArrayList<VarSym> = ArrayList<VarSym>()
    val captures: ArrayList<VarSym> = ArrayList<VarSym>()
}

class InvokeExpr(
    val loc: SourceLoc,
    val target: Expr,
    val args: ArrayList<Expr>
) : Expr

class MemberCallExpr(
    val loc: SourceLoc,
    val receiver: Expr,
    val name: String,
    val nameLoc: SourceLoc,
    val typeArgs: ArrayList<TypeNode>,
    val args: ArrayList<Expr>,
    val infix: Boolean,
    var safe: Boolean
) : Expr {
    var isSuperCall: Boolean = false
    var builtin: Builtin = Builtin.None
    var fn: FunSym? = null
    var prop: PropSym? = null
    var closureType: SemType? = null
    var dispatchOwner: ClassSym? = null
    // `pkg.fn(...)` / `pkg.Class(...)`: the receiver is a package; checked and lowered as this call.
    var qualified: CallExpr? = null
}

class MemberExpr(
    val loc: SourceLoc,
    val receiver: Expr,
    val name: String,
    val nameLoc: SourceLoc,
    var safe: Boolean
) : Expr {
    var prop: PropSym? = null
    var enumGlobal: GlobalSym? = null
    var builtin: Builtin = Builtin.None
    // `pkg.name`: the receiver is a package; checked and lowered as this name.
    var qualified: NameExpr? = null
}

// `(a, b)` or `(x = a, y = b)`.
class TupleExpr(
    val loc: SourceLoc,
    val names: ArrayList<String>,   // empty: unnamed
    val elems: ArrayList<Expr>
) : Expr {
    var ctorCall: CallExpr? = null  // set by the checker; what is lowered
}

class IndexExpr(val loc: SourceLoc, val target: Expr, val index: Expr) : Expr {
    var getFn: FunSym? = null
    var setFn: FunSym? = null
    var dispatchOwner: ClassSym? = null
}

class NotNullExpr(val loc: SourceLoc, val operand: Expr) : Expr
class ElvisExpr(val loc: SourceLoc, val lhs: Expr, val rhs: Expr) : Expr

class RangeExpr(
    val loc: SourceLoc,
    val rangeKind: RangeKind,
    val start: Expr,
    val end: Expr,
    var step: Expr?
) : Expr

class IsExpr(
    val loc: SourceLoc,
    val operand: Expr,
    val target: TypeNode,
    val negated: Boolean
) : Expr {
    var targetType: SemType? = null
}

class CastExpr(
    val loc: SourceLoc,
    val operand: Expr,
    val target: TypeNode,
    val safe: Boolean
) : Expr {
    var targetType: SemType? = null
}

class IfExpr(
    val loc: SourceLoc,
    val cond: Expr,
    val thenBranch: Expr,
    val elseBranch: Expr?
) : Expr {
    var usedAsValue: Boolean = false
}

class WhenCond(
    val kind: WhenCondKind,
    val expr: Expr?,
    val typeTarget: TypeNode?
) {
    var resolvedType: SemType? = null
    var equality: Equality? = null  // a value condition comparing with the subject
}

class WhenBranch(
    val loc: SourceLoc,
    val isElse: Boolean,
    val conds: ArrayList<WhenCond>,
    val body: Expr
)

class WhenExpr(
    val loc: SourceLoc,
    val subject: Expr?,
    val subjectVar: VarDeclStmt?,
    val branches: ArrayList<WhenBranch>
) : Expr {
    var usedAsValue: Boolean = false
    // The local whose box `is` conditions test, when the subject is that local
    // narrowed from a box to its value.
    var testBox: VarSym? = null
    fun hasSubject(): Boolean = subject != null || subjectVar != null
}

class BlockExpr(
    val loc: SourceLoc,
    val stmts: ArrayList<Stmt>,
    var rbrace: SourceLoc
) : Expr

class ReturnExpr(val loc: SourceLoc, val value: Expr?) : Expr
class ThrowExpr(val loc: SourceLoc, val value: Expr) : Expr {
    // The value is of a trait: it is cast to `Exception` when thrown.
    var castToException: Boolean = false
}

// One `catch (name: Type) { ... }` of a `try` block.
class CatchClause(
    val loc: SourceLoc,
    val name: String,
    val nameLoc: SourceLoc,
    val typeNode: TypeNode,
    val body: BlockExpr
) {
    var sym: VarSym? = null
}

// `try { ... } catch (e: T) { ... }`: exceptions. (`try f()` on an error value is a TryExpr.)
class TryBlockExpr(val loc: SourceLoc, val body: BlockExpr, val catches: ArrayList<CatchClause>) : Expr {
    var usedAsValue: Boolean = false
}
class BreakExpr(val loc: SourceLoc) : Expr
class ContinueExpr(val loc: SourceLoc) : Expr

// --- Statements ---

sealed trait Stmt {
    val loc: SourceLoc
}

class ExprStmt(val loc: SourceLoc, val expr: Expr) : Stmt

class VarDeclStmt(
    val loc: SourceLoc,
    val isVal: Boolean,
    val name: String,
    val typeNode: TypeNode?,
    val init: Expr
) : Stmt {
    var sym: VarSym? = null
    var isRef: Boolean = false  // `ref var p = place`
}

class DestructureName(val name: String, val loc: SourceLoc) {
    var sym: VarSym? = null   // null: `_`
    var prop: PropSym? = null
}

// `val (a, b) = init`.
class DestructureStmt(
    val loc: SourceLoc,
    val isVal: Boolean,
    val names: ArrayList<DestructureName>,
    val init: Expr
) : Stmt

class AssignStmt(
    val loc: SourceLoc,
    val op: BinaryOp?,
    val target: Expr,
    val value: Expr
) : Stmt

class WhileStmt(val loc: SourceLoc, val cond: Expr, val body: Expr) : Stmt
class DoWhileStmt(val loc: SourceLoc, val body: Expr, val cond: Expr) : Stmt

class ForStmt(
    val loc: SourceLoc,
    val varName: String,
    val varLoc: SourceLoc,
    val varType: TypeNode?,
    val iterable: Expr,
    val body: Expr
) : Stmt {
    var sym: VarSym? = null
    var iterSizeFn: FunSym? = null
    var iterGetFn: FunSym? = null
    var iterOwner: ClassSym? = null
}

// --- Declarations ---

class ParamDecl(val name: String, val loc: SourceLoc, val typeNode: TypeNode) {
    // The `set(v)` parameter of a delegated property that has no declared type: it takes the property's inferred one.
    var inferred: Boolean = false
}

class FunDecl(
    var name: String,
    val loc: SourceLoc,
    val typeParams: ArrayList<TypeParam>,
    val params: ArrayList<ParamDecl>,
    val retType: TypeNode?,
    val body: Expr?,
    val exprBody: Boolean,
    val isPrivate: Boolean,
    val isExternal: Boolean,
    val isOpen: Boolean,
    val isAbstract: Boolean,
    val isOverride: Boolean,
    val isFinal: Boolean,
    val nativeName: String
) {
    // Part of the instantiation-cache keys; consistent with identity equality.
    override fun hashCode(): ULong = loc.hashCode()
    var sym: FunSym? = null
    var isInternal: Boolean = false
    var isOperator: Boolean = false
    var isTest: Boolean = false
    // `protected fun`: callable in the trait and in the types that implement it.
    var isProtected: Boolean = false
    // The accessor of a property (`get$x`, `set$x`), made by the parser: implicit `override`.
    var isAccessor: Boolean = false
}

class GlobalDecl(
    val isVal: Boolean,
    val isPrivate: Boolean,
    var name: String,
    val loc: SourceLoc,
    val typeNode: TypeNode?,
    val init: Expr
) {
    var sym: GlobalSym? = null
    var isInternal: Boolean = false
}

enum class CtorParamKind { Plain, Val, Var }

class CtorParam(
    val kind: CtorParamKind,
    val isPrivate: Boolean,
    val name: String,
    val loc: SourceLoc,
    val typeNode: TypeNode
) {
    var isInternal: Boolean = false
    var offset: Int = -1  // `@FieldOffset(n)` on a struct field
}

class PropertyDecl(
    val isVal: Boolean,
    val isPrivate: Boolean,
    val name: String,
    val loc: SourceLoc,
    val typeNode: TypeNode?,
    val init: Expr?   // null: `lateinit`, computed or (in a trait) abstract
) {
    var isInternal: Boolean = false
    var isProtected: Boolean = false
    var isLateinit: Boolean = false
    // `get() = ...` and `set(v) { ... }`: the accessor methods `get$name` and `set$name`, which the parser also
    // lists as methods of the class. A property of a trait without an initializer, `lateinit` or `get()` is abstract;
    // its accessors have no body.
    var getter: FunDecl? = null
    var setter: FunDecl? = null
    // `private inline val`: an array stored in the object itself.
    var isInline: Boolean = false
    // `val x by Delegate(...)`: the parser made `x` a computed property whose accessors call `$x$delegate.getValue()`
    // and `setValue(v)`, and added the field `$x$delegate` (the one with `isDelegateField`) holding the delegate.
    var isDelegated: Boolean = false
    var isDelegateField: Boolean = false
}

enum class ClassMemberKind { Property, Init, Method }

class ClassMember(
    val kind: ClassMemberKind,
    val prop: PropertyDecl?,
    val initBlock: BlockExpr?,
    val method: FunDecl?
)

class EnumEntryDecl(
    val name: String,
    val loc: SourceLoc,
    val args: ArrayList<Expr>
)

class SuperTypeEntry(
    val name: String,
    val loc: SourceLoc,
    val typeArgs: ArrayList<TypeNode>,
    val hasCtorCall: Boolean,
    val ctorArgs: ArrayList<Expr>
) {
    // `: Trait by field`: the class forwards the trait's members to its `val` field of that name.
    var delegate: String? = null
    var delegateLoc: SourceLoc = loc
}

class ClassDecl(
    var name: String,
    val loc: SourceLoc,
    val typeParams: ArrayList<TypeParam>,
    val isPrivate: Boolean,
    val isInterface: Boolean,
    val isOpen: Boolean,
    val isAbstract: Boolean,
    val isSealed: Boolean,
    val isEnum: Boolean,
    val params: ArrayList<CtorParam>,
    val supertypes: ArrayList<SuperTypeEntry>,
    val enumEntries: ArrayList<EnumEntryDecl>,
    val members: ArrayList<ClassMember>
) {
    // `error object` / `error class`.
    var isError: Boolean = false
    var isErrorObject: Boolean = false
    // Part of the instantiation-cache keys; consistent with identity equality.
    override fun hashCode(): ULong = loc.hashCode()
    var sym: ClassSym? = null
    var tuple: TupleShape? = null  // the hidden class of a tuple shape
    var isStruct: Boolean = false
    var explicitLayout: Boolean = false  // `@StructLayout(LayoutKind.Explicit)`
    var isInternal: Boolean = false
    // Declared with the `trait` keyword (`interface` is the same thing, for now).
    var isTrait: Boolean = false
}

// `import a.b.C`, `import a.b.C as D` or `import a.b.*`.
class ImportDecl(val loc: SourceLoc, val path: String, val alias: String, val star: Boolean)

class AstFile {
    // The file's `package` (empty: the root package). Top-level declaration
    // names are stored fully qualified (`a.b.Foo`), except `main`.
    var pkg: String = ""
    val imports: ArrayList<ImportDecl> = ArrayList<ImportDecl>()
    val globals: ArrayList<GlobalDecl> = ArrayList<GlobalDecl>()
    val funs: ArrayList<FunDecl> = ArrayList<FunDecl>()
    val classes: ArrayList<ClassDecl> = ArrayList<ClassDecl>()
    val aliases: ArrayList<TypeAliasDecl> = ArrayList<TypeAliasDecl>()
    val tuples: ArrayList<TupleShape> = ArrayList<TupleShape>()  // every shape written
}

// Where an expression starts (for diagnostics).
fun startOf(e: Expr): SourceLoc = when (e) {
    is BinaryExpr -> startOf(e.lhs)
    is ChainExpr -> startOf(e.operands[0])
    is RangeExpr -> startOf(e.start)
    is MemberCallExpr -> startOf(e.receiver)
    is MemberExpr -> startOf(e.receiver)
    is IndexExpr -> startOf(e.target)
    is NotNullExpr -> startOf(e.operand)
    is ElvisExpr -> startOf(e.lhs)
    is IsExpr -> startOf(e.operand)
    is CastExpr -> startOf(e.operand)
    is InvokeExpr -> startOf(e.target)
    is IncDecExpr -> if (e.prefix) e.loc else startOf(e.target)
    else -> e.loc
}
