// AST definitions and deep-cloning for the self-hosted kit compiler.

class TypeNode(
    val name: String,
    val loc: SourceLoc,
    val args: ArrayList<TypeNode>,
    val nullable: Boolean
)

class TypeParam(
    val name: String,
    val loc: SourceLoc,
    val bound: TypeNode?
)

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
    None,
    ToInt, ToLong, ToDouble, ToByte, ToChar,
    CharCode,
    Inv,
    And, Or, Xor, Shl, Shr, Ushr,
    Not,
    StringLength,
    ArraySize, ArrayLastIndex, ArrayIndices,
    Println,
    NewArray, ArrayOf,
    AllocArray, DefaultValue, HashOf
}

enum class WhenCondKind { Value, In, NotIn, Is, NotIs }

sealed class Expr(val loc: SourceLoc) {
    var type: SemType? = null
    var mutates: Boolean = false
}

class IntLitExpr(
    loc: SourceLoc,
    val magnitude: Long,
    var negative: Boolean,
    val longSuffix: Boolean     // magnitude is an unsigned 64-bit value
) : Expr(loc) {
    fun signedValue(): Long = if (negative) -magnitude else magnitude
}

class DoubleLitExpr(loc: SourceLoc, var value: Double) : Expr(loc)
class BoolLitExpr(loc: SourceLoc, val value: Boolean) : Expr(loc)
class StringLitExpr(loc: SourceLoc, val value: String) : Expr(loc)
class CharLitExpr(loc: SourceLoc, val value: Int) : Expr(loc)
class NullLitExpr(loc: SourceLoc) : Expr(loc)

class ThisExpr(loc: SourceLoc) : Expr(loc) {
    var sym: VarSym? = null
}

class SuperExpr(loc: SourceLoc) : Expr(loc)

class NameExpr(loc: SourceLoc, val name: String) : Expr(loc) {
    var sym: VarSym? = null
    var prop: PropSym? = null
    var global: GlobalSym? = null
}

class UnaryExpr(loc: SourceLoc, val op: UnaryOp, val operand: Expr) : Expr(loc)

class BinaryExpr(loc: SourceLoc, val op: BinaryOp, val lhs: Expr, val rhs: Expr) : Expr(loc)

class IncDecExpr(
    loc: SourceLoc,
    val increment: Boolean,
    val prefix: Boolean,
    val target: Expr
) : Expr(loc)

class CallExpr(
    loc: SourceLoc,
    val callee: String,
    val typeArgs: ArrayList<TypeNode>,
    val args: ArrayList<Expr>
) : Expr(loc) {
    var fn: FunSym? = null
    var implicitThis: Boolean = false
    var builtin: Builtin = Builtin.None
    var hashOwner: ClassSym? = null
}

class MemberCallExpr(
    loc: SourceLoc,
    val receiver: Expr,
    val name: String,
    val nameLoc: SourceLoc,
    val typeArgs: ArrayList<TypeNode>,
    val args: ArrayList<Expr>,
    val infix: Boolean,
    var safe: Boolean
) : Expr(loc) {
    var isSuperCall: Boolean = false
    var builtin: Builtin = Builtin.None
    var fn: FunSym? = null
    var dispatchOwner: ClassSym? = null
}

class MemberExpr(
    loc: SourceLoc,
    val receiver: Expr,
    val name: String,
    val nameLoc: SourceLoc,
    var safe: Boolean
) : Expr(loc) {
    var prop: PropSym? = null
    var enumGlobal: GlobalSym? = null
    var builtin: Builtin = Builtin.None
}

class IndexExpr(loc: SourceLoc, val target: Expr, val index: Expr) : Expr(loc) {
    var getFn: FunSym? = null
    var setFn: FunSym? = null
    var dispatchOwner: ClassSym? = null
}

class NotNullExpr(loc: SourceLoc, val operand: Expr) : Expr(loc)
class ElvisExpr(loc: SourceLoc, val lhs: Expr, val rhs: Expr) : Expr(loc)

class RangeExpr(
    loc: SourceLoc,
    val rangeKind: RangeKind,
    val start: Expr,
    val end: Expr,
    var step: Expr?
) : Expr(loc)

class IsExpr(
    loc: SourceLoc,
    val operand: Expr,
    val target: TypeNode,
    val negated: Boolean
) : Expr(loc) {
    var targetType: SemType? = null
}

class CastExpr(
    loc: SourceLoc,
    val operand: Expr,
    val target: TypeNode,
    val safe: Boolean
) : Expr(loc) {
    var targetType: SemType? = null
}

class IfExpr(
    loc: SourceLoc,
    val cond: Expr,
    val thenBranch: Expr,
    val elseBranch: Expr?
) : Expr(loc) {
    var usedAsValue: Boolean = false
}

class WhenCond(
    val kind: WhenCondKind,
    val expr: Expr?,
    val typeTarget: TypeNode?
) {
    var resolvedType: SemType? = null
}

class WhenBranch(
    val loc: SourceLoc,
    val isElse: Boolean,
    val conds: ArrayList<WhenCond>,
    val body: Expr
)

class WhenExpr(
    loc: SourceLoc,
    val subject: Expr?,
    val subjectVar: VarDeclStmt?,
    val branches: ArrayList<WhenBranch>
) : Expr(loc) {
    var usedAsValue: Boolean = false
    fun hasSubject(): Boolean = subject != null || subjectVar != null
}

class BlockExpr(
    loc: SourceLoc,
    val stmts: ArrayList<Stmt>,
    var rbrace: SourceLoc
) : Expr(loc)

class ReturnExpr(loc: SourceLoc, val value: Expr?) : Expr(loc)
class BreakExpr(loc: SourceLoc) : Expr(loc)
class ContinueExpr(loc: SourceLoc) : Expr(loc)

// --- Statements ---

sealed class Stmt(val loc: SourceLoc)

class ExprStmt(loc: SourceLoc, val expr: Expr) : Stmt(loc)

class VarDeclStmt(
    loc: SourceLoc,
    val isVal: Boolean,
    val name: String,
    val typeNode: TypeNode?,
    val init: Expr
) : Stmt(loc) {
    var sym: VarSym? = null
}

class AssignStmt(
    loc: SourceLoc,
    val op: BinaryOp?,
    val target: Expr,
    val value: Expr
) : Stmt(loc)

class WhileStmt(loc: SourceLoc, val cond: Expr, val body: Expr) : Stmt(loc)
class DoWhileStmt(loc: SourceLoc, val body: Expr, val cond: Expr) : Stmt(loc)

class ForStmt(
    loc: SourceLoc,
    val varName: String,
    val varLoc: SourceLoc,
    val varType: TypeNode?,
    val iterable: Expr,
    val body: Expr
) : Stmt(loc) {
    var sym: VarSym? = null
    var iterSizeFn: FunSym? = null
    var iterGetFn: FunSym? = null
    var iterOwner: ClassSym? = null
}

// --- Declarations ---

class ParamDecl(val name: String, val loc: SourceLoc, val typeNode: TypeNode)

class FunDecl(
    val name: String,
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
    var sym: FunSym? = null
}

class GlobalDecl(
    val isVal: Boolean,
    val isPrivate: Boolean,
    val name: String,
    val loc: SourceLoc,
    val typeNode: TypeNode?,
    val init: Expr
) {
    var sym: GlobalSym? = null
}

enum class CtorParamKind { Plain, Val, Var }

class CtorParam(
    val kind: CtorParamKind,
    val isPrivate: Boolean,
    val name: String,
    val loc: SourceLoc,
    val typeNode: TypeNode
)

class PropertyDecl(
    val isVal: Boolean,
    val isPrivate: Boolean,
    val name: String,
    val loc: SourceLoc,
    val typeNode: TypeNode?,
    val init: Expr
)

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
)

class ClassDecl(
    val name: String,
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
    var sym: ClassSym? = null
}

class AstFile {
    val globals: ArrayList<GlobalDecl> = ArrayList<GlobalDecl>()
    val funs: ArrayList<FunDecl> = ArrayList<FunDecl>()
    val classes: ArrayList<ClassDecl> = ArrayList<ClassDecl>()
}

// --- Deep AST cloning for generic specialization ---

fun cloneTypeNode(t: TypeNode): TypeNode {
    val args = ArrayList<TypeNode>()
    for (a in t.args) args.add(cloneTypeNode(a))
    return TypeNode(t.name, t.loc, args, t.nullable)
}

fun cloneTypeParam(tp: TypeParam): TypeParam {
    val b = tp.bound
    return TypeParam(tp.name, tp.loc, if (b != null) cloneTypeNode(b) else null)
}

fun cloneExprOpt(e: Expr?): Expr? = if (e != null) cloneExpr(e) else null

fun cloneExprList(xs: ArrayList<Expr>): ArrayList<Expr> {
    val out = ArrayList<Expr>()
    for (x in xs) out.add(cloneExpr(x))
    return out
}

fun cloneTypeList(xs: ArrayList<TypeNode>): ArrayList<TypeNode> {
    val out = ArrayList<TypeNode>()
    for (x in xs) out.add(cloneTypeNode(x))
    return out
}

fun cloneBlock(b: BlockExpr): BlockExpr {
    val stmts = ArrayList<Stmt>()
    for (s in b.stmts) stmts.add(cloneStmt(s))
    return BlockExpr(b.loc, stmts, b.rbrace)
}

fun cloneVarDecl(v: VarDeclStmt): VarDeclStmt {
    val tn = v.typeNode
    return VarDeclStmt(v.loc, v.isVal, v.name, if (tn != null) cloneTypeNode(tn) else null, cloneExpr(v.init))
}

fun cloneExpr(e: Expr): Expr = when (e) {
    is IntLitExpr -> IntLitExpr(e.loc, e.magnitude, e.negative, e.longSuffix)
    is DoubleLitExpr -> DoubleLitExpr(e.loc, e.value)
    is BoolLitExpr -> BoolLitExpr(e.loc, e.value)
    is StringLitExpr -> StringLitExpr(e.loc, e.value)
    is CharLitExpr -> CharLitExpr(e.loc, e.value)
    is NullLitExpr -> NullLitExpr(e.loc)
    is ThisExpr -> ThisExpr(e.loc)
    is SuperExpr -> SuperExpr(e.loc)
    is NameExpr -> NameExpr(e.loc, e.name)
    is UnaryExpr -> UnaryExpr(e.loc, e.op, cloneExpr(e.operand))
    is BinaryExpr -> BinaryExpr(e.loc, e.op, cloneExpr(e.lhs), cloneExpr(e.rhs))
    is IncDecExpr -> IncDecExpr(e.loc, e.increment, e.prefix, cloneExpr(e.target))
    is CallExpr -> CallExpr(e.loc, e.callee, cloneTypeList(e.typeArgs), cloneExprList(e.args))
    is MemberCallExpr -> MemberCallExpr(
        e.loc, cloneExpr(e.receiver), e.name, e.nameLoc,
        cloneTypeList(e.typeArgs), cloneExprList(e.args), e.infix, e.safe
    )
    is MemberExpr -> MemberExpr(e.loc, cloneExpr(e.receiver), e.name, e.nameLoc, e.safe)
    is IndexExpr -> IndexExpr(e.loc, cloneExpr(e.target), cloneExpr(e.index))
    is NotNullExpr -> NotNullExpr(e.loc, cloneExpr(e.operand))
    is ElvisExpr -> ElvisExpr(e.loc, cloneExpr(e.lhs), cloneExpr(e.rhs))
    is RangeExpr -> RangeExpr(e.loc, e.rangeKind, cloneExpr(e.start), cloneExpr(e.end), cloneExprOpt(e.step))
    is IsExpr -> IsExpr(e.loc, cloneExpr(e.operand), cloneTypeNode(e.target), e.negated)
    is CastExpr -> CastExpr(e.loc, cloneExpr(e.operand), cloneTypeNode(e.target), e.safe)
    is IfExpr -> IfExpr(e.loc, cloneExpr(e.cond), cloneExpr(e.thenBranch), cloneExprOpt(e.elseBranch))
    is WhenExpr -> {
        val sv = e.subjectVar
        val branches = ArrayList<WhenBranch>()
        for (br in e.branches) {
            val conds = ArrayList<WhenCond>()
            for (c in br.conds) {
                val tt = c.typeTarget
                conds.add(WhenCond(c.kind, cloneExprOpt(c.expr), if (tt != null) cloneTypeNode(tt) else null))
            }
            branches.add(WhenBranch(br.loc, br.isElse, conds, cloneExpr(br.body)))
        }
        WhenExpr(e.loc, cloneExprOpt(e.subject), if (sv != null) cloneVarDecl(sv) else null, branches)
    }
    is BlockExpr -> cloneBlock(e)
    is ReturnExpr -> ReturnExpr(e.loc, cloneExprOpt(e.value))
    is BreakExpr -> BreakExpr(e.loc)
    is ContinueExpr -> ContinueExpr(e.loc)
}

fun cloneStmt(s: Stmt): Stmt = when (s) {
    is ExprStmt -> ExprStmt(s.loc, cloneExpr(s.expr))
    is VarDeclStmt -> cloneVarDecl(s)
    is AssignStmt -> AssignStmt(s.loc, s.op, cloneExpr(s.target), cloneExpr(s.value))
    is WhileStmt -> WhileStmt(s.loc, cloneExpr(s.cond), cloneExpr(s.body))
    is DoWhileStmt -> DoWhileStmt(s.loc, cloneExpr(s.body), cloneExpr(s.cond))
    is ForStmt -> {
        val vt = s.varType
        ForStmt(s.loc, s.varName, s.varLoc, if (vt != null) cloneTypeNode(vt) else null, cloneExpr(s.iterable), cloneExpr(s.body))
    }
}

fun cloneFunDecl(src: FunDecl): FunDecl {
    val tps = ArrayList<TypeParam>()
    for (tp in src.typeParams) tps.add(cloneTypeParam(tp))
    val params = ArrayList<ParamDecl>()
    for (p in src.params) params.add(ParamDecl(p.name, p.loc, cloneTypeNode(p.typeNode)))
    val rt = src.retType
    return FunDecl(
        src.name, src.loc, tps, params, if (rt != null) cloneTypeNode(rt) else null,
        cloneExprOpt(src.body), src.exprBody, src.isPrivate, src.isExternal,
        src.isOpen, src.isAbstract, src.isOverride, src.isFinal, src.nativeName
    )
}

fun cloneClassDecl(src: ClassDecl): ClassDecl {
    val tps = ArrayList<TypeParam>()
    for (tp in src.typeParams) tps.add(cloneTypeParam(tp))
    val params = ArrayList<CtorParam>()
    for (p in src.params) params.add(CtorParam(p.kind, p.isPrivate, p.name, p.loc, cloneTypeNode(p.typeNode)))
    val supers = ArrayList<SuperTypeEntry>()
    for (st in src.supertypes) {
        supers.add(SuperTypeEntry(st.name, st.loc, cloneTypeList(st.typeArgs), st.hasCtorCall, cloneExprList(st.ctorArgs)))
    }
    val entries = ArrayList<EnumEntryDecl>()
    for (ee in src.enumEntries) entries.add(EnumEntryDecl(ee.name, ee.loc, cloneExprList(ee.args)))
    val members = ArrayList<ClassMember>()
    for (m in src.members) {
        when (m.kind) {
            ClassMemberKind.Property -> {
                val p = m.prop!!
                val pt = p.typeNode
                val np = PropertyDecl(p.isVal, p.isPrivate, p.name, p.loc, if (pt != null) cloneTypeNode(pt) else null, cloneExpr(p.init))
                members.add(ClassMember(ClassMemberKind.Property, np, null, null))
            }
            ClassMemberKind.Init -> {
                members.add(ClassMember(ClassMemberKind.Init, null, cloneBlock(m.initBlock!!), null))
            }
            ClassMemberKind.Method -> {
                members.add(ClassMember(ClassMemberKind.Method, null, null, cloneFunDecl(m.method!!)))
            }
        }
    }
    return ClassDecl(
        src.name, src.loc, tps, src.isPrivate, src.isInterface,
        src.isOpen, src.isAbstract, src.isSealed, src.isEnum,
        params, supers, entries, members
    )
}

fun startOf(e: Expr): SourceLoc = when (e) {
    is BinaryExpr -> startOf(e.lhs)
    is RangeExpr -> startOf(e.start)
    is MemberCallExpr -> startOf(e.receiver)
    is MemberExpr -> startOf(e.receiver)
    is IndexExpr -> startOf(e.target)
    is NotNullExpr -> startOf(e.operand)
    is ElvisExpr -> startOf(e.lhs)
    is IsExpr -> startOf(e.operand)
    is CastExpr -> startOf(e.operand)
    is IncDecExpr -> if (e.prefix) e.loc else startOf(e.target)
    else -> e.loc
}
