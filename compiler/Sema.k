// Semantic analysis, type checking, generic monomorphization, and smart casts.

private val kMaxInferDepth = 64
private val kMaxInstDepth = 64

private fun binOpText(op: BinaryOp): String = when (op) {
    BinaryOp.Add -> "+"
    BinaryOp.Sub -> "-"
    BinaryOp.Mul -> "*"
    BinaryOp.Div -> "/"
    BinaryOp.Rem -> "%"
    BinaryOp.Eq -> "=="
    BinaryOp.Ne -> "!="
    BinaryOp.Lt -> "<"
    BinaryOp.Le -> "<="
    BinaryOp.Gt -> ">"
    BinaryOp.Ge -> ">="
    BinaryOp.AndAnd -> "&&"
    BinaryOp.OrOr -> "||"
    BinaryOp.In -> "in"
    BinaryOp.NotIn -> "!in"
    BinaryOp.Identical -> "==="
    BinaryOp.NotIdentical -> "!=="
}

private fun isArith(op: BinaryOp): Boolean =
    op == BinaryOp.Add || op == BinaryOp.Sub || op == BinaryOp.Mul || op == BinaryOp.Div || op == BinaryOp.Rem

private fun isCompare(op: BinaryOp): Boolean =
    op == BinaryOp.Lt || op == BinaryOp.Le || op == BinaryOp.Gt || op == BinaryOp.Ge

private fun isEquality(op: BinaryOp): Boolean =
    op == BinaryOp.Eq || op == BinaryOp.Ne || op == BinaryOp.Identical || op == BinaryOp.NotIdentical

private fun isPlainIntLit(e: Expr): Boolean = e is IntLitExpr && !e.longSuffix

private fun isBuiltinTypeName(n: String): Boolean = when (n) {
    "Int", "Long", "Double", "Boolean", "Byte", "Char", "Unit", "Nothing", "String",
    "Array", "IntArray", "LongArray", "DoubleArray", "BooleanArray", "ByteArray", "CharArray",
    "Any", "Short", "Float" -> true
    else -> false
}

private fun isReservedIrTypeName(n: String): Boolean = when (n) {
    "i32", "i64", "f64", "bool", "u8", "ref", "void", "String" -> true
    else -> false
}

private fun locLess(a: SourceLoc, b: SourceLoc): Boolean {
    if (a.file != b.file) return a.file < b.file
    if (a.line != b.line) return a.line < b.line
    return a.col < b.col
}

// --- Collect local names assigned in a loop (for smart-cast invalidation) ---

private fun collectAssignedStmt(s: Stmt, out: HashMap<String, String>) {
    when (s) {
        is ExprStmt -> collectAssignedExpr(s.expr, out)
        is VarDeclStmt -> collectAssignedExpr(s.init, out)
        is AssignStmt -> {
            val t = s.target
            if (t is NameExpr) out[t.name] = ""
            else collectAssignedExpr(t, out)
            collectAssignedExpr(s.value, out)
        }
        is WhileStmt -> {
            collectAssignedExpr(s.cond, out)
            collectAssignedExpr(s.body, out)
        }
        is DoWhileStmt -> {
            collectAssignedExpr(s.body, out)
            collectAssignedExpr(s.cond, out)
        }
        is ForStmt -> {
            collectAssignedExpr(s.iterable, out)
            collectAssignedExpr(s.body, out)
        }
    }
}

private fun collectAssignedExpr(e: Expr?, out: HashMap<String, String>) {
    if (e == null) return
    when (e) {
        is UnaryExpr -> collectAssignedExpr(e.operand, out)
        is BinaryExpr -> {
            collectAssignedExpr(e.lhs, out)
            collectAssignedExpr(e.rhs, out)
        }
        is IncDecExpr -> {
            val t = e.target
            if (t is NameExpr) out[t.name] = ""
            else collectAssignedExpr(t, out)
        }
        is CallExpr -> for (a in e.args) collectAssignedExpr(a, out)
        is MemberCallExpr -> {
            collectAssignedExpr(e.receiver, out)
            for (a in e.args) collectAssignedExpr(a, out)
        }
        is MemberExpr -> collectAssignedExpr(e.receiver, out)
        is IndexExpr -> {
            collectAssignedExpr(e.target, out)
            collectAssignedExpr(e.index, out)
        }
        is NotNullExpr -> collectAssignedExpr(e.operand, out)
        is ElvisExpr -> {
            collectAssignedExpr(e.lhs, out)
            collectAssignedExpr(e.rhs, out)
        }
        is IsExpr -> collectAssignedExpr(e.operand, out)
        is CastExpr -> collectAssignedExpr(e.operand, out)
        is RangeExpr -> {
            collectAssignedExpr(e.start, out)
            collectAssignedExpr(e.end, out)
            collectAssignedExpr(e.step, out)
        }
        is IfExpr -> {
            collectAssignedExpr(e.cond, out)
            collectAssignedExpr(e.thenBranch, out)
            collectAssignedExpr(e.elseBranch, out)
        }
        is WhenExpr -> {
            collectAssignedExpr(e.subject, out)
            val sv = e.subjectVar
            if (sv != null) collectAssignedStmt(sv, out)
            for (br in e.branches) {
                for (c in br.conds) collectAssignedExpr(c.expr, out)
                collectAssignedExpr(br.body, out)
            }
        }
        is BlockExpr -> for (s in e.stmts) collectAssignedStmt(s, out)
        is ReturnExpr -> collectAssignedExpr(e.value, out)
        else -> {}
    }
}

private class LoopInfo {
    var hasBreak: Boolean = false
    var hasContinue: Boolean = false
}

private class FactEntry(val v: VarSym, val t: SemType)

private class Facts {
    val entries: ArrayList<FactEntry> = ArrayList<FactEntry>()

    fun find(v: VarSym): SemType? {
        for (i in 0 until entries.size()) {
            if (entries[i].v === v) return entries[i].t
        }
        return null
    }

    fun set(v: VarSym, t: SemType) {
        for (i in 0 until entries.size()) {
            if (entries[i].v === v) {
                entries[i] = FactEntry(v, t)
                return
            }
        }
        entries.add(FactEntry(v, t))
    }

    fun erase(v: VarSym) {
        for (i in 0 until entries.size()) {
            if (entries[i].v === v) {
                entries.removeAt(i)
                return
            }
        }
    }

    fun copy(): Facts {
        val out = Facts()
        for (i in 0 until entries.size()) out.entries.add(entries[i])
        return out
    }
}

private class Flow(val t: Facts, val f: Facts)

private class FnState(val fn: FunSym?) {
    val scopes: ArrayList<HashMap<String, VarSym>> = ArrayList<HashMap<String, VarSym>>()
    val loops: ArrayList<LoopInfo> = ArrayList<LoopInfo>()
    var facts: Facts = Facts()
    var ctorInitialized: Int = 2147483647
    var globalInitialized: Int = 2147483647
}

private class AssignTarget(val v: VarSym?, val type: SemType?)

private class DeclItem(val loc: SourceLoc, val cls: ClassDecl?, val fn: FunDecl?)

private class TypeArgsResult(val args: ArrayList<SemType>?, val argsChecked: Boolean)

// An instantiation of type parameter `tp` with primitive `arg` at `loc`: an
// error if `tp` turns out to be used as `tp?` (checked at the end).
private class PrimInst(val tp: TypeParamSym, val arg: SemType, val loc: SourceLoc)

// `target` is instantiated with type parameter `arg` (in generic code): if
// `target` is used nullable, so is `arg`.
private class ParamEdge(val target: TypeParamSym, val arg: TypeParamSym)

class Checker(val prog: Program, val diags: Diagnostics) {
    private val tc: TypeContext = prog.types
    private val funsByName: HashMap<String, FunSym> = HashMap<String, FunSym>()
    private val classesByName: HashMap<String, ClassSym> = HashMap<String, ClassSym>()
    private val globalsByName: HashMap<String, GlobalSym> = HashMap<String, GlobalSym>()
    private val genericClassesByName: HashMap<String, ClassDecl> = HashMap<String, ClassDecl>()
    private val genericFunsByName: HashMap<String, FunDecl> = HashMap<String, FunDecl>()
    private val classInstCache: HashMap<String, ClassSym> = HashMap<String, ClassSym>()
    private val funInstCache: HashMap<String, FunSym> = HashMap<String, FunSym>()
    private var typeEnv: HashMap<String, SemType> = HashMap<String, SemType>()
    private var cur: FnState? = null
    private var inferDepth: Int = 0
    private var instDepth: Int = 0
    private var hierarchyStarted: Boolean = false
    private var allowIntToDouble: Boolean = false
    private var allowNullablePrim: Boolean = false
    // > 0 while declaring or resolving an instance of a generic class: its
    // errors are those of the definition, reported there.
    private var suppress: Int = 0
    private val nestKeys: HashMap<String, String> = HashMap<String, String>()
    private val instanceClasses: ArrayList<ClassSym> = ArrayList<ClassSym>()
    private val instanceFuns: ArrayList<FunSym> = ArrayList<FunSym>()
    private val primInsts: ArrayList<PrimInst> = ArrayList<PrimInst>()
    private val primInstKeys: HashMap<String, String> = HashMap<String, String>()
    private val paramEdges: ArrayList<ParamEdge> = ArrayList<ParamEdge>()
    private val paramEdgeKeys: HashMap<String, String> = HashMap<String, String>()

    fun run(): Boolean {
        val errsBefore = diags.count()
        declareAll()
        hierarchyStarted = true
        resolveHierarchy()
        checkEnumEntries()
        var gi = 0
        while (gi < prog.globals.size()) {
            val g = prog.globals[gi]
            if (g.state == CheckState.Pending) checkGlobal(g)
            gi++
        }
        var fi = 0
        while (fi < prog.funs.size()) {
            val fn = prog.funs[fi]
            if (fn.state == CheckState.Pending) checkFunction(fn)
            fi++
        }
        verifyInferredOverrideReturns()
        finishInstances()
        checkNullableParamInsts()
        if (prog.usesHashT) findHashCodeFns()
        return diags.count() == errsBefore
    }

    // hashOf's method of each class, for the `hash` hooks hash.t uses.
    private fun findHashCodeFns() {
        for (c in prog.classes) {
            val hm = findMethod(c, "hashCode")
            if (hm != null && hm.params.isEmpty() && !hm.isPrivate &&
                ensureReturnType(hm, c.decl.loc).isKind(SemTypeKind.Int)) c.hashCodeFn = hm
        }
    }

    private fun error(loc: SourceLoc, msg: String) {
        if (suppress == 0) diags.error(loc, msg)
    }

    // Instances' inferred member types come from their definitions, which
    // are all checked now; lowering needs them all.
    private fun finishInstances() {
        var i = 0
        while (i < instanceFuns.size()) {
            val fn = instanceFuns[i]
            if (fn.ret == null) ensureReturnType(fn, fn.definition().decl!!.loc)
            i++
        }
        i = 0
        while (i < instanceClasses.size()) {
            val c = instanceClasses[i]
            for (p in c.props) if (p.type == null) ensurePropType(p, p.loc)
            for (vs in c.vtable) if (vs.decl.ret == null) ensureReturnType(vs.decl, vs.decl.definition().decl!!.loc)
            i++
        }
    }

    // Reported even inside instances (their expansion is what nests), once per site.
    private fun nestsTooDeeply(loc: SourceLoc, name: String) {
        val key = intToString(loc.file) + ":" + intToString(loc.line) + ":" + intToString(loc.col)
        if (nestKeys.containsKey(key)) return
        nestKeys[key] = ""
        diags.error(loc, "generic instantiation of '" + name + "' nests too deeply")
    }

    private fun markNullableUse(t: SemType) {
        if (t.isParam()) t.tp!!.usedNullable = true
    }

    // Records the type arguments of an instantiation for the nullable-param check.
    private fun recordInstArgs(tps: ArrayList<TypeParamSym>, args: ArrayList<SemType>, loc: SourceLoc) {
        for (i in 0 until args.size()) {
            if (i >= tps.size()) break
            val a = args[i]
            val tp = tps[i]
            if (a.isParam() && !a.nullable) {
                val key = intToString(tp.id) + ":" + intToString(a.tp!!.id)
                if (!paramEdgeKeys.containsKey(key)) {
                    paramEdgeKeys[key] = ""
                    paramEdges.add(ParamEdge(tp, a.tp!!))
                }
            } else if (a.isPrimitiveKind() && suppress == 0) {
                val key = intToString(tp.id) + ":" + intToString(loc.file) + ":" + intToString(loc.line) + ":" +
                    intToString(loc.col)
                if (!primInstKeys.containsKey(key)) {
                    primInstKeys[key] = ""
                    primInsts.add(PrimInst(tp, a, loc))
                }
            }
        }
    }

    // `T?` is always a reference (nullable primitives would need boxing), so
    // a type parameter used as `T?` cannot be instantiated with a primitive.
    private fun checkNullableParamInsts() {
        var changed = true
        while (changed) {
            changed = false
            for (e in paramEdges) {
                if (e.target.usedNullable && !e.arg.usedNullable) {
                    e.arg.usedNullable = true
                    changed = true
                }
            }
        }
        for (pi in primInsts) {
            if (pi.tp.usedNullable)
                error(pi.loc, "nullable type '" + pi.arg.name() + "?' is not supported yet (it would need boxing)")
        }
    }

    private fun curClass(): ClassSym? {
        val st = cur ?: return null
        val fn = st.fn ?: return null
        return fn.owner
    }

    private fun classOf(base: SemType): ClassSym? {
        if (base.isKind(SemTypeKind.Class)) return base.cls
        if (base.isKind(SemTypeKind.String)) return prog.stringClass
        if (base.isParam()) {
            val b = base.tp!!.bound
            if (b != null) return classOf(b)
        }
        return null
    }

    private fun checkMemberAccess(owner: ClassSym, isPrivate: Boolean, name: String, loc: SourceLoc) {
        if (!isPrivate) return
        val cc = curClass()
        if (cc === owner) return
        if (cc != null && owner.genericTemplate != null && cc.genericTemplate === owner.genericTemplate) return
        error(loc, "cannot access '" + name + "': it is private in '" + owner.prettyName() + "'")
    }

    private fun checkTopAccess(declFile: Int, isPrivate: Boolean, name: String, loc: SourceLoc) {
        if (isPrivate && declFile != loc.file) {
            error(loc, "cannot access '" + name + "': it is private in another file")
        }
    }

    // --- Generics & Mangling ---

    private fun mangleType(t: SemType): String {
        if (t.nullable) return "N." + mangleType(tc.nonNull(t))
        return when (t.kind) {
            SemTypeKind.Int -> "Int"
            SemTypeKind.Long -> "Long"
            SemTypeKind.Double -> "Double"
            SemTypeKind.Boolean -> "Boolean"
            SemTypeKind.Byte -> "Byte"
            SemTypeKind.Char -> "Char"
            SemTypeKind.String -> "String"
            SemTypeKind.Array -> "Arr." + mangleType(t.elem!!) + ".End"
            SemTypeKind.Class -> t.cls!!.instKey
            SemTypeKind.Param -> "P" + intToString(t.tp!!.id)
            else -> "Err"
        }
    }

    private fun mangleInst(base: String, args: ArrayList<SemType>): String {
        val sb = StringBuilder()
        sb.append(base)
        sb.append(".G")
        for (a in args) {
            sb.append(".")
            sb.append(mangleType(a))
        }
        sb.append(".End")
        return sb.toString()
    }

    private fun formatDisplay(base: String, args: ArrayList<SemType>): String {
        val sb = StringBuilder()
        sb.append(base)
        sb.append("<")
        for (i in 0 until args.size()) {
            if (i > 0) sb.append(", ")
            sb.append(args[i].name())
        }
        sb.append(">")
        return sb.toString()
    }

    private fun validateTypeParams(tps: ArrayList<TypeParam>) {
        val seen = HashMap<String, String>()
        for (tp in tps) {
            if (seen.containsKey(tp.name)) error(tp.loc, "duplicate type parameter '" + tp.name + "'")
            else seen[tp.name] = ""
            if (isBuiltinTypeName(tp.name)) error(tp.loc, "'" + tp.name + "' cannot be used as a type parameter name")
        }
    }

    private fun checkTypeArgValid(t: SemType, loc: SourceLoc): Boolean {
        if (t.isError()) return false
        if (t.isUnit() || t.isNothing()) {
            error(loc, "type '" + t.name() + "' cannot be used as a type argument")
            return false
        }
        return true
    }

    // The ClassSym of `tpl<args>`: the definition for its own parameters,
    // else an instance (declared from the template's type nodes under
    // `args`; its errors are the definition's, so they are not reported).
    private fun instantiateClass(tpl: ClassDecl, args: ArrayList<SemType>, useLoc: SourceLoc): ClassSym? {
        for (a in args) if (a.isError()) return null
        val def = tpl.sym!!
        recordInstArgs(def.typeParams, args, useLoc)
        val mangled = mangleInst(tpl.name, args)
        val cached = classInstCache[mangled]
        if (cached != null) return cached
        if (instDepth >= kMaxInstDepth) {
            nestsTooDeeply(useLoc, tpl.name)
            return null
        }

        val c = ClassSym(
            prog.allocId(), mangled, formatDisplay(tpl.name, args), tpl, tpl, args,
            tpl.isPrivate, tpl.isInterface, tpl.isOpen, tpl.isAbstract, tpl.isSealed, tpl.isEnum, tpl.loc.file
        )
        c.genericDef = def
        c.instKey = mangled
        c.type = tc.classType(c)
        for (i in 0 until tpl.typeParams.size()) {
            c.typeEnv[tpl.typeParams[i].name] = args[i]
        }
        instanceClasses.add(c)
        classInstCache[mangled] = c

        val savedEnv = typeEnv
        typeEnv = c.typeEnv
        instDepth++

        for (i in 0 until tpl.typeParams.size()) {
            val bnd = tpl.typeParams[i].bound
            if (bnd != null) {
                val saved = suppress
                suppress++
                val bt = resolveType(bnd, false)
                suppress = saved
                if (!bt.isError() && !assignable(args[i], bt)) {
                    error(useLoc, "type argument " + args[i].name() + " does not satisfy upper bound " + bt.name())
                }
            }
        }

        declareClass(c)
        if (hierarchyStarted) {
            resolveSupertypesFor(c)
            resolveHierarchyOne(c)
        }

        instDepth--
        typeEnv = savedEnv
        return c
    }

    // The FunSym of generic function / method `tpl` with its own type
    // arguments `args` (on `owner`, which may be an instance): the
    // definition for its own parameters, else an instance (signature only).
    private fun instantiateFun(tpl: FunDecl, owner: ClassSym?, args: ArrayList<SemType>, useLoc: SourceLoc): FunSym? {
        for (a in args) if (a.isError()) return null
        val baseIr = if (owner != null) owner.name + "." + tpl.name else tpl.name
        val mangled = mangleInst(baseIr, args)
        val cached = funInstCache[mangled]
        if (cached != null) {
            recordInstArgs(cached.definition().ownTypeParams, args, useLoc)
            return cached
        }
        if (instDepth >= kMaxInstDepth) {
            nestsTooDeeply(useLoc, tpl.name)
            return null
        }
        // The definition: on the owner's definition (instances have none of their own).
        var defOwner: ClassSym? = owner
        if (owner != null && owner.isInstance()) defOwner = owner.genericDef
        val def = if (defOwner != null) defOwner.genericMethodDefs[tpl.name] else tpl.sym
        if (def == null) return null
        recordInstArgs(def.ownTypeParams, args, useLoc)

        val env = HashMap<String, SemType>()
        if (owner != null) {
            val ks = owner.typeEnv.keys()
            for (k in ks) {
                val v = owner.typeEnv[k]
                if (v != null) env[k] = v
            }
        }
        for (i in 0 until tpl.typeParams.size()) env[tpl.typeParams[i].name] = args[i]

        val savedEnv = typeEnv
        typeEnv = env
        instDepth++

        for (i in 0 until tpl.typeParams.size()) {
            val bnd = tpl.typeParams[i].bound
            if (bnd != null) {
                val saved = suppress
                suppress++
                val bt = resolveType(bnd, false)
                suppress = saved
                if (!bt.isError() && !assignable(args[i], bt)) {
                    error(useLoc, "type argument " + args[i].name() + " does not satisfy upper bound " + bt.name())
                }
            }
        }

        val saved = suppress
        suppress++
        val fn = declareFun(tpl, owner, def.irName, true)
        suppress = saved
        fn.typeEnv = env
        fn.ownTypeArgs = args
        fn.defFun = def
        funInstCache[mangled] = fn

        instDepth--
        typeEnv = savedEnv
        return fn
    }

    // Declares the definition of generic function / method `fd` (its own
    // type parameters as Param types).
    private fun declareGenericDef(fd: FunDecl, owner: ClassSym?): FunSym {
        val env = HashMap<String, SemType>()
        if (owner != null) {
            val ks = owner.typeEnv.keys()
            for (k in ks) {
                val v = owner.typeEnv[k]
                if (v != null) env[k] = v
            }
        }
        val tps = ArrayList<TypeParamSym>()
        val targs = ArrayList<SemType>()
        for (i in 0 until fd.typeParams.size()) {
            val tp = fd.typeParams[i]
            val sym = TypeParamSym(prog.allocId(), tp.name, i, tp.loc, tp.bound)
            tps.add(sym)
            val pt = tc.paramType(sym)
            targs.add(pt)
            env[tp.name] = pt
        }
        val savedEnv = typeEnv
        typeEnv = env
        resolveBounds(tps)
        val fn = declareFun(fd, owner, "", false)
        fn.typeEnv = env
        for (tp in tps) fn.ownTypeParams.add(tp)
        fn.ownTypeArgs = targs
        funInstCache[mangleInst(if (owner != null) owner.name + "." + fd.name else fd.name, targs)] = fn
        typeEnv = savedEnv
        return fn
    }

    // Bounds of type parameters (under the current typeEnv, which has them).
    // Only class and interface bounds make a parameter a known reference.
    private fun resolveBounds(tps: ArrayList<TypeParamSym>) {
        for (tp in tps) {
            val bn = tp.boundNode ?: continue
            val bt = resolveType(bn, false)
            if (bt.isKind(SemTypeKind.Class) && !bt.nullable) tp.bound = bt
        }
    }

    // `t` with the type parameters `ps` replaced by `args`.
    private fun subst(t: SemType, ps: ArrayList<TypeParamSym>, args: ArrayList<SemType>, loc: SourceLoc): SemType {
        when (t.kind) {
            SemTypeKind.Param -> {
                for (i in 0 until ps.size()) {
                    if (ps[i] === t.tp) {
                        val a = args[i]
                        return if (t.nullable) tc.nullable(a) else a
                    }
                }
                return t
            }
            SemTypeKind.Array -> {
                val e = subst(t.elem!!, ps, args, loc)
                if (e === t.elem) return t
                val r = tc.arrayOf(e)
                return if (t.nullable) tc.nullable(r) else r
            }
            SemTypeKind.Class -> {
                val c = t.cls!!
                if (c.genericDef == null) return t
                val nargs = ArrayList<SemType>()
                var same = true
                for (a in c.typeArgs) {
                    val na = subst(a, ps, args, loc)
                    if (na !== a) same = false
                    nargs.add(na)
                }
                if (same) return t
                val saved = suppress
                suppress++
                val inst = instantiateClass(c.genericTemplate!!, nargs, loc)
                suppress = saved
                if (inst == null) return tc.errorT
                val r = inst.type!!
                return if (t.nullable) tc.nullable(r) else r
            }
            else -> return t
        }
    }

    // A definition's type `t` as seen by instance class `c`.
    private fun substForClass(c: ClassSym, t: SemType, loc: SourceLoc): SemType =
        subst(t, c.genericDef!!.typeParams, c.typeArgs, loc)

    // A definition's type `t` as seen by instance function `fn`.
    private fun substForFun(fn: FunSym, t: SemType, loc: SourceLoc): SemType {
        val ps = ArrayList<TypeParamSym>()
        val args = ArrayList<SemType>()
        val own = fn.owner
        if (own != null && own.genericDef != null) {
            for (tp in own.genericDef!!.typeParams) ps.add(tp)
            for (a in own.typeArgs) args.add(a)
        }
        for (tp in fn.definition().ownTypeParams) ps.add(tp)
        for (a in fn.ownTypeArgs) args.add(a)
        return subst(t, ps, args, loc)
    }

    // --- Types ---

    private fun isTypeParamRef(tn: TypeNode): Boolean =
        tn.args.isEmpty() && typeEnv.containsKey(tn.name)

    private fun resolveType(tn: TypeNode, allowPrimArray: Boolean): SemType {
        val t = resolveBaseType(tn, allowPrimArray)
        if (t.isError()) return t
        if (!tn.nullable) return t
        if (t.isPrimitiveKind()) {
            error(tn.loc, "nullable type '" + t.name() + "?' is not supported yet (it would need boxing)")
            return tc.errorT
        }
        if (t.isUnit() || t.isNothing()) {
            error(tn.loc, "type '" + t.name() + "?' is not supported")
            return tc.errorT
        }
        markNullableUse(t)
        return tc.nullable(t)
    }

    private fun resolveBaseType(tn: TypeNode, allowPrimArray: Boolean): SemType {
        val n = tn.name
        val envT = typeEnv[n]
        if (envT != null) {
            if (!tn.args.isEmpty()) {
                error(tn.loc, "type parameter '" + n + "' does not take type arguments")
                return tc.errorT
            }
            return envT
        }
        if (n == "Array") {
            if (tn.args.size() != 1) {
                error(tn.loc, "'Array' needs one type argument")
                return tc.errorT
            }
            val a0 = tn.args[0]
            val fromTParam = isTypeParamRef(a0) && !a0.nullable
            val elem = resolveType(a0, false)
            if (elem.isError()) return elem
            if (elem.isNullablePrimitive()) {
                error(a0.loc, "'Array<" + elem.name() + ">' is not supported")
                return tc.errorT
            }
            if (elem.isPrimitiveKind() && !fromTParam && !allowPrimArray) {
                error(a0.loc, "'Array<" + elem.name() + ">' is not supported; use " + elem.name() + "Array")
                return tc.errorT
            }
            if (elem.isUnit() || elem.isNothing()) {
                error(a0.loc, "arrays of " + elem.name() + " are not supported")
                return tc.errorT
            }
            return tc.arrayOf(elem)
        }
        val gtpl = genericClassesByName[n]
        if (gtpl != null) {
            checkTopAccess(gtpl.loc.file, gtpl.isPrivate, gtpl.name, tn.loc)
            if (tn.args.size() != gtpl.typeParams.size()) {
                error(tn.loc, typeArgCountError(if (gtpl.isInterface) "interface" else "class", gtpl.name,
                    gtpl.typeParams.size(), tn.args.size()))
                return tc.errorT
            }
            val args = ArrayList<SemType>()
            for (a in tn.args) {
                val at = resolveType(a, false)
                if (!checkTypeArgValid(at, a.loc)) return tc.errorT
                args.add(at)
            }
            val inst = instantiateClass(gtpl, args, tn.loc) ?: return tc.errorT
            return inst.type!!
        }
        if (!tn.args.isEmpty()) {
            error(tn.loc, "type '" + n + "' does not take type arguments")
            return tc.errorT
        }
        return when (n) {
            "Int" -> tc.intT
            "Long" -> tc.longT
            "Double" -> tc.doubleT
            "Boolean" -> tc.boolT
            "Byte" -> tc.byteT
            "Char" -> tc.charT
            "Unit" -> tc.unitT
            "Nothing" -> tc.nothingT
            "String" -> tc.stringT
            "IntArray" -> tc.arrayOf(tc.intT)
            "LongArray" -> tc.arrayOf(tc.longT)
            "DoubleArray" -> tc.arrayOf(tc.doubleT)
            "BooleanArray" -> tc.arrayOf(tc.boolT)
            "ByteArray" -> tc.arrayOf(tc.byteT)
            "CharArray" -> tc.arrayOf(tc.charT)
            else -> {
                val c = classesByName[n]
                if (c != null) {
                    checkTopAccess(c.fileId, c.isPrivate, c.name, tn.loc)
                    c.type!!
                } else {
                    error(tn.loc, "unresolved type '" + n + "'")
                    tc.errorT
                }
            }
        }
    }

    private fun isSubtypeClass(sub: ClassSym, sup: ClassSym): Boolean {
        if (sub === sup) return true
        var p = sub.parent
        while (p != null) {
            if (p === sup) return true
            p = p.parent
        }
        if (sup.isInterface) {
            for (iface in sub.allInterfaces) {
                if (iface === sup) return true
            }
        }
        return false
    }

    private fun findProp(c: ClassSym, name: String): PropSym? {
        var cur: ClassSym? = c
        while (cur != null) {
            val p = cur.propsByName[name]
            if (p != null) return p
            cur = cur.parent
        }
        return null
    }

    private fun findMethod(c: ClassSym, name: String): FunSym? {
        var cur: ClassSym? = c
        while (cur != null) {
            val m = cur.methodsByName[name]
            if (m != null) return m
            cur = cur.parent
        }
        for (iface in c.allInterfaces) {
            val m = iface.methodsByName[name]
            if (m != null) return m
        }
        return null
    }

    private fun findGenericMethodOwner(c: ClassSym, name: String): ClassSym? {
        var cur: ClassSym? = c
        while (cur != null) {
            if (cur.genericMethods.containsKey(name)) return cur
            cur = cur.parent
        }
        return null
    }

    private fun assignable(from: SemType, to: SemType): Boolean {
        if (from === to || from.isError() || from.isNothing() || to.isError()) return true
        if (from.isKind(SemTypeKind.Null)) return to.nullable
        if (from.nullable && !to.nullable) return false
        val fb = tc.nonNull(from)
        val tb = tc.nonNull(to)
        if (fb === tb) return true
        if (fb.isKind(SemTypeKind.Class) && tb.isKind(SemTypeKind.Class)) {
            return isSubtypeClass(fb.cls!!, tb.cls!!)
        }
        if (fb.isParam() && !tb.isParam()) {
            val bound = fb.tp!!.bound
            if (bound != null) return assignable(bound, tb)
        }
        return false
    }

    private fun join(aIn: SemType, bIn: SemType): SemType? {
        var a = aIn
        var b = bIn
        if (a.isError() || b.isError()) return tc.errorT
        if (a.isNothing()) return b
        if (b.isNothing()) return a
        if (a === b) return a
        if (a.isKind(SemTypeKind.Null)) {
            val tmp = a
            a = b
            b = tmp
        }
        if (b.isKind(SemTypeKind.Null)) {
            if (a.isParam()) {
                markNullableUse(a)
                return tc.nullable(a)
            }
            return if (a.isRef()) tc.nullable(a) else null
        }
        if (a.isParam() && tc.nonNull(a) === tc.nonNull(b)) {
            return if (a.nullable) a else b
        }
        if (a.isRef() && b.isRef()) {
            val nul = a.nullable || b.nullable
            val ab = tc.nonNull(a)
            val bb = tc.nonNull(b)
            if (ab === bb) return if (nul) tc.nullable(ab) else ab
            if (ab.isKind(SemTypeKind.Class) && bb.isKind(SemTypeKind.Class)) {
                val ca = ab.cls!!
                val cb = bb.cls!!
                if (isSubtypeClass(ca, cb)) return if (nul) tc.nullable(bb) else bb
                if (isSubtypeClass(cb, ca)) return if (nul) tc.nullable(ab) else ab
                val ancestors = HashMap<ClassSym, String>()
                var p: ClassSym? = ca
                while (p != null) {
                    ancestors[p] = ""
                    p = p.parent
                }
                var q: ClassSym? = cb
                while (q != null) {
                    if (ancestors.containsKey(q)) {
                        val qt = q.type!!
                        return if (nul) tc.nullable(qt) else qt
                    }
                    q = q.parent
                }
                var commonIface: ClassSym? = null
                for (ia in ca.allInterfaces) {
                    if (isSubtypeClass(cb, ia)) {
                        val ci = commonIface
                        if (ci == null || isSubtypeClass(ia, ci)) commonIface = ia
                    }
                }
                val ci = commonIface
                if (ci != null) {
                    val cit = ci.type!!
                    return if (nul) tc.nullable(cit) else cit
                }
            }
        }
        return null
    }

    private fun narrowFact(f: Facts, v: VarSym, narrowed: SemType) {
        if (narrowed.isError() || narrowed.isNothing()) return
        val curT = f.find(v) ?: v.type
        if (narrowed !== curT && assignable(narrowed, curT)) f.set(v, narrowed)
    }

    private fun narrowNonNull(f: Facts, v: VarSym) {
        val curT = f.find(v) ?: v.type
        if (curT.nullable && !curT.isKind(SemTypeKind.Null)) f.set(v, tc.nonNull(curT))
    }

    private fun intersectFacts(a: Facts, b: Facts): Facts {
        val out = Facts()
        for (i in 0 until a.entries.size()) {
            val ea = a.entries[i]
            val tb = b.find(ea.v)
            if (tb != null) {
                val j = join(ea.t, tb)
                if (j != null && j !== ea.v.type) out.set(ea.v, j)
            }
        }
        return out
    }

    private fun newVar(name: String, type: SemType, isVal: Boolean, loc: SourceLoc): VarSym =
        VarSym(prog.allocId(), name, type, isVal, loc)

    // --- Declaration pass ---

    private fun declareAll() {
        for (decl in prog.file.classes) {
            val stdString = decl.name == "String" && prog.isStdlib(decl.loc.file)
            if (!stdString && (isBuiltinTypeName(decl.name) || isReservedIrTypeName(decl.name))) {
                error(decl.loc, "'" + decl.name + "' cannot be used as a class name")
                continue
            }
            if (!decl.typeParams.isEmpty()) {
                validateTypeParams(decl.typeParams)
                if (classesByName.containsKey(decl.name) || genericClassesByName.containsKey(decl.name)) {
                    error(decl.loc, "class '" + decl.name + "' is already declared")
                    continue
                }
                genericClassesByName[decl.name] = decl
                // The definition: checked and lowered once, with its
                // parameters as opaque types.
                val tps = ArrayList<TypeParamSym>()
                val targs = ArrayList<SemType>()
                for (i in 0 until decl.typeParams.size()) {
                    val tp = decl.typeParams[i]
                    val sym = TypeParamSym(prog.allocId(), tp.name, i, tp.loc, tp.bound)
                    tps.add(sym)
                    targs.add(tc.paramType(sym))
                }
                val def = ClassSym(
                    prog.allocId(), decl.name, formatDisplay(decl.name, targs), decl, decl, targs,
                    decl.isPrivate, decl.isInterface, decl.isOpen, decl.isAbstract,
                    decl.isSealed, decl.isEnum, decl.loc.file
                )
                def.genericDef = def
                for (i in 0 until tps.size()) {
                    def.typeParams.add(tps[i])
                    def.typeEnv[tps[i].name] = targs[i]
                }
                def.instKey = mangleInst(decl.name, targs)
                def.type = tc.classType(def)
                decl.sym = def
                prog.classes.add(def)
                classInstCache[def.instKey] = def
                continue
            }
            val c = ClassSym(
                prog.allocId(), decl.name, "", decl, null, ArrayList<SemType>(),
                decl.isPrivate, decl.isInterface, decl.isOpen, decl.isAbstract,
                decl.isSealed, decl.isEnum, decl.loc.file
            )
            c.instKey = "C." + decl.name
            decl.sym = c
            c.type = if (stdString) tc.stringT else tc.classType(c)
            if (stdString) prog.stringClass = c
            prog.classes.add(c)
            if (classesByName.containsKey(c.name) || genericClassesByName.containsKey(c.name)) {
                error(decl.loc, "class '" + c.name + "' is already declared")
            } else {
                classesByName[c.name] = c
            }
        }

        for (c in prog.classes) {
            if (!c.isGenericDef()) continue
            val savedEnv = typeEnv
            typeEnv = c.typeEnv
            resolveBounds(c.typeParams)
            typeEnv = savedEnv
        }

        // Sort globals by (file, line, col) via insertion sort (stable).
        val gDecls = ArrayList<GlobalDecl>()
        for (g in prog.file.globals) gDecls.add(g)
        for (i in 1 until gDecls.size()) {
            val key = gDecls[i]
            var j = i - 1
            while (j >= 0 && locLess(key.loc, gDecls[j].loc)) {
                gDecls[j + 1] = gDecls[j]
                j--
            }
            gDecls[j + 1] = key
        }
        for (gd in gDecls) {
            var gt: SemType? = null
            val tn = gd.typeNode
            if (tn != null) {
                val rt = resolveType(tn, false)
                if (rt.isUnit() || rt.isNothing()) {
                    error(tn.loc, "properties of type " + rt.name() + " are not supported")
                    gt = tc.errorT
                } else {
                    gt = rt
                }
            }
            val g = GlobalSym(
                prog.allocId(), gd.name, gt, gd.isVal, gd.isPrivate, gd.loc,
                prog.globals.size(), gd, null, 0, false
            )
            gd.sym = g
            prog.globals.add(g)
            if (globalsByName.containsKey(g.name)) error(gd.loc, "top-level property '" + g.name + "' is already declared")
            else globalsByName[g.name] = g
        }

        // Sort classes and functions together in source order.
        val items = ArrayList<DeclItem>()
        for (c in prog.file.classes) items.add(DeclItem(c.loc, c, null))
        for (f in prog.file.funs) items.add(DeclItem(f.loc, null, f))
        for (i in 1 until items.size()) {
            val key = items[i]
            var j = i - 1
            while (j >= 0 && locLess(key.loc, items[j].loc)) {
                items[j + 1] = items[j]
                j--
            }
            items[j + 1] = key
        }
        for (item in items) {
            val cd = item.cls
            if (cd != null) {
                val cs = cd.sym
                if (cs != null) declareClass(cs)
            } else {
                val fd = item.fn!!
                if (!fd.typeParams.isEmpty()) {
                    validateTypeParams(fd.typeParams)
                    if (fd.isExternal) error(fd.loc, "'external' functions cannot have type parameters")
                    if (fd.name == "__kit_init") error(fd.loc, "function name '__kit_init' is reserved for module initialization")
                    if (classesByName.containsKey(fd.name) || genericClassesByName.containsKey(fd.name)) {
                        error(fd.loc, "function '" + fd.name + "' conflicts with the constructor of class '" + fd.name + "'")
                    }
                    if (funsByName.containsKey(fd.name) || genericFunsByName.containsKey(fd.name)) {
                        error(fd.loc, "conflicting overloads: function '" + fd.name + "' is already declared " +
                            "(overloading is not supported yet)")
                    } else {
                        genericFunsByName[fd.name] = fd
                        declareGenericDef(fd, null)
                    }
                } else {
                    val fn = declareFun(fd, null, "", false)
                    if (fn.name == "__kit_init") error(fd.loc, "function name '__kit_init' is reserved for module initialization")
                    if (classesByName.containsKey(fn.name) || genericClassesByName.containsKey(fn.name)) {
                        error(fd.loc, "function '" + fn.name + "' conflicts with the constructor of class '" + fn.name + "'")
                    }
                    if (funsByName.containsKey(fn.name) || genericFunsByName.containsKey(fn.name)) {
                        error(fd.loc, "conflicting overloads: function '" + fn.name + "' is already declared " +
                            "(overloading is not supported yet)")
                    } else {
                        funsByName[fn.name] = fn
                    }
                }
            }
        }

        val seq = funsByName["stringEquals"]
        if (seq != null && prog.isStdlib(seq.fileId)) prog.stringEqualsFn = seq
        val sc = prog.stringClass
        if (sc != null) prog.stringPlusFn = sc.methodsByName["plus"]
    }

    // `inst`: a member of an instance (or an instance of a generic function):
    // signature only, not checked or lowered, and not `decl.sym`.
    private fun declareFun(decl: FunDecl, owner: ClassSym?, explicitIrName: String, inst: Boolean): FunSym {
        val irName = if (!explicitIrName.isEmpty()) explicitIrName
                     else if (!decl.nativeName.isEmpty()) decl.nativeName
                     else if (owner != null) owner.irBase() + "." + decl.name
                     else decl.name
        val fn = FunSym(
            prog.allocId(), decl.name, irName, decl, owner,
            false, false, decl.isExternal, decl.isPrivate,
            decl.isOpen || (owner != null && owner.isInterface),
            decl.isAbstract, decl.isOverride, decl.isFinal, decl.loc.file
        )
        if (decl.isExternal && !validIrIdent(irName))
            error(decl.loc, "invalid @Native symbol name '" + irName + "'")
        if (inst) {
            fn.isInstance = true
            instanceFuns.add(fn)
        } else {
            decl.sym = fn
        }
        if (owner != null) {
            fn.thisVar = newVar("this", owner.type!!, true, decl.loc)
            fn.typeEnv = owner.typeEnv
        }
        for (p in decl.params) {
            var t = resolveType(p.typeNode, false)
            if (t.isUnit() || t.isNothing()) {
                error(p.typeNode.loc, "parameters of type " + t.name() + " are not supported")
                t = tc.errorT
            }
            fn.params.add(newVar(p.name, t, true, p.loc))
        }
        val rt = decl.retType
        if (rt != null) fn.ret = resolveType(rt, false)
        else if (!decl.exprBody || decl.isExternal || decl.isAbstract) fn.ret = tc.unitT
        if (decl.isExternal || decl.isAbstract || inst) fn.state = CheckState.Done
        if (!inst) prog.funs.add(fn)
        return fn
    }

    private fun addProp(
        c: ClassSym, name: String, type: SemType?, isVal: Boolean,
        isPrivate: Boolean, loc: SourceLoc, decl: PropertyDecl?
    ): PropSym {
        val p = PropSym(name, type, isVal, isPrivate, loc, c, c.props.size(), decl)
        c.props.add(p)
        if (c.propsByName.containsKey(name)) {
            error(loc, "property '" + name + "' is already declared in class '" + c.name + "'")
        } else {
            c.propsByName[name] = p
        }
        return p
    }

    private fun declareClass(c: ClassSym) {
        val savedEnv = typeEnv
        val savedSuppress = suppress
        typeEnv = c.typeEnv
        suppress = if (c.isInstance()) 1 else 0
        declareClassInner(c)
        typeEnv = savedEnv
        suppress = savedSuppress
    }

    private fun declareClassInner(c: ClassSym) {
        val decl = c.decl
        val inst = c.isInstance()
        if (!c.isInterface) {
            val ctor = FunSym(
                prog.allocId(), c.name, c.irBase() + ".init", null, c,
                true, false, false, c.isPrivate, false, false, false, false, c.fileId
            )
            ctor.ret = c.type
            ctor.thisVar = newVar("this", c.type!!, true, decl.loc)
            ctor.typeEnv = c.typeEnv
            c.ctor = ctor
            if (inst) {
                ctor.isInstance = true
                ctor.state = CheckState.Done
            } else {
                prog.funs.add(ctor)
            }
            if (c.isEnum) {
                addProp(c, "name", tc.stringT, true, false, decl.loc, null)
                addProp(c, "ordinal", tc.intT, true, false, decl.loc, null)
            }
            val pnames = HashMap<String, String>()
            for (param in decl.params) {
                var t = resolveType(param.typeNode, false)
                if (t.isUnit() || t.isNothing()) {
                    error(param.typeNode.loc, "parameters of type " + t.name() + " are not supported")
                    t = tc.errorT
                }
                if (pnames.containsKey(param.name)) error(param.loc, "conflicting declarations: parameter '" + param.name + "' is already declared")
                else pnames[param.name] = ""
                ctor.params.add(newVar(param.name, t, true, param.loc))
                if (param.kind != CtorParamKind.Plain) {
                    addProp(c, param.name, t, param.kind == CtorParamKind.Val, param.isPrivate, param.loc, null)
                }
            }
            if (c.isInheritable()) {
                val ib = FunSym(
                    prog.allocId(), c.name + ".__init_body", c.irBase() + ".__init_body", null, c,
                    false, true, false, false, false, false, false, false, c.fileId
                )
                ib.ret = tc.unitT
                ib.thisVar = ctor.thisVar
                for (p in ctor.params) ib.params.add(p)
                ib.state = CheckState.Done
                c.initBody = ib
                if (inst) ib.isInstance = true
                else prog.funs.add(ib)
            }
        }
        for (m in decl.members) {
            if (m.kind == ClassMemberKind.Property) {
                val pd = m.prop!!
                var t: SemType? = null
                val ptn = pd.typeNode
                if (ptn != null) {
                    val rt = resolveType(ptn, false)
                    if (rt.isUnit() || rt.isNothing()) {
                        error(ptn.loc, "properties of type " + rt.name() + " are not supported")
                        t = tc.errorT
                    } else {
                        t = rt
                    }
                }
                addProp(c, pd.name, t, pd.isVal, pd.isPrivate, pd.loc, pd)
            } else if (m.kind == ClassMemberKind.Method) {
                val md = m.method!!
                if (!md.typeParams.isEmpty()) {
                    validateTypeParams(md.typeParams)
                    if (c.isInterface || md.isOpen || md.isAbstract || md.isOverride) {
                        error(md.loc, "virtual or interface methods cannot declare their own type parameters")
                        continue
                    }
                    if (md.name == "init") error(md.loc, "a method cannot be named 'init' in kit (the name is used by the constructor)")
                    if (c.methodsByName.containsKey(md.name) || c.genericMethods.containsKey(md.name)) {
                        error(md.loc, "conflicting overloads: method '" + md.name + "' is already declared in class '" +
                            c.prettyName() + "' (overloading is not supported yet)")
                    } else {
                        c.genericMethods[md.name] = md
                        if (!inst) c.genericMethodDefs[md.name] = declareGenericDef(md, c)
                    }
                    continue
                }
                val fn = declareFun(md, c, if (inst) c.irBase() + "." + md.name else "", inst)
                c.declaredFuns.add(fn)
                if (fn.name == "init") error(md.loc, "a method cannot be named 'init' in kit (the name is used by the constructor)")
                if (c.methodsByName.containsKey(fn.name) || c.genericMethods.containsKey(fn.name)) {
                    error(md.loc, "conflicting overloads: method '" + fn.name + "' is already declared in class '" +
                        c.prettyName() + "' (overloading is not supported yet)")
                } else {
                    c.methods.add(fn)
                    c.methodsByName[fn.name] = fn
                }
            }
        }
        if (c.isEnum) {
            for (i in 0 until decl.enumEntries.size()) {
                val entry = decl.enumEntries[i]
                if (entry.name == "entries") {
                    error(entry.loc, "enum entry cannot be named 'entries' (reserved for the entries array)")
                    continue
                }
                val g = GlobalSym(
                    prog.allocId(), c.name + "." + entry.name, c.type, true, c.isPrivate,
                    entry.loc, prog.globals.size(), null, c, i, false
                )
                g.state = CheckState.Done
                prog.globals.add(g)
                c.enumEntries.add(g)
                if (c.enumEntriesByName.containsKey(entry.name)) {
                    error(entry.loc, "enum entry '" + entry.name + "' is already declared in enum class '" + c.name + "'")
                } else {
                    c.enumEntriesByName[entry.name] = g
                }
            }
            val eg = GlobalSym(
                prog.allocId(), c.name + ".entries", tc.arrayOf(c.type!!), true, c.isPrivate,
                decl.loc, prog.globals.size(), null, c, 0, true
            )
            eg.state = CheckState.Done
            prog.globals.add(eg)
            c.entriesGlobal = eg
        }
    }

    // --- Hierarchy & Vtables ---

    private fun resolveSupertypesFor(c: ClassSym) {
        if (c.supertypesResolved) return
        val saved = suppress
        suppress = if (c.isInstance()) 1 else 0
        resolveSupertypesInner(c)
        suppress = saved
    }

    private fun resolveSupertypesInner(c: ClassSym) {
        c.supertypesResolved = true
        val savedEnv = typeEnv
        typeEnv = c.typeEnv
        val seenIfaces = HashMap<ClassSym, String>()
        for (st in c.decl.supertypes) {
            var sup: ClassSym? = null
            val gtpl = genericClassesByName[st.name]
            if (gtpl != null) {
                checkTopAccess(gtpl.loc.file, gtpl.isPrivate, gtpl.name, st.loc)
                if (st.typeArgs.size() != gtpl.typeParams.size()) {
                    error(st.loc, typeArgCountError(if (gtpl.isInterface) "interface" else "class", gtpl.name,
                        gtpl.typeParams.size(), st.typeArgs.size()))
                    continue
                }
                val targs = ArrayList<SemType>()
                var ok = true
                for (ta in st.typeArgs) {
                    val at = resolveType(ta, false)
                    if (!checkTypeArgValid(at, ta.loc)) {
                        ok = false
                        break
                    }
                    targs.add(at)
                }
                if (!ok) continue
                sup = instantiateClass(gtpl, targs, st.loc)
            } else {
                val found = classesByName[st.name]
                if (found != null) {
                    if (!st.typeArgs.isEmpty()) {
                        error(st.loc, "type '" + st.name + "' does not take type arguments")
                        continue
                    }
                    checkTopAccess(found.fileId, found.isPrivate, found.name, st.loc)
                    sup = found
                } else {
                    error(st.loc, "unresolved supertype '" + st.name + "'")
                    continue
                }
            }
            if (sup == null) continue
            if (sup === c) {
                error(st.loc, "type '" + c.prettyName() + "' cannot inherit from itself")
                continue
            }
            if (sup.isInterface) {
                if (st.hasCtorCall) error(st.loc, "interface '" + sup.prettyName() + "' does not have a constructor")
                if (seenIfaces.containsKey(sup)) {
                    error(st.loc, "type '" + c.prettyName() + "' lists interface '" + sup.prettyName() + "' more than once")
                    continue
                }
                seenIfaces[sup] = ""
                c.interfaces.add(sup)
                if (sup.isSealed) sup.sealedSubclasses.add(c)
            } else {
                if (c.isInterface) {
                    error(st.loc, "interface '" + c.prettyName() + "' cannot extend class '" + sup.prettyName() + "'")
                    continue
                }
                if (c.isEnum) {
                    error(st.loc, "enum class '" + c.prettyName() + "' cannot extend class '" + sup.prettyName() + "'")
                    continue
                }
                if (c.parent != null) {
                    error(st.loc, "class '" + c.prettyName() + "' cannot inherit from multiple classes")
                    continue
                }
                if (!sup.isInheritable()) {
                    error(st.loc, "cannot inherit from final class '" + sup.prettyName() + "'")
                    continue
                }
                if (!st.hasCtorCall) error(st.loc, "superclass '" + sup.prettyName() + "' must be initialized with '()'")
                c.parent = sup
                c.superArgs = st.ctorArgs
                if (sup.isSealed) sup.sealedSubclasses.add(c)
            }
        }
        typeEnv = savedEnv
    }

    private fun checkSigMatch(subFn: FunSym, baseFn: FunSym, baseName: String) {
        if (subFn.params.size() != baseFn.params.size()) {
            error(subFn.decl!!.loc, "'" + subFn.name + "' overrides '" + baseName + "." + baseFn.name + "' with a different parameter count")
            return
        }
        for (i in 0 until subFn.params.size()) {
            if (subFn.params[i].type !== baseFn.params[i].type) {
                error(subFn.params[i].loc, "parameter type mismatch in override '" + subFn.name + "'")
            }
        }
        val sr = subFn.ret
        val br = baseFn.ret
        if (sr == null && br != null) {
            subFn.ret = br
        } else if (sr != null && br != null && sr !== br) {
            error(subFn.decl!!.loc, "return type of '" + subFn.name + "' is " + sr.name() + ", expected " + br.name())
        }
    }

    private fun hasIfaceCycle(cur: ClassSym, target: ClassSym, seen: HashMap<ClassSym, String>): Boolean {
        if (cur === target) return true
        if (seen.containsKey(cur)) return false
        seen[cur] = ""
        for (si in cur.interfaces) {
            if (hasIfaceCycle(si, target, seen)) return true
        }
        return false
    }

    private fun resolveHierarchyOne(c: ClassSym) {
        if (c.hierarchyResolved) return
        val saved = suppress
        suppress = if (c.isInstance()) 1 else 0
        resolveHierarchyInner(c)
        suppress = saved
    }

    private fun resolveHierarchyInner(c: ClassSym) {
        c.hierarchyResolved = true
        resolveSupertypesFor(c)

        val par0 = c.parent
        if (par0 != null) {
            val seen = HashMap<ClassSym, String>()
            seen[c] = ""
            var p: ClassSym? = par0
            while (p != null) {
                if (seen.containsKey(p)) {
                    error(c.decl.loc, "inheritance cycle involving class '" + c.prettyName() + "'")
                    c.parent = null
                    c.superArgs = null
                    break
                }
                seen[p] = ""
                p = p.parent
            }
        }
        if (c.isInterface) {
            var idx = 0
            while (idx < c.interfaces.size()) {
                val seen = HashMap<ClassSym, String>()
                if (hasIfaceCycle(c.interfaces[idx], c, seen)) {
                    error(c.decl.loc, "inheritance cycle involving interface '" + c.prettyName() + "'")
                    c.interfaces.removeAt(idx)
                } else {
                    idx++
                }
            }
        }

        val par = c.parent
        if (par != null) resolveHierarchyOne(par)
        for (iface in c.interfaces) resolveHierarchyOne(iface)

        val seenAll = HashMap<ClassSym, String>()
        if (par != null) {
            for (iface in par.allInterfaces) {
                if (!seenAll.containsKey(iface)) {
                    seenAll[iface] = ""
                    c.allInterfaces.add(iface)
                }
            }
        }
        for (iface in c.interfaces) {
            if (!seenAll.containsKey(iface)) {
                seenAll[iface] = ""
                c.allInterfaces.add(iface)
            }
            for (si in iface.allInterfaces) {
                if (!seenAll.containsKey(si)) {
                    seenAll[si] = ""
                    c.allInterfaces.add(si)
                }
            }
        }

        if (par != null) {
            for (p in c.props) {
                val inh = findProp(par, p.name)
                if (inh != null) error(p.loc, "property '" + p.name + "' hides property of superclass '" + inh.owner.prettyName() + "'")
            }
            for (vs in par.vtable) {
                val copy = VSlotSym(vs.name, vs.decl, vs.impl)
                c.vtable.add(copy)
                c.vtableByName[copy.name] = copy
            }
        }

        for (fn in c.declaredFuns) {
            val md = fn.decl!!
            if (c.isInterface) {
                if (fn.isPrivate) error(md.loc, "private methods in interfaces are not supported yet")
                if (fn.isFinal) error(md.loc, "'final' is not allowed on interface methods")
                var superIm: FunSym? = null
                for (si in c.allInterfaces) {
                    val found = si.methodsByName[fn.name]
                    if (found != null) {
                        superIm = found
                        checkSigMatch(fn, found, si.prettyName())
                    }
                }
                if (superIm != null && !fn.isOverride) {
                    error(md.loc, "'" + fn.name + "' hides member of super-interface and needs 'override'")
                }
                if (superIm == null && fn.isOverride) error(md.loc, "'" + fn.name + "' overrides nothing")
                if (superIm == null) {
                    val slot = VSlotSym(fn.name, fn, fn)
                    c.vtable.add(slot)
                    c.vtableByName[fn.name] = slot
                }
                continue
            }

            if (fn.isAbstract && !c.isAbstract && !c.isSealed) {
                error(md.loc, "abstract method '" + fn.name + "' cannot be declared in non-abstract class '" + c.prettyName() + "'")
            }
            if (fn.isOpen && !c.isInheritable()) {
                error(md.loc, "'open' method '" + fn.name + "' has no effect in final class '" + c.prettyName() + "'")
            }
            if (fn.isPrivate && (fn.isOpen || fn.isAbstract || fn.isOverride)) {
                error(md.loc, "method '" + fn.name + "' cannot be both 'private' and virtual/overriding")
            }
            if (fn.isFinal && !fn.isOverride) {
                error(md.loc, "'final' is only allowed on 'override' methods")
            }

            var parentM: FunSym? = null
            var p: ClassSym? = c.parent
            while (p != null) {
                val found = p.methodsByName[fn.name]
                if (found != null) {
                    parentM = found
                    break
                }
                p = p.parent
            }
            val ifaceMs = ArrayList<FunSym>()
            for (iface in c.allInterfaces) {
                val found = iface.methodsByName[fn.name]
                if (found != null) ifaceMs.add(found)
            }
            var overridesSomething = false
            if (parentM != null) {
                overridesSomething = true
                if (!parentM.isVirtual() || parentM.isFinal) {
                    error(md.loc, "cannot override final method '" + parentM.owner!!.prettyName() + "." + fn.name + "'")
                } else {
                    if (!fn.isOverride) error(md.loc, "'" + fn.name + "' needs 'override'")
                    checkSigMatch(fn, parentM, parentM.owner!!.prettyName())
                }
            }
            for (im in ifaceMs) {
                overridesSomething = true
                if (!fn.isOverride) error(md.loc, "'" + fn.name + "' implements interface method and needs 'override'")
                checkSigMatch(fn, im, im.owner!!.prettyName())
            }
            if (fn.isOverride && !overridesSomething) error(md.loc, "'" + fn.name + "' overrides nothing")
            if (fn.isOverride && !fn.isFinal && c.isInheritable()) fn.isOpen = true

            val existing = c.vtableByName[fn.name]
            if (existing != null) {
                existing.impl = fn
            } else if (fn.isVirtual()) {
                val slot = VSlotSym(fn.name, fn, fn)
                c.vtable.add(slot)
                c.vtableByName[fn.name] = slot
            }
        }

        if (!c.isInterface && !c.isAbstract && !c.isSealed) {
            for (vs in c.vtable) {
                if (vs.impl.isAbstract) {
                    error(c.decl.loc, "class '" + c.prettyName() + "' does not implement abstract method '" + vs.name + "'")
                }
            }
            for (iface in c.allInterfaces) {
                for (ivs in iface.vtable) {
                    val imp = findMethod(c, ivs.name)
                    if (imp == null || imp.isAbstract) {
                        error(c.decl.loc, "class '" + c.prettyName() + "' does not implement '" + iface.prettyName() + "." + ivs.name + "'")
                    }
                }
            }
        }
    }

    private fun resolveHierarchy() {
        var i = 0
        while (i < prog.classes.size()) {
            resolveSupertypesFor(prog.classes[i])
            i++
        }
        i = 0
        while (i < prog.classes.size()) {
            resolveHierarchyOne(prog.classes[i])
            i++
        }
        i = 0
        while (i < instanceClasses.size()) {
            resolveSupertypesFor(instanceClasses[i])
            resolveHierarchyOne(instanceClasses[i])
            i++
        }
    }

    private fun verifyInferredOverrideReturns() {
        for (c in prog.classes) {
            if (c.isInterface) continue
            for (vs in c.vtable) {
                val dr = vs.decl.ret
                val ir = vs.impl.ret
                if (vs.decl !== vs.impl && dr != null && ir != null && !dr.isError() && !ir.isError() && dr !== ir) {
                    error(vs.impl.decl!!.loc, "return type of '" + vs.impl.name + "' is " + ir.name() + ", expected " + dr.name())
                }
            }
            for (iface in c.allInterfaces) {
                for (ivs in iface.vtable) {
                    val imp = findMethod(c, ivs.name)
                    if (imp != null && imp !== ivs.decl && imp.owner === c) {
                        val dr = ivs.decl.ret
                        val ir = imp.ret
                        if (dr != null && ir != null && !dr.isError() && !ir.isError() && dr !== ir) {
                            error(imp.decl!!.loc, "return type of '" + imp.name + "' is " + ir.name() + ", expected " + dr.name())
                        }
                    }
                }
            }
        }
    }

    private fun checkEnumEntries() {
        for (c in prog.classes) {
            if (!c.isEnum) continue
            val ctor = c.ctor!!
            for (entry in c.decl.enumEntries) {
                val st = FnState(null)
                st.globalInitialized = 0
                val saved = cur
                cur = st
                pushScope()
                checkArgsList(entry.loc, entry.args, ctor.params, c.name, c.type!!)
                popScope()
                cur = saved
            }
        }
    }

    private fun checkGlobal(g: GlobalSym) {
        g.state = CheckState.InProgress
        val savedSuppress = suppress
        suppress = 0
        val savedEnv = typeEnv
        typeEnv = HashMap<String, SemType>()
        val st = FnState(null)
        st.globalInitialized = g.index
        val saved = cur
        cur = st
        pushScope()
        val gd = g.decl!!
        val declared = if (gd.typeNode != null) g.type else null
        val t = checkExpr(gd.init, declared, true)
        if (declared != null) {
            require(gd.init, declared)
        } else {
            var inf = inferDeclType(t, gd.loc, "the type of property", gd.name)
            if (inf.isUnit() || inf.isNothing()) {
                if (inf.isUnit()) error(gd.loc, "properties of type Unit are not supported")
                inf = tc.errorT
            }
            g.type = inf
        }
        popScope()
        cur = saved
        typeEnv = savedEnv
        suppress = savedSuppress
        g.state = CheckState.Done
    }

    private fun ensureGlobalType(g: GlobalSym, loc: SourceLoc): SemType {
        val gt = g.type
        if (gt != null) return gt
        if (g.state == CheckState.Pending && inferDepth < kMaxInferDepth) {
            inferDepth++
            val saved = allowIntToDouble
            allowIntToDouble = false
            checkGlobal(g)
            allowIntToDouble = saved
            inferDepth--
        }
        val gt2 = g.type
        if (gt2 != null) return gt2
        error(loc, "cannot infer the type of property '" + g.name + "'")
        return tc.errorT
    }

    private fun checkFunction(fn: FunSym) {
        fn.state = CheckState.InProgress
        val savedSuppress = suppress
        suppress = 0
        val savedEnv = typeEnv
        val own = fn.owner
        typeEnv = if (!fn.typeEnv.isEmpty()) fn.typeEnv else if (own != null) own.typeEnv else HashMap<String, SemType>()
        val st = FnState(fn)
        val saved = cur
        cur = st
        pushScope()
        if (fn.isCtor) {
            val declParams = fn.owner!!.decl.params
            for (i in 0 until fn.params.size()) {
                if (declParams[i].kind == CtorParamKind.Plain) {
                    val sc = st.scopes[st.scopes.size() - 1]
                    if (!sc.containsKey(fn.params[i].name)) sc[fn.params[i].name] = fn.params[i]
                }
            }
            checkCtorBody(fn)
        } else {
            for (p in fn.params) declareLocal(p)
            val decl = fn.decl!!
            if (decl.exprBody) {
                val b = decl.body!!
                val t = checkExpr(b, fn.ret, true)
                val r = fn.ret
                if (r == null) fn.ret = inferDeclType(t, decl.loc, "the return type of", fn.name)
                else require(b, r)
            } else {
                val body = decl.body as BlockExpr
                val t = checkBlock(body, null, false, true)
                val r = fn.ret!!
                if (!r.isUnit() && !r.isError() && !t.isNothing()) {
                    error(body.rbrace, "missing 'return' in function '" + fn.name + "' with return type " + r.name())
                }
            }
        }
        popScope()
        cur = saved
        typeEnv = savedEnv
        suppress = savedSuppress
        fn.state = CheckState.Done
    }

    private fun inferDeclType(t: SemType, loc: SourceLoc, what: String, name: String): SemType {
        if (t.isKind(SemTypeKind.Range)) return tc.errorT
        if (t.isKind(SemTypeKind.Null)) {
            error(loc, "cannot infer " + what + " '" + name + "' from 'null'")
            return tc.errorT
        }
        return t
    }

    private fun checkCtorBody(fn: FunSym) {
        val c = fn.owner!!
        val par = c.parent
        val sargs = c.superArgs
        if (par != null && sargs != null) {
            val st = FnState(null)
            val saved = cur
            cur = st
            pushScope()
            val sc = st.scopes[st.scopes.size() - 1]
            for (p in fn.params) if (!sc.containsKey(p.name)) sc[p.name] = p
            checkArgsList(c.decl.loc, sargs, par.ctor!!.params, par.prettyName(), par.type!!)
            popScope()
            cur = saved
        }
        var initialized = 0
        while (initialized < c.props.size() && c.props[initialized].decl == null) initialized++
        cur!!.ctorInitialized = initialized
        for (m in c.decl.members) {
            if (m.kind == ClassMemberKind.Property) {
                val pd = m.prop!!
                var prop: PropSym? = null
                for (p in c.props) if (p.decl === pd) prop = p
                val ps = prop!!
                val declared = if (pd.typeNode != null) ps.type else null
                val t = checkExpr(pd.init, declared, true)
                if (declared != null) {
                    require(pd.init, declared)
                } else {
                    var inf = inferDeclType(t, pd.loc, "the type of property", pd.name)
                    if (inf.isUnit() || inf.isNothing()) {
                        if (inf.isUnit()) error(pd.loc, "properties of type Unit are not supported")
                        inf = tc.errorT
                    }
                    ps.type = inf
                }
                cur!!.ctorInitialized = ps.index + 1
            } else if (m.kind == ClassMemberKind.Init) {
                checkBlock(m.initBlock!!, null, false, true)
            }
        }
        for (p in c.props) if (p.type == null) p.type = tc.errorT
    }

    // --- Scopes ---

    private fun pushScope() {
        cur!!.scopes.add(HashMap<String, VarSym>())
    }

    private fun popScope() {
        cur!!.scopes.pop()
    }

    private fun declareLocal(v: VarSym) {
        val sc = cur!!.scopes[cur!!.scopes.size() - 1]
        if (sc.containsKey(v.name)) error(v.loc, "conflicting declarations: '" + v.name + "' is already declared in this scope")
        else sc[v.name] = v
    }

    private fun lookupLocal(name: String): VarSym? {
        val st = cur ?: return null
        var i = st.scopes.size() - 1
        while (i >= 0) {
            val found = st.scopes[i][name]
            if (found != null) return found
            i--
        }
        return null
    }

    // --- Helpers ---

    private fun require(e: Expr, want: SemType): Boolean {
        val t = e.type!!
        if (assignable(t, want)) return true
        if (t.isKind(SemTypeKind.Null)) error(startOf(e), "null cannot be a value of the non-null type " + want.name())
        else error(startOf(e), "type mismatch: expected " + want.name() + ", found " + t.name())
        return false
    }

    private fun checkCond(e: Expr) {
        checkExpr(e, tc.boolT, true)
        require(e, tc.boolT)
    }

    private fun localOf(e: Expr): VarSym? = if (e is NameExpr) e.sym else null

    private fun checkCondFlow(e: Expr): Flow {
        if (e is UnaryExpr && e.op == UnaryOp.Not) {
            val fl = checkCondFlow(e.operand)
            e.mutates = e.operand.mutates
            e.type = checkNotType(e)
            return Flow(fl.f, fl.t)
        }
        if (e is BinaryExpr && (e.op == BinaryOp.AndAnd || e.op == BinaryOp.OrOr)) {
            val isAnd = e.op == BinaryOp.AndAnd
            val l = checkCondFlow(e.lhs)
            require(e.lhs, tc.boolT)
            cur!!.facts = if (isAnd) l.t.copy() else l.f.copy()
            val r = checkCondFlow(e.rhs)
            require(e.rhs, tc.boolT)
            e.mutates = e.lhs.mutates || e.rhs.mutates
            e.type = logicType(e)
            return if (isAnd) Flow(r.t, intersectFacts(l.f, r.f))
                   else Flow(intersectFacts(l.t, r.t), r.f)
        }
        checkCond(e)
        val ft = cur!!.facts.copy()
        val ff = cur!!.facts.copy()
        if (e is BinaryExpr && isEquality(e.op)) {
            var other: Expr? = null
            if (e.rhs is NullLitExpr) other = e.lhs
            else if (e.lhs is NullLitExpr) other = e.rhs
            val v = if (other != null) localOf(other) else null
            if (v != null) {
                val eq = e.op == BinaryOp.Eq || e.op == BinaryOp.Identical
                narrowNonNull(if (eq) ff else ft, v)
            }
        } else if (e is IsExpr) {
            val v = localOf(e.operand)
            val tt = e.targetType
            if (v != null && tt != null && !tt.isError() && !tt.nullable) {
                narrowFact(if (e.negated) ff else ft, v, tt)
            }
        }
        return Flow(ft, ff)
    }

    private fun checkNotType(u: UnaryExpr): SemType {
        val t = u.operand.type!!
        if (t.isError()) return tc.errorT
        if (t.isNothing()) return tc.nothingT
        if (!t.isKind(SemTypeKind.Boolean)) {
            error(u.loc, "operator '!' cannot be applied to " + t.name())
            return tc.errorT
        }
        return t
    }

    private fun logicType(b: BinaryExpr): SemType {
        val lt = b.lhs.type!!
        val rt = b.rhs.type!!
        if (lt.isError()) return tc.errorT
        if (lt.isNothing()) return tc.nothingT
        if (rt.isError()) return tc.errorT
        return tc.boolT
    }

    private fun checkLiteralOperand(e: Expr, other: SemType?): SemType {
        if (isPlainIntLit(e) && other != null && other.isKind(SemTypeKind.Double)) {
            allowIntToDouble = true
            val t = checkExpr(e, other, true)
            allowIntToDouble = false
            return t
        }
        val hint = if (other != null && (other.isNumeric() || other.isKind(SemTypeKind.Byte))) other else null
        return checkExpr(e, hint, true)
    }

    private fun checkOperands(lhs: Expr, rhs: Expr): Pair<SemType, SemType> {
        if (isPlainIntLit(lhs) && !isPlainIntLit(rhs)) {
            val rt = checkExpr(rhs, null, true)
            val lt = checkLiteralOperand(lhs, rt)
            return Pair(lt, rt)
        }
        val lt = checkExpr(lhs, null, true)
        val rt = checkLiteralOperand(rhs, lt)
        return Pair(lt, rt)
    }

    private fun poisoned2(a: SemType, b: SemType): SemType? {
        if (a.isError() || b.isError()) return tc.errorT
        if (a.isNothing() || b.isNothing()) return tc.nothingT
        return null
    }

    private fun unify(a: SemType, b: SemType, loc: SourceLoc, what: String): SemType {
        val j = join(a, b)
        if (j != null) {
            if (j.isNullablePrimitive()) {
                error(loc, "the " + what + " expression would have type " + j.name() + "; nullable " +
                    tc.nonNull(j).name() + " is not supported yet (it would need boxing)")
                return tc.errorT
            }
            return j
        }
        if ((a.isKind(SemTypeKind.Null) && b.isPrimitiveKind()) || (b.isKind(SemTypeKind.Null) && a.isPrimitiveKind())) {
            val prim = if (a.isKind(SemTypeKind.Null)) b else a
            error(loc, "the " + what + " expression would have type " + prim.name() + "?; nullable " + prim.name() +
                " is not supported yet (it would need boxing)")
            return tc.errorT
        }
        error(loc, "incompatible types in " + what + " branches: " + a.name() + " and " + b.name())
        return tc.errorT
    }

    private fun nullableReceiverError(loc: SourceLoc, t: SemType) {
        error(loc, "only safe (?.) or non-null asserted (!!.) calls are allowed on a nullable " +
            "receiver of type " + t.name())
    }

    // --- Expressions ---

    private fun checkExpr(e: Expr, expected: SemType?, used: Boolean): SemType {
        val allowNp = allowNullablePrim || !used
        allowNullablePrim = false
        val t = checkInner(e, expected, used, allowNp)
        e.type = t
        return t
    }

    private fun checkInner(e: Expr, expected: SemType?, used: Boolean, allowNp: Boolean): SemType = when (e) {
        is IntLitExpr -> checkIntLit(e, expected)
        is DoubleLitExpr -> tc.doubleT
        is BoolLitExpr -> tc.boolT
        is StringLitExpr -> tc.stringT
        is CharLitExpr -> tc.charT
        is NullLitExpr -> tc.nullT
        is ThisExpr -> {
            val fn = cur!!.fn
            val tv = if (fn != null) fn.thisVar else null
            if (tv == null) {
                error(e.loc, "'this' is not defined in this context")
                tc.errorT
            } else {
                e.sym = tv
                tv.type
            }
        }
        is SuperExpr -> {
            error(e.loc, "'super' can only be used to call a superclass method")
            tc.errorT
        }
        is NameExpr -> checkName(e)
        is UnaryExpr -> checkUnary(e, expected)
        is BinaryExpr -> checkBinary(e)
        is IncDecExpr -> checkIncDec(e)
        is CallExpr -> checkCall(e, expected)
        is MemberCallExpr -> checkMemberCall(e, allowNp)
        is MemberExpr -> checkMember(e, allowNp)
        is IndexExpr -> checkIndex(e)
        is NotNullExpr -> checkNotNull(e, expected)
        is ElvisExpr -> checkElvis(e, expected)
        is IsExpr -> checkIs(e)
        is CastExpr -> checkCast(e)
        is RangeExpr -> {
            checkRange(e, true)
            error(e.loc, "ranges can only be used in 'for' loops and 'in' checks")
            tc.errorT
        }
        is IfExpr -> checkIf(e, expected, used)
        is WhenExpr -> checkWhen(e, expected, used)
        is BlockExpr -> checkBlock(e, expected, used, true)
        is ReturnExpr -> checkReturn(e)
        is BreakExpr -> {
            val st = cur!!
            if (st.loops.isEmpty()) error(e.loc, "'break' is not allowed outside a loop")
            else st.loops[st.loops.size() - 1].hasBreak = true
            tc.nothingT
        }
        is ContinueExpr -> {
            val st = cur!!
            if (st.loops.isEmpty()) error(e.loc, "'continue' is not allowed outside a loop")
            else st.loops[st.loops.size() - 1].hasContinue = true
            tc.nothingT
        }
    }

    private fun checkIntLit(lit: IntLitExpr, expected: SemType?): SemType {
        val mag = lit.magnitude
        val limit32 = if (lit.negative) 2147483648L else 2147483647L
        val limit64 = if (lit.negative) -9223372036854775807L - 1L else 9223372036854775807L
        if (lit.longSuffix) {
            if (unsignedGreater(mag, limit64)) {
                error(lit.loc, "integer literal " + intLitText(lit) + " is out of range for Long")
                return tc.errorT
            }
            return tc.longT
        }
        if (expected != null && expected.isKind(SemTypeKind.Double) && allowIntToDouble) return tc.doubleT
        if (expected != null && expected.isKind(SemTypeKind.Byte) && !expected.nullable) {
            if (unsignedGreater(mag, if (lit.negative) 128L else 127L)) {
                error(lit.loc, "integer literal " + intLitText(lit) + " is out of range for Byte")
                return tc.errorT
            }
            return tc.byteT
        }
        val wantLong = expected != null && expected.isKind(SemTypeKind.Long)
        val wantInt = expected != null && expected.isKind(SemTypeKind.Int)
        if (!wantLong && !unsignedGreater(mag, limit32)) return tc.intT
        if (wantInt) {
            error(lit.loc, "integer literal " + intLitText(lit) + " is out of range for Int")
            return tc.errorT
        }
        if (unsignedGreater(mag, limit64)) {
            error(lit.loc, "integer literal " + intLitText(lit) + " is out of range for Long")
            return tc.errorT
        }
        return tc.longT
    }

    private fun checkPropInitialized(p: PropSym, loc: SourceLoc) {
        val fn = cur!!.fn
        if (fn != null && fn.isCtor && p.owner === fn.owner && p.index >= cur!!.ctorInitialized) {
            error(loc, "property '" + p.name + "' must be initialized before it is used")
        }
    }

    private fun checkGlobalInitialized(g: GlobalSym, loc: SourceLoc) {
        if (cur!!.fn == null && g.enumOwner == null && g.index >= cur!!.globalInitialized) {
            error(loc, "property '" + g.name + "' must be initialized before it is used")
        }
    }

    private fun ensurePropType(p: PropSym, loc: SourceLoc): SemType {
        val pt = p.type
        if (pt != null) return pt
        if (p.owner.isInstance()) {
            val dp = p.owner.genericDef!!.propsByName[p.name] ?: return tc.errorT
            val t = substForClass(p.owner, ensurePropType(dp, loc), loc)
            p.type = t
            return t
        }
        val ctor = p.owner.ctor!!
        if (ctor.state == CheckState.Pending && inferDepth < kMaxInferDepth) {
            inferDepth++
            val saved = allowIntToDouble
            allowIntToDouble = false
            checkFunction(ctor)
            allowIntToDouble = saved
            inferDepth--
        }
        val pt2 = p.type
        if (pt2 != null) return pt2
        error(loc, "cannot infer the type of property '" + p.name + "'")
        return tc.errorT
    }

    private fun checkName(n: NameExpr): SemType {
        val v = lookupLocal(n.name)
        if (v != null) {
            n.sym = v
            val narrowed = cur!!.facts.find(v)
            return if (narrowed != null) narrowed else v.type
        }
        val cc = curClass()
        if (cc != null) {
            val prop = findProp(cc, n.name)
            if (prop != null) {
                n.prop = prop
                checkMemberAccess(prop.owner, prop.isPrivate, prop.name, n.loc)
                checkPropInitialized(prop, n.loc)
                return ensurePropType(prop, n.loc)
            }
        }
        val g = globalsByName[n.name]
        if (g != null) {
            n.global = g
            checkTopAccess(g.loc.file, g.isPrivate, g.name, n.loc)
            checkGlobalInitialized(g, n.loc)
            return ensureGlobalType(g, n.loc)
        }
        val cc2 = curClass()
        val ct = classesByName[n.name]
        val gct = genericClassesByName[n.name]
        if (funsByName.containsKey(n.name) || genericFunsByName.containsKey(n.name) ||
            (cc2 != null && (findMethod(cc2, n.name) != null || cc2.genericMethods.containsKey(n.name)))) {
            error(n.loc, "function '" + n.name + "' cannot be used as a value (call it with '()')")
        } else if (ct != null) {
            if (ct.isEnum)
                error(n.loc, "enum class '" + n.name + "' cannot be used as a value (access an entry like '" + n.name + ".Entry')")
            else if (ct.isInterface)
                error(n.loc, "interface '" + n.name + "' cannot be used as a value")
            else
                error(n.loc, "class '" + n.name + "' cannot be used as a value (call its constructor with '()')")
        } else if (gct != null) {
            if (gct.isInterface)
                error(n.loc, "interface '" + n.name + "' cannot be used as a value")
            else
                error(n.loc, "class '" + n.name + "' cannot be used as a value (call its constructor with '()')")
        } else {
            error(n.loc, "unresolved reference '" + n.name + "'")
        }
        return tc.errorT
    }

    private fun checkUnary(u: UnaryExpr, expected: SemType?): SemType {
        if (u.op == UnaryOp.Not) {
            checkExpr(u.operand, tc.boolT, true)
            u.mutates = u.operand.mutates
            return checkNotType(u)
        }
        val t = checkExpr(u.operand, expected, true)
        u.mutates = u.operand.mutates
        if (t.isError()) return tc.errorT
        if (t.isNothing()) return tc.nothingT
        if (!t.isNumeric()) {
            error(u.loc, "unary operator cannot be applied to " + t.name())
            return tc.errorT
        }
        return t
    }

    private fun checkBinary(b: BinaryExpr): SemType {
        if (b.op == BinaryOp.AndAnd || b.op == BinaryOp.OrOr) {
            val fl = checkCondFlow(b)
            cur!!.facts = intersectFacts(fl.t, fl.f)
            return b.type!!
        }
        if (b.op == BinaryOp.In || b.op == BinaryOp.NotIn) {
            val r = b.rhs
            if (r !is RangeExpr) {
                checkExpr(b.lhs, null, true)
                checkExpr(b.rhs, null, true)
                error(startOf(b.rhs), "the right side of '" + binOpText(b.op) + "' must be a range")
                return tc.errorT
            }
            val lt = checkExpr(b.lhs, null, true)
            val elem = checkRange(r, false)
            b.mutates = b.lhs.mutates || b.rhs.mutates
            val p = poisoned2(lt, elem)
            if (p != null) return p
            if (lt !== elem) {
                error(b.loc, "operator '" + binOpText(b.op) + "' cannot be applied to " + lt.name() + " and " + r.type!!.name())
                return tc.errorT
            }
            return tc.boolT
        }

        val ops = checkOperands(b.lhs, b.rhs)
        val lt = ops.first
        val rt = ops.second
        b.mutates = b.lhs.mutates || b.rhs.mutates
        val p = poisoned2(lt, rt)
        if (p != null) return p

        if ((b.op == BinaryOp.Eq || b.op == BinaryOp.Ne) && lt.isParam() && rt.isParam() &&
            tc.nonNull(lt) === tc.nonNull(rt)) {
            prog.usesEqT = true  // eq.t: as the type argument defines ==
            return tc.boolT
        }
        if (isEquality(b.op) && (lt.isRef() || rt.isRef())) {
            if (!lt.isRef() || !rt.isRef()) {
                error(b.loc, "operator '" + binOpText(b.op) + "' cannot be applied to " + lt.name() + " and " + rt.name())
                return tc.errorT
            }
            val withNull = lt.isKind(SemTypeKind.Null) || rt.isKind(SemTypeKind.Null)
            val lb = tc.nonNull(lt)
            val rb = tc.nonNull(rt)
            val refCompat = withNull || lb === rb || assignable(lb, rb) || assignable(rb, lb) ||
                (lb.isKind(SemTypeKind.Class) && rb.isKind(SemTypeKind.Class) &&
                 (lb.cls!!.isInterface || rb.cls!!.isInterface))
            if (!refCompat) {
                error(b.loc, "operator '" + binOpText(b.op) + "' cannot be applied to " + lt.name() + " and " + rt.name())
                return tc.errorT
            }
            return tc.boolT
        }
        if (b.op == BinaryOp.Add && lt.isKind(SemTypeKind.String) && !lt.nullable &&
            rt.isKind(SemTypeKind.String) && !rt.nullable && prog.stringPlusFn != null) {
            return tc.stringT
        }
        if (b.op == BinaryOp.Identical || b.op == BinaryOp.NotIdentical) {
            error(b.loc, "operator '" + binOpText(b.op) + "' cannot be applied to " + lt.name() + " and " + rt.name())
            return tc.errorT
        }
        var ok = false
        if (lt === rt) {
            if (isArith(b.op)) ok = lt.isNumeric()
            else if (isCompare(b.op)) ok = lt.isNumeric() || lt.isKind(SemTypeKind.Byte) || lt.isKind(SemTypeKind.Char)
            else ok = lt.hasValue()
        }
        if (!ok) {
            error(b.loc, "operator '" + binOpText(b.op) + "' cannot be applied to " + lt.name() + " and " + rt.name())
            return tc.errorT
        }
        return if (isArith(b.op)) lt else tc.boolT
    }

    private fun checkAssignTarget(target: Expr, what: String, needsRead: Boolean): AssignTarget {
        if (target is NameExpr) {
            val v = lookupLocal(target.name)
            if (v != null) {
                target.sym = v
                target.type = v.type
                if (v.type.isError()) return AssignTarget(null, null)
                if (v.isVal) {
                    error(target.loc, "'" + target.name + "' is a val and cannot be reassigned")
                    return AssignTarget(null, null)
                }
                return AssignTarget(v, v.type)
            }
            val cc = curClass()
            if (cc != null) {
                val prop = findProp(cc, target.name)
                if (prop != null) {
                    target.prop = prop
                    checkMemberAccess(prop.owner, prop.isPrivate, prop.name, target.loc)
                    checkPropInitialized(prop, target.loc)
                    val pt = ensurePropType(prop, target.loc)
                    target.type = pt
                    if (prop.isVal) {
                        error(target.loc, "'" + target.name + "' is a val and cannot be reassigned")
                        return AssignTarget(null, null)
                    }
                    return AssignTarget(null, if (pt.isError()) null else pt)
                }
            }
            val g = globalsByName[target.name]
            if (g != null) {
                target.global = g
                checkTopAccess(g.loc.file, g.isPrivate, g.name, target.loc)
                checkGlobalInitialized(g, target.loc)
                val gt = ensureGlobalType(g, target.loc)
                target.type = gt
                if (g.isVal) {
                    error(target.loc, "'" + target.name + "' is a val and cannot be reassigned")
                    return AssignTarget(null, null)
                }
                return AssignTarget(null, if (gt.isError()) null else gt)
            }
            checkExpr(target, null, true)
            return AssignTarget(null, null)
        }
        if (target is MemberExpr) {
            val ec = resolveEnumReceiver(target.receiver)
            if (ec != null) {
                checkTopAccess(ec.fileId, ec.isPrivate, ec.name, target.receiver.loc)
                target.type = tc.errorT
                if (target.name == "entries" || ec.enumEntriesByName.containsKey(target.name))
                    error(target.nameLoc, "'" + target.name + "' is a val and cannot be reassigned")
                else
                    error(target.nameLoc, "unresolved enum entry '" + target.name + "' on '" + ec.name + "'")
                return AssignTarget(null, null)
            }
            val rt = checkExpr(target.receiver, null, true)
            target.mutates = target.receiver.mutates
            if (rt.isNothing()) {
                target.type = tc.nothingT
                return AssignTarget(null, tc.nothingT)
            }
            target.type = tc.errorT
            if (rt.isError()) return AssignTarget(null, null)
            if (target.safe) {
                error(target.nameLoc, what + " through '?.' is not supported yet")
                return AssignTarget(null, null)
            }
            if (rt.nullable) {
                nullableReceiverError(target.nameLoc, rt)
                return AssignTarget(null, null)
            }
            val c = classOf(rt)
            if (c != null) {
                val prop = findProp(c, target.name)
                if (prop == null) {
                    error(target.nameLoc, "unresolved reference '" + target.name + "' on " + rt.name())
                    return AssignTarget(null, null)
                }
                target.prop = prop
                checkMemberAccess(prop.owner, prop.isPrivate, prop.name, target.nameLoc)
                if (target.receiver is ThisExpr) checkPropInitialized(prop, target.nameLoc)
                val pt = ensurePropType(prop, target.nameLoc)
                target.type = pt
                if (prop.isVal) {
                    error(target.nameLoc, "'" + target.name + "' is a val and cannot be reassigned")
                    return AssignTarget(null, null)
                }
                return AssignTarget(null, if (pt.isError()) null else pt)
            }
            if ((rt.isKind(SemTypeKind.String) && target.name == "length") ||
                (rt.isKind(SemTypeKind.Array) && (target.name == "size" || target.name == "lastIndex"))) {
                error(target.nameLoc, "'" + target.name + "' is a val and cannot be reassigned")
                return AssignTarget(null, null)
            }
            error(target.nameLoc, "unresolved reference '" + target.name + "' on " + rt.name())
            return AssignTarget(null, null)
        }
        if (target is IndexExpr) {
            val tt = checkExpr(target.target, null, true)
            if (tt.isError()) {
                checkExpr(target.index, null, true)
                target.type = tc.errorT
                return AssignTarget(null, null)
            }
            if (tt.isNothing()) {
                checkExpr(target.index, null, true)
                target.type = tc.nothingT
                return AssignTarget(null, tc.nothingT)
            }
            if (tt.nullable) {
                checkExpr(target.index, null, true)
                nullableReceiverError(target.loc, tt)
                target.type = tc.errorT
                return AssignTarget(null, null)
            }
            if (tt.isKind(SemTypeKind.Array)) {
                val it = checkExpr(target.index, tc.intT, true)
                target.mutates = target.target.mutates || target.index.mutates
                if (it.isError()) {
                    target.type = tc.errorT
                    return AssignTarget(null, null)
                }
                if (it.isNothing()) {
                    target.type = tc.nothingT
                    return AssignTarget(null, tc.nothingT)
                }
                if (!require(target.index, tc.intT)) {
                    target.type = tc.errorT
                    return AssignTarget(null, null)
                }
                target.type = tt.elem!!
                return AssignTarget(null, target.type)
            }
            val c = classOf(tt)
            if (c != null) {
                val setFn = findMethod(c, "set")
                if (setFn == null || setFn.params.size() != 2) {
                    checkExpr(target.index, null, true)
                    error(target.loc, "type " + tt.name() + " does not support indexed assignment")
                    target.type = tc.errorT
                    return AssignTarget(null, null)
                }
                checkMemberAccess(setFn.owner!!, setFn.isPrivate, setFn.name, target.loc)
                val idxWant = setFn.params[0].type
                val valWant = setFn.params[1].type
                val it = checkExpr(target.index, idxWant, true)
                target.mutates = target.target.mutates || target.index.mutates
                if (it.isError()) {
                    target.type = tc.errorT
                    return AssignTarget(null, null)
                }
                if (it.isNothing()) {
                    target.type = tc.nothingT
                    return AssignTarget(null, tc.nothingT)
                }
                if (!require(target.index, idxWant)) {
                    target.type = tc.errorT
                    return AssignTarget(null, null)
                }
                if (needsRead) {
                    val getFn = findMethod(c, "get")
                    if (getFn == null || getFn.params.size() != 1 || getFn.params[0].type !== idxWant) {
                        error(target.loc, "type " + tt.name() + " does not support compound indexed assignment")
                        target.type = tc.errorT
                        return AssignTarget(null, null)
                    }
                    checkMemberAccess(getFn.owner!!, getFn.isPrivate, getFn.name, target.loc)
                    val gr = ensureReturnType(getFn, target.loc)
                    if (gr !== valWant && !gr.isError()) {
                        error(target.loc, "indexed " + what + " requires matching get/set types")
                        target.type = tc.errorT
                        return AssignTarget(null, null)
                    }
                    target.getFn = getFn
                }
                target.setFn = setFn
                target.dispatchOwner = c
                target.type = valWant
                return AssignTarget(null, valWant)
            }
            checkExpr(target.index, null, true)
            error(target.loc, "a value of type " + tt.name() + " cannot be indexed")
            target.type = tc.errorT
            return AssignTarget(null, null)
        }
        checkExpr(target, null, true)
        error(startOf(target), "invalid target for " + what)
        return AssignTarget(null, null)
    }

    private fun checkIncDec(e: IncDecExpr): SemType {
        e.mutates = true
        val t = checkAssignTarget(e.target, if (e.increment) "'++'" else "'--'", true)
        val ty = t.type ?: return tc.errorT
        if (ty.isNothing()) return tc.nothingT
        if (!ty.isNumeric()) {
            error(e.loc, "operator '" + (if (e.increment) "++" else "--") + "' cannot be applied to " + ty.name())
            return tc.errorT
        }
        return ty
    }

    private fun ensureReturnType(fn: FunSym, loc: SourceLoc): SemType {
        val r = fn.ret
        if (r != null) return r
        if (fn.isInstance) {
            val t = substForFun(fn, ensureReturnType(fn.definition(), loc), loc)
            fn.ret = t
            return t
        }
        if (fn.state == CheckState.InProgress) {
            error(loc, "cannot infer the return type of '" + fn.name + "' because it is used recursively; " +
                "declare it explicitly")
            return tc.errorT
        }
        if (inferDepth >= kMaxInferDepth) {
            error(loc, "return type inference for '" + fn.name + "' nests too deeply; declare it explicitly")
            return tc.errorT
        }
        inferDepth++
        val saved = allowIntToDouble
        allowIntToDouble = false
        checkFunction(fn)
        allowIntToDouble = saved
        inferDepth--
        return fn.ret ?: tc.errorT
    }

    private fun checkArgsList(
        callLoc: SourceLoc, args: ArrayList<Expr>, params: ArrayList<VarSym>,
        name: String, ret: SemType
    ): SemType {
        var bad = false
        for (i in 0 until args.size()) {
            val a = args[i]
            val want = if (i < params.size()) params[i].type else null
            checkExpr(a, want, true)
            if (want != null && !require(a, want)) bad = true
            if (a.type!!.isUnit()) {
                error(startOf(a), "a Unit value cannot be passed as an argument")
                bad = true
            }
        }
        if (args.size() > params.size()) {
            error(startOf(args[params.size()]), "too many arguments for '" + name + "': expected " +
                intToString(params.size()) + ", got " + intToString(args.size()))
            bad = true
        } else if (args.size() < params.size()) {
            error(callLoc, "no value passed for parameter '" + params[args.size()].name + "' of '" + name +
                "' (expected " + intToString(params.size()) + " argument" + (if (params.size() == 1) "" else "s") +
                ", got " + intToString(args.size()) + ")")
            bad = true
        }
        if (bad) return tc.errorT
        for (a in args) if (a.type!!.isError()) return tc.errorT
        for (a in args) if (a.type!!.isNothing()) return tc.nothingT
        return ret
    }

    private fun checkCheckedArgs(
        callLoc: SourceLoc, args: ArrayList<Expr>, params: ArrayList<VarSym>,
        name: String, ret: SemType
    ): SemType {
        var bad = false
        for (i in 0 until args.size()) {
            val a = args[i]
            val want = if (i < params.size()) params[i].type else null
            if (want != null && !require(a, want)) bad = true
            if (a.type!!.isUnit()) {
                error(startOf(a), "a Unit value cannot be passed as an argument")
                bad = true
            }
        }
        if (args.size() > params.size()) {
            error(startOf(args[params.size()]), "too many arguments for '" + name + "': expected " +
                intToString(params.size()) + ", got " + intToString(args.size()))
            bad = true
        } else if (args.size() < params.size()) {
            error(callLoc, "no value passed for parameter '" + params[args.size()].name + "' of '" + name +
                "' (expected " + intToString(params.size()) + " argument" + (if (params.size() == 1) "" else "s") +
                ", got " + intToString(args.size()) + ")")
            bad = true
        }
        if (bad) return tc.errorT
        for (a in args) if (a.type!!.isError()) return tc.errorT
        for (a in args) if (a.type!!.isNothing()) return tc.nothingT
        return ret
    }

    private fun typeNodeUsesParams(tn: TypeNode, tpNames: HashMap<String, String>): Boolean {
        if (tn.args.isEmpty() && tpNames.containsKey(tn.name)) return true
        for (a in tn.args) if (typeNodeUsesParams(a, tpNames)) return true
        return false
    }

    private fun unifyTypePattern(
        pat: TypeNode, actual: SemType?, tpNames: HashMap<String, String>,
        inferred: HashMap<String, SemType>
    ) {
        if (actual == null || actual.isError() || actual.isNothing()) return
        if (pat.args.isEmpty() && tpNames.containsKey(pat.name)) {
            if (actual.isKind(SemTypeKind.Null)) return
            val cand = if (pat.nullable) tc.nonNull(actual) else actual
            val prev = inferred[pat.name]
            if (prev == null) {
                inferred[pat.name] = cand
            } else {
                val j = join(prev, cand)
                if (j != null) inferred[pat.name] = j
            }
            return
        }
        val base = tc.nonNull(actual)
        if (pat.name == "Array" && pat.args.size() == 1 && base.isKind(SemTypeKind.Array)) {
            unifyTypePattern(pat.args[0], base.elem, tpNames, inferred)
            return
        }
        if (base.isKind(SemTypeKind.Class) && !pat.args.isEmpty()) {
            val cls = base.cls!!
            if (tryMatchClassPat(cls, pat, tpNames, inferred)) return
            var p = cls.parent
            while (p != null) {
                if (tryMatchClassPat(p, pat, tpNames, inferred)) return
                p = p.parent
            }
            for (iface in cls.allInterfaces) {
                if (tryMatchClassPat(iface, pat, tpNames, inferred)) return
            }
        }
    }

    private fun tryMatchClassPat(
        c: ClassSym, pat: TypeNode, tpNames: HashMap<String, String>,
        inferred: HashMap<String, SemType>
    ): Boolean {
        val gt = c.genericTemplate
        if (gt != null && gt.name == pat.name && c.typeArgs.size() == pat.args.size()) {
            for (i in 0 until pat.args.size()) {
                unifyTypePattern(pat.args[i], c.typeArgs[i], tpNames, inferred)
            }
            return true
        }
        return false
    }

    private fun matchExpectedClassSupertypes(
        tpl: ClassDecl, expCls: ClassSym, tpNames: HashMap<String, String>,
        inferred: HashMap<String, SemType>, depth: Int
    ) {
        val expTpl = expCls.genericTemplate ?: return
        if (depth > 16) return
        if (expTpl === tpl) {
            for (i in 0 until tpl.typeParams.size()) {
                if (i < expCls.typeArgs.size() && !inferred.containsKey(tpl.typeParams[i].name)) {
                    inferred[tpl.typeParams[i].name] = expCls.typeArgs[i]
                }
            }
            return
        }
        for (st in tpl.supertypes) {
            if (st.name == expTpl.name && st.typeArgs.size() == expCls.typeArgs.size()) {
                for (i in 0 until st.typeArgs.size()) {
                    unifyTypePattern(st.typeArgs[i], expCls.typeArgs[i], tpNames, inferred)
                }
                return
            }
            val supTpl = genericClassesByName[st.name]
            if (supTpl != null && st.typeArgs.size() == supTpl.typeParams.size()) {
                val supTps = HashMap<String, String>()
                for (tp in supTpl.typeParams) supTps[tp.name] = ""
                val supInf = HashMap<String, SemType>()
                matchExpectedClassSupertypes(supTpl, expCls, supTps, supInf, depth + 1)
                for (i in 0 until supTpl.typeParams.size()) {
                    val v = supInf[supTpl.typeParams[i].name]
                    if (v != null) unifyTypePattern(st.typeArgs[i], v, tpNames, inferred)
                }
            }
        }
    }

    private fun resolveOrInferTypeArgs(
        calleeName: String, callLoc: SourceLoc, typeParams: ArrayList<TypeParam>,
        paramTypes: ArrayList<TypeNode>, retTypeNode: TypeNode?, ctorTpl: ClassDecl?,
        explicitTypeArgs: ArrayList<TypeNode>, callArgs: ArrayList<Expr>, expected: SemType?
    ): TypeArgsResult {
        if (!explicitTypeArgs.isEmpty()) {
            if (explicitTypeArgs.size() != typeParams.size()) {
                for (a in callArgs) checkExpr(a, null, true)
                error(callLoc, "'" + calleeName + "' expects " + intToString(typeParams.size()) + " type argument" +
                    (if (typeParams.size() == 1) "" else "s") + ", got " + intToString(explicitTypeArgs.size()))
                return TypeArgsResult(null, true)
            }
            val out = ArrayList<SemType>()
            for (ta in explicitTypeArgs) {
                val t = resolveType(ta, false)
                if (!checkTypeArgValid(t, ta.loc)) {
                    for (a in callArgs) checkExpr(a, null, true)
                    return TypeArgsResult(null, true)
                }
                out.add(t)
            }
            return TypeArgsResult(out, false)
        }

        val tpNames = HashMap<String, String>()
        for (tp in typeParams) tpNames[tp.name] = ""
        val inferred = HashMap<String, SemType>()

        if (expected != null && !expected.isError() && !expected.isNothing()) {
            val eb = tc.nonNull(expected)
            if (retTypeNode != null) {
                unifyTypePattern(retTypeNode, expected, tpNames, inferred)
            } else if (ctorTpl != null && eb.isKind(SemTypeKind.Class)) {
                matchExpectedClassSupertypes(ctorTpl, eb.cls!!, tpNames, inferred, 0)
            }
        }

        var argsChecked = false
        if (inferred.size() < typeParams.size()) {
            argsChecked = true
            for (i in 0 until callArgs.size()) {
                var hint: SemType? = null
                if (i < paramTypes.size()) {
                    val pn = paramTypes[i]
                    if (!typeNodeUsesParams(pn, tpNames)) {
                        val rt = resolveType(pn, false)
                        if (!rt.isError()) hint = rt
                    } else if (pn.args.isEmpty()) {
                        val bound = inferred[pn.name]
                        if (bound != null) hint = if (pn.nullable) tc.nullable(bound) else bound
                    }
                }
                val at = checkExpr(callArgs[i], hint, true)
                if (i < paramTypes.size()) unifyTypePattern(paramTypes[i], at, tpNames, inferred)
            }
        }

        val out = ArrayList<SemType>()
        for (tp in typeParams) {
            val t = inferred[tp.name]
            if (t == null || t.isError()) {
                error(callLoc, "cannot infer type argument for '" + tp.name + "' in '" + calleeName + "'")
                return TypeArgsResult(null, argsChecked)
            }
            if (!checkTypeArgValid(t, callLoc)) return TypeArgsResult(null, argsChecked)
            out.add(t)
        }
        return TypeArgsResult(out, argsChecked)
    }

    private fun finishGenericCall(c: CallExpr, fn: FunSym?, argsChecked: Boolean): SemType {
        if (fn == null) return tc.errorT
        c.fn = fn
        val res = if (argsChecked) checkCheckedArgs(c.loc, c.args, fn.params, fn.name, tc.unitT)
                  else checkArgsList(c.loc, c.args, fn.params, fn.name, tc.unitT)
        for (a in c.args) if (a.mutates) c.mutates = true
        val ret = if (fn.isCtor) fn.ret!! else ensureReturnType(fn, c.loc)
        if (res.isError() || res.isNothing()) return res
        return ret
    }

    private fun checkCall(c: CallExpr, expected: SemType?): SemType {
        val cls = curClass()
        var fn: FunSym? = null
        if (cls != null) {
            val gmOwner = findGenericMethodOwner(cls, c.callee)
            if (gmOwner != null) {
                val tpl = gmOwner.genericMethods[c.callee]!!
                checkMemberAccess(gmOwner, tpl.isPrivate, tpl.name, c.loc)
                val pnodes = ArrayList<TypeNode>()
                for (p in tpl.params) pnodes.add(p.typeNode)
                val tr = resolveOrInferTypeArgs(tpl.name, c.loc, tpl.typeParams, pnodes, tpl.retType, null, c.typeArgs, c.args, expected)
                val targs = tr.args ?: return tc.errorT
                c.implicitThis = true
                return finishGenericCall(c, instantiateFun(tpl, gmOwner, targs, c.loc), tr.argsChecked)
            }
            val m = findMethod(cls, c.callee)
            if (m != null) {
                fn = m
                c.implicitThis = true
            }
        }
        if (fn == null) {
            val gfn = genericFunsByName[c.callee]
            if (gfn != null) {
                checkTopAccess(gfn.loc.file, gfn.isPrivate, gfn.name, c.loc)
                val pnodes = ArrayList<TypeNode>()
                for (p in gfn.params) pnodes.add(p.typeNode)
                val tr = resolveOrInferTypeArgs(gfn.name, c.loc, gfn.typeParams, pnodes, gfn.retType, null, c.typeArgs, c.args, expected)
                val targs = tr.args ?: return tc.errorT
                return finishGenericCall(c, instantiateFun(gfn, null, targs, c.loc), tr.argsChecked)
            }
            val gcls = genericClassesByName[c.callee]
            if (gcls != null) {
                checkTopAccess(gcls.loc.file, gcls.isPrivate, gcls.name, c.loc)
                if (gcls.isInterface || gcls.isAbstract || gcls.isSealed) {
                    for (a in c.args) checkExpr(a, null, true)
                    error(c.loc, instantiationError(gcls.isInterface, gcls.isSealed, gcls.name))
                    return tc.errorT
                }
                val pnodes = ArrayList<TypeNode>()
                for (p in gcls.params) pnodes.add(p.typeNode)
                val tr = resolveOrInferTypeArgs(gcls.name, c.loc, gcls.typeParams, pnodes, null, gcls, c.typeArgs, c.args, expected)
                val targs = tr.args ?: return tc.errorT
                val inst = instantiateClass(gcls, targs, c.loc) ?: return tc.errorT
                return finishGenericCall(c, inst.ctor, tr.argsChecked)
            }
            val topFn = funsByName[c.callee]
            if (topFn != null) {
                fn = topFn
            } else {
                val target = classesByName[c.callee]
                if (target != null) {
                    if (target.isInterface || target.isAbstract || target.isSealed) {
                        for (a in c.args) checkExpr(a, null, true)
                        error(c.loc, instantiationError(target.isInterface, target.isSealed, target.name))
                        return tc.errorT
                    }
                    fn = target.ctor
                }
            }
        }
        if (fn != null) {
            c.fn = fn
            if (fn.isCtor && fn.owner!!.isEnum) {
                for (a in c.args) checkExpr(a, null, true)
                error(c.loc, "enum class '" + fn.owner!!.name + "' cannot be instantiated directly")
                return tc.errorT
            }
            if (fn.isCtor && fn.owner === prog.stringClass && !prog.isStdlib(c.loc.file)) {
                error(c.loc, "String cannot be constructed directly; use 'stringFromBytes(bytes, len)'")
                return tc.errorT
            }
            if (c.implicitThis) checkMemberAccess(fn.owner!!, fn.isPrivate, fn.name, c.loc)
            else checkTopAccess(fn.fileId, fn.isPrivate, fn.name, c.loc)
            val res = checkArgsList(c.loc, c.args, fn.params, fn.name, tc.unitT)
            for (a in c.args) if (a.mutates) c.mutates = true
            val ret = if (fn.isCtor) fn.ret!! else ensureReturnType(fn, c.loc)
            if (!c.typeArgs.isEmpty()) {
                error(c.loc, "'" + c.callee + "' does not take type arguments")
                return tc.errorT
            }
            if (res.isError() || res.isNothing()) return res
            return ret
        }
        val bt = checkBuiltinCall(c, expected)
        if (bt != null) return bt
        for (a in c.args) checkExpr(a, null, true)
        if (lookupLocal(c.callee) != null || (cls != null && cls.propsByName.containsKey(c.callee)))
            error(c.loc, "'" + c.callee + "' is not a function")
        else
            error(c.loc, "unresolved reference '" + c.callee + "'")
        return tc.errorT
    }

    private fun checkAllArgs(c: CallExpr, hint: SemType?) {
        for (a in c.args) {
            checkExpr(a, hint, true)
            if (a.mutates) c.mutates = true
        }
    }

    private fun builtinArity(c: CallExpr, want: Int): Boolean {
        if (c.args.size() == want) return true
        error(c.loc, "'" + c.callee + "' expects " + intToString(want) + " argument" + (if (want == 1) "" else "s") +
            ", got " + intToString(c.args.size()))
        return false
    }

    private fun builtinNoTypeArgs(c: CallExpr): Boolean {
        if (c.typeArgs.isEmpty()) return true
        error(c.loc, "'" + c.callee + "' does not take type arguments")
        return false
    }

    private fun poisonedArgs(c: CallExpr): SemType? {
        for (a in c.args) if (a.type!!.isError()) return tc.errorT
        for (a in c.args) if (a.type!!.isNothing()) return tc.nothingT
        return null
    }

    // println, array constructors and array literals. Returns null if
    // `c.callee` is not a built-in.
    private fun checkBuiltinCall(c: CallExpr, expected: SemType?): SemType? {
        val n = c.callee
        if (n == "println") {
            checkAllArgs(c, null)
            c.builtin = Builtin.Println
            if (!builtinNoTypeArgs(c) || c.args.size() > 1) {
                if (c.args.size() > 1) builtinArity(c, 1)
                return tc.errorT
            }
            val p = poisonedArgs(c)
            if (p != null) return p
            if (c.args.isEmpty()) return tc.unitT
            val t = c.args[0].type!!
            if (t.isNumeric() || t.isKind(SemTypeKind.Boolean) || t.isKind(SemTypeKind.Byte) ||
                t.isKind(SemTypeKind.String) || t.isKind(SemTypeKind.Null))
                return tc.unitT
            error(startOf(c.args[0]), "println of " + t.name() + " is not supported yet")
            return tc.errorT
        }

        var prim: SemType? = null
        if (n == "IntArray" || n == "intArrayOf") prim = tc.intT
        else if (n == "LongArray" || n == "longArrayOf") prim = tc.longT
        else if (n == "DoubleArray" || n == "doubleArrayOf") prim = tc.doubleT
        else if (n == "BooleanArray" || n == "booleanArrayOf") prim = tc.boolT
        else if (n == "ByteArray" || n == "byteArrayOf") prim = tc.byteT
        else if (n == "CharArray" || n == "charArrayOf") prim = tc.charT

        if (prim != null && n.endsWith("Array")) {  // IntArray(n)
            c.builtin = Builtin.NewArray
            checkAllArgs(c, tc.intT)
            if (!builtinNoTypeArgs(c) || !builtinArity(c, 1)) return tc.errorT
            if (!require(c.args[0], tc.intT)) return tc.errorT
            val p = poisonedArgs(c)
            if (p != null) return p
            return tc.arrayOf(prim)
        }
        if (prim != null) {  // intArrayOf(...)
            c.builtin = Builtin.ArrayOf
            var ok = builtinNoTypeArgs(c)
            for (a in c.args) {
                checkLiteralOperand(a, prim)
                if (a.mutates) c.mutates = true
                if (!require(a, prim)) ok = false
            }
            if (!ok) return tc.errorT
            val p = poisonedArgs(c)
            if (p != null) return p
            return tc.arrayOf(prim)
        }
        if (n == "arrayOfNulls") {
            c.builtin = Builtin.NewArray
            checkAllArgs(c, tc.intT)
            if (c.typeArgs.size() != 1) {
                error(c.loc, "'arrayOfNulls' needs a type argument, as in 'arrayOfNulls<String>(n)'")
                return tc.errorT
            }
            val elem = resolveType(c.typeArgs[0], false)
            if (!builtinArity(c, 1) || elem.isError()) return tc.errorT
            if (!require(c.args[0], tc.intT)) return tc.errorT
            if (!elem.isRef() && !elem.isParam()) {
                error(c.typeArgs[0].loc, "'arrayOfNulls<" + elem.name() + ">' is not supported (it would box its elements)")
                return tc.errorT
            }
            markNullableUse(elem)
            val p = poisonedArgs(c)
            if (p != null) return p
            return tc.arrayOf(tc.nullable(elem))
        }
        if (n == "arrayOf") {
            c.builtin = Builtin.ArrayOf
            var elem: SemType? = null
            if (c.typeArgs.size() > 1) {
                error(c.loc, "'arrayOf' takes one type argument")
                return tc.errorT
            }
            if (c.typeArgs.size() == 1) {
                val e = resolveType(c.typeArgs[0], false)
                if (e.isError()) {
                    checkAllArgs(c, null)
                    return e
                }
                elem = e
            } else if (expected != null && expected.isKind(SemTypeKind.Array)) {
                elem = expected.elem
            }
            var ok = true
            var joined: SemType? = null
            for (a in c.args) {
                val t = checkExpr(a, elem, true)
                if (a.mutates) c.mutates = true
                if (elem != null) {
                    if (!require(a, elem)) ok = false
                } else if (joined == null) {
                    joined = t
                } else {
                    val j = join(joined, t)
                    if (j != null) {
                        joined = j
                    } else {
                        error(startOf(a), "arrayOf elements have incompatible types " + joined.name() + " and " + t.name())
                        ok = false
                    }
                }
            }
            if (!ok) return tc.errorT
            val p = poisonedArgs(c)
            if (p != null) return p
            val fin = if (elem != null) elem else joined
            if (fin == null || fin.isKind(SemTypeKind.Null)) {
                error(c.loc, "cannot infer the element type of 'arrayOf'; add a type argument, as in 'arrayOf<String>()'")
                return tc.errorT
            }
            if (!fin.isRef()) {
                val pn = tc.nonNull(fin).name()
                val lower = oneByteString((pn.byteAt(0).toInt() and 0xFF) - 65 + 97) + pn.substringFrom(1)
                error(c.loc, "'arrayOf' with " + fin.name() + " elements is not supported (it would box them); use " +
                    lower + "ArrayOf")
                return tc.errorT
            }
            return tc.arrayOf(fin)
        }
        if (n == "allocArray" && prog.isStdlib(c.loc.file)) {
            c.builtin = Builtin.AllocArray
            checkAllArgs(c, tc.intT)
            if (c.typeArgs.size() != 1) {
                error(c.loc, "'allocArray' needs one type argument")
                return tc.errorT
            }
            val elem = resolveType(c.typeArgs[0], true)
            if (!builtinArity(c, 1) || elem.isError()) return tc.errorT
            if (!require(c.args[0], tc.intT)) return tc.errorT
            if (elem.isUnit() || elem.isNothing() || elem.isNullablePrimitive()) {
                error(c.typeArgs[0].loc, "'allocArray<" + elem.name() + ">' is not supported")
                return tc.errorT
            }
            val p = poisonedArgs(c)
            if (p != null) return p
            return tc.arrayOf(elem)
        }
        if (n == "defaultValue" && prog.isStdlib(c.loc.file)) {
            c.builtin = Builtin.DefaultValue
            checkAllArgs(c, null)
            if (c.typeArgs.size() != 1) {
                error(c.loc, "'defaultValue' needs one type argument")
                return tc.errorT
            }
            val t = resolveType(c.typeArgs[0], true)
            if (!builtinArity(c, 0) || t.isError()) return tc.errorT
            if (!t.hasValue()) {
                error(c.typeArgs[0].loc, "'defaultValue<" + t.name() + ">' is not supported")
                return tc.errorT
            }
            return t
        }
        if (n == "hashOf") {
            c.builtin = Builtin.HashOf
            checkAllArgs(c, null)
            if (!builtinNoTypeArgs(c) || !builtinArity(c, 1)) return tc.errorT
            val p = poisonedArgs(c)
            if (p != null) return p
            val at = c.args[0].type!!
            if (!at.hasValue() && !at.isKind(SemTypeKind.Null)) {
                error(startOf(c.args[0]), "'hashOf' cannot be applied to " + at.name())
                return tc.errorT
            }
            val base = tc.nonNull(at)
            if (base.isParam()) {
                prog.usesHashT = true  // hash.t: as the type argument defines hashOf
                return tc.intT
            }
            val hc = classOf(base)
            if (hc != null) {
                val hm = findMethod(hc, "hashCode")
                if (hm != null && hm.params.isEmpty()) {
                    val hr = ensureReturnType(hm, c.loc)
                    if (hr.isKind(SemTypeKind.Int) && (!hm.isPrivate || curClass() === hm.owner)) {
                        c.fn = hm
                        c.hashOwner = hc
                    }
                }
            }
            return tc.intT
        }
        if (n == "Array") {
            checkAllArgs(c, null)
            error(c.loc, "the 'Array' constructor needs an initializer lambda, which is not supported yet; " +
                "use 'arrayOfNulls<T>(n)' or 'arrayOf(...)'")
            return tc.errorT
        }
        if (!c.typeArgs.isEmpty()) {
            checkAllArgs(c, null)
            error(c.loc, "unresolved reference '" + n + "'")
            return tc.errorT
        }
        return null
    }

    private fun safeResult(t: SemType, loc: SourceLoc, allowNp: Boolean): SemType {
        if (t.isError() || t.isUnit()) return t
        if (t.isNothing()) return tc.unitT
        if (t.isPrimitiveKind() && !allowNp) {
            error(loc, "this safe call has type " + t.name() + "?; nullable " + t.name() + " is not supported yet " +
                "(it would need boxing), so use '?:' to give a default or '!!'")
            return tc.errorT
        }
        markNullableUse(t)
        return tc.nullable(t)
    }

    private fun resolveEnumReceiver(recv: Expr): ClassSym? {
        if (recv !is NameExpr) return null
        if (lookupLocal(recv.name) != null) return null
        val cc = curClass()
        if (cc != null && cc.propsByName.containsKey(recv.name)) return null
        if (globalsByName.containsKey(recv.name)) return null
        val c = classesByName[recv.name]
        if (c != null && c.isEnum) return c
        return null
    }

    private fun checkMember(m: MemberExpr, allowNp: Boolean): SemType {
        val ec = resolveEnumReceiver(m.receiver)
        if (ec != null) {
            checkTopAccess(ec.fileId, ec.isPrivate, ec.name, m.receiver.loc)
            m.receiver.type = ec.type
            if (m.safe) {
                error(m.nameLoc, "safe access '?.' cannot be used on enum class '" + ec.name + "'")
                return tc.errorT
            }
            if (m.name == "entries") {
                m.enumGlobal = ec.entriesGlobal
                return ec.entriesGlobal!!.type!!
            }
            val eg = ec.enumEntriesByName[m.name]
            if (eg != null) {
                m.enumGlobal = eg
                return ec.type!!
            }
            error(m.nameLoc, "unresolved enum entry '" + m.name + "' on '" + ec.name + "'")
            return tc.errorT
        }
        val rt = checkExpr(m.receiver, null, true)
        m.mutates = m.receiver.mutates
        if (rt.isError()) return tc.errorT
        if (rt.isNothing()) return tc.nothingT
        if (!m.safe && rt.nullable) {
            nullableReceiverError(m.nameLoc, rt)
            return tc.errorT
        }
        val base = tc.nonNull(rt)
        if (!base.isRef()) m.safe = false
        var t: SemType? = null
        val c = classOf(base)
        if (c != null) {
            val prop = findProp(c, m.name)
            if (prop != null) {
                m.prop = prop
                checkMemberAccess(prop.owner, prop.isPrivate, prop.name, m.nameLoc)
                if (m.receiver is ThisExpr) checkPropInitialized(prop, m.nameLoc)
                t = ensurePropType(prop, m.nameLoc)
            } else if (findMethod(c, m.name) != null) {
                error(m.nameLoc, "'" + m.name + "' is a method; call it with '()'")
                return tc.errorT
            }
        } else if (base.isKind(SemTypeKind.Char) && m.name == "code") {
            m.builtin = Builtin.CharCode
            t = tc.intT
        } else if (base.isKind(SemTypeKind.String) && m.name == "length") {
            m.builtin = Builtin.StringLength
            t = tc.intT
        } else if (base.isKind(SemTypeKind.Array) && (m.name == "size" || m.name == "lastIndex")) {
            m.builtin = if (m.name == "size") Builtin.ArraySize else Builtin.ArrayLastIndex
            t = tc.intT
        } else if (base.isKind(SemTypeKind.Array) && m.name == "indices") {
            error(m.nameLoc, "'indices' can only be used as a 'for' loop iterable (for now)")
            return tc.errorT
        }
        if (t == null) {
            error(m.nameLoc, "unresolved reference '" + m.name + "' on " + rt.name())
            return tc.errorT
        }
        return if (m.safe) safeResult(t, m.nameLoc, allowNp) else t
    }

    private fun checkMemberCall(m: MemberCallExpr, allowNp: Boolean): SemType {
        if (m.receiver is SuperExpr) {
            if (m.safe) {
                error(m.nameLoc, "safe call '?.' cannot be used on 'super'")
                return tc.errorT
            }
            val cc = curClass()
            val par = if (cc != null) cc.parent else null
            if (cc == null || par == null) {
                for (a in m.args) checkExpr(a, null, true)
                error(m.receiver.loc, if (cc == null) "'super' is only allowed inside a class"
                                      else "class '" + cc.name + "' has no superclass")
                return tc.errorT
            }
            m.receiver.type = par.type
            val fn = findMethod(par, m.name)
            if (fn == null) {
                for (a in m.args) checkExpr(a, null, true)
                error(m.nameLoc, "unresolved method '" + m.name + "' on superclass")
                return tc.errorT
            }
            checkMemberAccess(fn.owner!!, fn.isPrivate, fn.name, m.nameLoc)
            if (fn.isAbstract) {
                for (a in m.args) checkExpr(a, null, true)
                error(m.nameLoc, "cannot call abstract method via 'super'")
                return tc.errorT
            }
            m.isSuperCall = true
            m.fn = fn
            m.dispatchOwner = par
            val res = checkArgsList(m.nameLoc, m.args, fn.params, fn.name, tc.unitT)
            for (a in m.args) if (a.mutates) m.mutates = true
            val ret = ensureReturnType(fn, m.nameLoc)
            if (res.isError() || res.isNothing()) return res
            return ret
        }

        val rt = checkExpr(m.receiver, null, true)
        m.mutates = m.receiver.mutates
        val base = tc.nonNull(rt)
        if (!base.isRef()) m.safe = false

        val c = classOf(base)
        if (c != null && !rt.isError()) {
            val gmOwner = findGenericMethodOwner(c, m.name)
            if (gmOwner != null) {
                val tpl = gmOwner.genericMethods[m.name]!!
                checkMemberAccess(gmOwner, tpl.isPrivate, tpl.name, m.nameLoc)
                val pnodes = ArrayList<TypeNode>()
                for (p in tpl.params) pnodes.add(p.typeNode)
                val before = cur!!.facts.copy()
                val tr = resolveOrInferTypeArgs(tpl.name, m.nameLoc, tpl.typeParams, pnodes, tpl.retType, null, m.typeArgs, m.args, null)
                if (m.safe) cur!!.facts = intersectFacts(before, cur!!.facts)
                val targs = tr.args ?: return tc.errorT
                val gfn = instantiateFun(tpl, gmOwner, targs, m.nameLoc) ?: return tc.errorT
                m.fn = gfn
                m.dispatchOwner = gmOwner
                val res = if (tr.argsChecked) checkCheckedArgs(m.nameLoc, m.args, gfn.params, gfn.name, tc.unitT)
                          else checkArgsList(m.nameLoc, m.args, gfn.params, gfn.name, tc.unitT)
                if (m.safe && !tr.argsChecked) cur!!.facts = intersectFacts(before, cur!!.facts)
                for (a in m.args) if (a.mutates) m.mutates = true
                val ret = ensureReturnType(gfn, m.nameLoc)
                if (!m.safe && rt.nullable) {
                    nullableReceiverError(m.nameLoc, rt)
                    return tc.errorT
                }
                if (res.isError()) return res
                if (res.isNothing() && !m.safe) return res
                return if (m.safe) safeResult(ret, m.nameLoc, allowNp) else ret
            }
            val fn = findMethod(c, m.name)
            if (fn == null) {
                for (a in m.args) checkExpr(a, null, true)
                if (findProp(c, m.name) != null)
                    error(m.nameLoc, "'" + m.name + "' is a property of " + c.prettyName() + ", not a method")
                else
                    error(m.nameLoc, "unresolved reference '" + m.name + "' on " + rt.name())
                return tc.errorT
            }
            if (!m.typeArgs.isEmpty()) {
                for (a in m.args) checkExpr(a, null, true)
                error(m.nameLoc, "'" + m.name + "' does not take type arguments")
                return tc.errorT
            }
            checkMemberAccess(fn.owner!!, fn.isPrivate, fn.name, m.nameLoc)
            m.fn = fn
            m.dispatchOwner = c
            val before = cur!!.facts.copy()
            val res = checkArgsList(m.nameLoc, m.args, fn.params, fn.name, tc.unitT)
            if (m.safe) cur!!.facts = intersectFacts(before, cur!!.facts)
            for (a in m.args) if (a.mutates) m.mutates = true
            val ret = ensureReturnType(fn, m.nameLoc)
            if (!m.safe && rt.nullable) {
                nullableReceiverError(m.nameLoc, rt)
                return tc.errorT
            }
            if (res.isError()) return res
            if (res.isNothing() && !m.safe) return res
            return if (m.safe) safeResult(ret, m.nameLoc, allowNp) else ret
        }

        // Built-in primitive methods
        val n = m.name
        val isShift = n == "shl" || n == "shr" || n == "ushr"
        for (a in m.args) {
            val hint = if (isShift) tc.intT else if (rt.isIntegral()) rt else null
            checkExpr(a, hint, true)
            if (a.mutates) m.mutates = true
        }
        if (rt.isError()) return tc.errorT
        for (a in m.args) if (a.type!!.isError()) return tc.errorT
        if (rt.isNothing()) return tc.nothingT
        for (a in m.args) if (a.type!!.isNothing()) return tc.nothingT
        if (rt.nullable && !m.safe) {
            nullableReceiverError(m.nameLoc, rt)
            return tc.errorT
        }
        val isByte = rt.isKind(SemTypeKind.Byte)
        val isCh = rt.isKind(SemTypeKind.Char)
        if ((n == "toInt" || n == "toLong" || n == "toDouble") && (rt.isNumeric() || isByte || (isCh && n == "toInt"))) {
            if (m.args.size() != 0) {
                error(m.nameLoc, "'" + n + "' expects 0 arguments")
                return tc.errorT
            }
            if (n == "toInt") {
                m.builtin = Builtin.ToInt
                return tc.intT
            }
            if (n == "toLong") {
                m.builtin = Builtin.ToLong
                return tc.longT
            }
            m.builtin = Builtin.ToDouble
            return tc.doubleT
        }
        if (n == "toByte" && (rt.isIntegral() || isByte || isCh)) {
            if (m.args.size() != 0) return tc.errorT
            m.builtin = Builtin.ToByte
            return tc.byteT
        }
        if (n == "toChar" && (rt.isKind(SemTypeKind.Int) || isCh)) {
            if (m.args.size() != 0) return tc.errorT
            m.builtin = Builtin.ToChar
            return tc.charT
        }
        if (n == "inv" && rt.isIntegral()) {
            if (m.args.size() != 0) return tc.errorT
            m.builtin = Builtin.Inv
            return rt
        }
        if (n == "not" && rt.isKind(SemTypeKind.Boolean)) {
            if (m.args.size() != 0) return tc.errorT
            m.builtin = Builtin.Not
            return rt
        }
        if ((n == "and" || n == "or" || n == "xor") && (rt.isIntegral() || rt.isKind(SemTypeKind.Boolean))) {
            if (m.args.size() != 1 || !require(m.args[0], rt)) return tc.errorT
            m.builtin = if (n == "and") Builtin.And else if (n == "or") Builtin.Or else Builtin.Xor
            return rt
        }
        if (isShift && rt.isIntegral()) {
            if (m.args.size() != 1 || !require(m.args[0], tc.intT)) return tc.errorT
            m.builtin = if (n == "shl") Builtin.Shl else if (n == "shr") Builtin.Shr else Builtin.Ushr
            return rt
        }
        if (m.infix)
            error(m.nameLoc, "unresolved infix function '" + n + "' for " + rt.name())
        else
            error(m.nameLoc, "unresolved reference '" + n + "' on " + rt.name())
        return tc.errorT
    }

    private fun checkIndex(x: IndexExpr): SemType {
        val tt = checkExpr(x.target, null, true)
        if (tt.isError()) {
            checkExpr(x.index, null, true)
            x.mutates = x.target.mutates || x.index.mutates
            return tc.errorT
        }
        if (tt.isNothing()) {
            checkExpr(x.index, null, true)
            x.mutates = x.target.mutates || x.index.mutates
            return tc.nothingT
        }
        if (tt.nullable) {
            checkExpr(x.index, null, true)
            nullableReceiverError(x.loc, tt)
            return tc.errorT
        }
        if (tt.isKind(SemTypeKind.String)) {
            checkExpr(x.index, tc.intT, true)
            x.mutates = x.target.mutates || x.index.mutates
            error(x.loc, "indexing a String is not supported yet (there is no Char type)")
            return tc.errorT
        }
        if (tt.isKind(SemTypeKind.Array)) {
            val it = checkExpr(x.index, tc.intT, true)
            x.mutates = x.target.mutates || x.index.mutates
            val p = poisoned2(tt, it)
            if (p != null) return p
            if (!require(x.index, tc.intT)) return tc.errorT
            return tt.elem!!
        }
        val c = classOf(tt)
        if (c != null) {
            val getFn = findMethod(c, "get")
            if (getFn != null && getFn.params.size() == 1) {
                checkMemberAccess(getFn.owner!!, getFn.isPrivate, getFn.name, x.loc)
                val idxWant = getFn.params[0].type
                val it = checkExpr(x.index, idxWant, true)
                x.mutates = x.target.mutates || x.index.mutates
                val p = poisoned2(tt, it)
                if (p != null) return p
                if (!require(x.index, idxWant)) return tc.errorT
                x.getFn = getFn
                x.dispatchOwner = c
                return ensureReturnType(getFn, x.loc)
            }
        }
        checkExpr(x.index, null, true)
        error(x.loc, "a value of type " + tt.name() + " cannot be indexed")
        return tc.errorT
    }

    private fun checkNotNull(e: NotNullExpr, expected: SemType?): SemType {
        allowNullablePrim = true
        val t = checkExpr(e.operand, if (expected != null) tc.nullable(expected) else null, true)
        e.mutates = e.operand.mutates
        if (t.isError()) return tc.errorT
        if (t.isNothing()) return tc.nothingT
        if (t.isKind(SemTypeKind.Null)) return tc.nothingT
        val v = localOf(e.operand)
        if (v != null) narrowNonNull(cur!!.facts, v)
        return tc.nonNull(t)
    }

    private fun checkElvis(e: ElvisExpr, expected: SemType?): SemType {
        allowNullablePrim = true
        val lt = checkExpr(e.lhs, if (expected != null) tc.nullable(expected) else null, true)
        val afterLhs = cur!!.facts.copy()
        val hint = if (expected != null) expected else if (lt.isRef() || lt.isPrimitiveKind()) tc.nonNull(lt) else null
        val rt = checkExpr(e.rhs, hint, true)
        e.mutates = e.lhs.mutates || e.rhs.mutates
        if (rt.isNothing()) {
            cur!!.facts = afterLhs
            val v = localOf(e.lhs)
            if (v != null) narrowNonNull(cur!!.facts, v)
        } else {
            cur!!.facts = intersectFacts(afterLhs, cur!!.facts)
        }
        if (lt.isError() || rt.isError()) return tc.errorT
        if (lt.isNothing()) return lt
        if (lt.isKind(SemTypeKind.Null)) return rt
        return unify(tc.nonNull(lt), rt, e.loc, "'?:'")
    }

    private fun checkIs(e: IsExpr): SemType {
        val ot = checkExpr(e.operand, null, true)
        e.mutates = e.operand.mutates
        val tt = resolveType(e.target, false)
        e.targetType = tt
        val p = poisoned2(ot, tt)
        if (p != null) return p
        if (!ot.isRef()) {
            error(e.loc, "'is' requires a reference operand, found " + ot.name())
            return tc.errorT
        }
        if (!tt.isRef() || tt.isKind(SemTypeKind.Null)) {
            error(e.target.loc, "'is' target must be a reference type, found " + tt.name())
            return tc.errorT
        }
        return tc.boolT
    }

    private fun checkCast(e: CastExpr): SemType {
        val ot = checkExpr(e.operand, null, true)
        e.mutates = e.operand.mutates
        val tt = resolveType(e.target, false)
        e.targetType = tt
        val p = poisoned2(ot, tt)
        if (p != null) return p
        if (!ot.isRef()) {
            error(e.loc, "'as' requires a reference operand, found " + ot.name())
            return tc.errorT
        }
        if (!tt.isRef() || tt.isKind(SemTypeKind.Null)) {
            error(e.target.loc, "'as' target must be a reference type, found " + tt.name())
            return tc.errorT
        }
        if (!e.safe && !tt.nullable) {
            val v = localOf(e.operand)
            if (v != null) narrowFact(cur!!.facts, v, tt)
        }
        return if (e.safe) tc.nullable(tt) else tt
    }

    private fun isRangeElem(t: SemType): Boolean = t.isIntegral() || t.isKind(SemTypeKind.Char)

    private fun checkRange(r: RangeExpr, allowStep: Boolean): SemType {
        val ops = checkOperands(r.start, r.end)
        val st = ops.first
        val et = ops.second
        r.mutates = r.start.mutates || r.end.mutates
        var elem = tc.errorT
        val p = poisoned2(st, et)
        if (p != null) {
            elem = p
        } else if (st !== et || !isRangeElem(st)) {
            error(r.loc, "range bounds must both be Int, Long or Char")
            elem = tc.errorT
        } else {
            elem = st
        }
        val stepExpr = r.step
        if (stepExpr != null) {
            val stepWant = if (elem.isKind(SemTypeKind.Char)) tc.intT else if (elem.isIntegral()) elem else null
            val stt = checkExpr(stepExpr, stepWant, true)
            r.mutates = r.mutates || stepExpr.mutates
            if (!allowStep) {
                error(startOf(stepExpr), "'in' checks on stepped progressions are not supported")
                elem = tc.errorT
            } else if (stepWant != null && !require(stepExpr, stepWant)) {
                elem = tc.errorT
            } else if (stepExpr is IntLitExpr && !stt.isError() && (stepExpr.negative || stepExpr.magnitude == 0L)) {
                error(stepExpr.loc, "step must be positive")
                elem = tc.errorT
            } else if (stt.isNothing() && !elem.isError()) {
                elem = tc.nothingT
            }
        }
        r.type = if (isRangeElem(elem)) tc.rangeOf(elem) else elem
        return elem
    }

    private fun checkBody(body: Expr, expected: SemType?, used: Boolean): SemType {
        if (body is BlockExpr) return checkExpr(body, expected, used)
        pushScope()
        val t = checkExpr(body, expected, used)
        popScope()
        return t
    }

    private fun checkIf(e: IfExpr, expected: SemType?, used: Boolean): SemType {
        e.usedAsValue = used
        val fl = checkCondFlow(e.cond)
        cur!!.facts = fl.t
        val tt = checkBody(e.thenBranch, expected, used)
        val thenEnd = cur!!.facts
        cur!!.facts = fl.f
        val eb = e.elseBranch
        val et = if (eb != null) checkBody(eb, expected, used) else null
        val elseEnd = cur!!.facts
        if (tt.isNothing()) cur!!.facts = elseEnd
        else if (et != null && et.isNothing()) cur!!.facts = thenEnd
        else cur!!.facts = intersectFacts(thenEnd, elseEnd)
        e.mutates = e.cond.mutates || e.thenBranch.mutates || (eb != null && eb.mutates)
        if (e.cond.type!!.isNothing()) return tc.nothingT
        if (!used) return if (et != null && tt.isNothing() && et.isNothing()) tc.nothingT else tc.unitT
        if (et == null) {
            error(e.loc, "'if' must have both main and 'else' branches if used as an expression")
            return tc.errorT
        }
        return unify(tt, et, e.loc, "'if'")
    }

    private fun isSealedCovered(s: ClassSym, covered: HashMap<ClassSym, String>): Boolean {
        if (covered.containsKey(s)) return true
        if (s.isSealed && !s.sealedSubclasses.isEmpty()) {
            for (sub in s.sealedSubclasses) {
                if (!isSealedCovered(sub, covered)) return false
            }
            return true
        }
        return false
    }

    private fun checkWhen(e: WhenExpr, expected: SemType?, used: Boolean): SemType {
        e.usedAsValue = used
        pushScope()
        var subject: SemType? = null
        var subjectLocal: VarSym? = null
        val sv = e.subjectVar
        val se = e.subject
        if (sv != null) {
            checkVarDecl(sv)
            subject = if (sv.sym != null) sv.sym!!.type else tc.errorT
            subjectLocal = sv.sym
            e.mutates = sv.init.mutates
        } else if (se != null) {
            subject = checkExpr(se, null, true)
            subjectLocal = localOf(se)
            e.mutates = se.mutates
        }
        var hasElse = false
        var hasTrue = false
        var hasFalse = false
        var coveredNull = false
        val coveredEnums = HashMap<GlobalSym, String>()
        val coveredSealed = HashMap<ClassSym, String>()
        val isEnumSub = subject != null && subject.isKind(SemTypeKind.Class) && subject.cls!!.isEnum
        val isSealedSub = subject != null && subject.isKind(SemTypeKind.Class) && subject.cls!!.isSealed
        var result: SemType? = null
        var allNothing = true
        var next = cur!!.facts.copy()
        var joined: Facts? = null

        for (i in 0 until e.branches.size()) {
            val br = e.branches[i]
            cur!!.facts = next.copy()
            if (br.isElse) {
                if (hasElse) error(br.loc, "'when' can have only one 'else' branch")
                else if (i + 1 != e.branches.size()) error(br.loc, "'else' must be the last branch of 'when'")
                hasElse = true
            }
            var bodyFacts: Facts? = null
            for (c in br.conds) {
                if (c.kind == WhenCondKind.Is || c.kind == WhenCondKind.NotIs) {
                    val tt = resolveType(c.typeTarget!!, false)
                    c.resolvedType = tt
                    val condTrue = cur!!.facts.copy()
                    if (subjectLocal != null && !tt.isError() && !tt.nullable) {
                        if (c.kind == WhenCondKind.Is) narrowFact(condTrue, subjectLocal, tt)
                        else narrowFact(cur!!.facts, subjectLocal, tt)
                    }
                    if (c.kind == WhenCondKind.Is && isSealedSub && tt.isKind(SemTypeKind.Class) && !tt.nullable) {
                        coveredSealed[tt.cls!!] = ""
                    }
                    bodyFacts = if (bodyFacts != null) intersectFacts(bodyFacts, condTrue) else condTrue
                } else if (c.kind != WhenCondKind.Value) {
                    val ce = c.expr!!
                    if (subject == null) {
                        checkExpr(ce, null, true)
                        error(br.loc, "'in' conditions require a 'when' subject")
                    } else if (ce !is RangeExpr) {
                        checkExpr(ce, null, true)
                        error(startOf(ce), "expected a range after 'in' (for now)")
                    } else {
                        val elem = checkRange(ce, false)
                        if (poisoned2(elem, subject) == null && elem !== subject)
                            error(startOf(ce), "incompatible types: " + subject.name() + " subject and " +
                                ce.type!!.name() + " condition")
                    }
                    bodyFacts = if (bodyFacts != null) intersectFacts(bodyFacts, cur!!.facts.copy()) else cur!!.facts.copy()
                    e.mutates = e.mutates || ce.mutates
                } else if (subject != null) {
                    val ce = c.expr!!
                    val t = checkLiteralOperand(ce, subject)
                    val compat = t === subject ||
                        (subject.isKind(SemTypeKind.String) &&
                         (t.isKind(SemTypeKind.String) || (subject.nullable && t.isKind(SemTypeKind.Null)))) ||
                        (subject.isKind(SemTypeKind.Class) && (assignable(t, subject) || assignable(subject, t)))
                    if (poisoned2(t, subject) == null && !compat)
                        error(startOf(ce), "incompatible types: " + subject.name() + " subject and " + t.name() + " condition")
                    if (ce is BoolLitExpr && subject.isKind(SemTypeKind.Boolean)) {
                        if (ce.value) hasTrue = true else hasFalse = true
                    }
                    if (ce is NullLitExpr) {
                        coveredNull = true
                        if (subjectLocal != null) narrowNonNull(cur!!.facts, subjectLocal)
                    } else if (isEnumSub && ce is MemberExpr) {
                        val eg = ce.enumGlobal
                        if (eg != null && eg.enumOwner === subject.cls && !eg.isEnumEntriesArray) {
                            coveredEnums[eg] = ""
                        }
                    }
                    bodyFacts = if (bodyFacts != null) intersectFacts(bodyFacts, cur!!.facts.copy()) else cur!!.facts.copy()
                    e.mutates = e.mutates || ce.mutates
                } else {
                    val ce = c.expr!!
                    val fl = checkCondFlow(ce)
                    bodyFacts = if (bodyFacts != null) intersectFacts(bodyFacts, fl.t) else fl.t
                    cur!!.facts = fl.f
                    e.mutates = e.mutates || ce.mutates
                }
            }
            next = cur!!.facts.copy()
            if (bodyFacts != null) cur!!.facts = bodyFacts
            val bt = checkBody(br.body, expected, used)
            if (!bt.isNothing()) {
                val jf = joined
                joined = if (jf != null) intersectFacts(jf, cur!!.facts) else cur!!.facts.copy()
                allNothing = false
            }
            e.mutates = e.mutates || br.body.mutates
            if (used) {
                val r = result
                result = if (r != null) unify(r, bt, br.loc, "'when'") else bt
            }
        }
        popScope()

        val enumExh = isEnumSub && coveredEnums.size() == subject!!.cls!!.enumEntries.size() && (!subject.nullable || coveredNull)
        val sealedExh = isSealedSub && isSealedCovered(subject!!.cls!!, coveredSealed) && (!subject.nullable || coveredNull)
        val exhaustive = hasElse || (hasTrue && hasFalse) || enumExh || sealedExh
        if (!exhaustive) {
            val jf = joined
            joined = if (jf != null) intersectFacts(jf, next) else next
        }
        cur!!.facts = joined ?: next
        if (!used) return if (exhaustive && allNothing && !e.branches.isEmpty()) tc.nothingT else tc.unitT
        if (!exhaustive) {
            error(e.loc, "'when' expression must be exhaustive; add an 'else' branch")
            return tc.errorT
        }
        return result ?: tc.unitT
    }

    private fun checkBlock(b: BlockExpr, expected: SemType?, used: Boolean, newScope: Boolean): SemType {
        if (newScope) pushScope()
        var terminates = false
        var value = tc.unitT
        for (i in 0 until b.stmts.size()) {
            val s = b.stmts[i]
            val last = i + 1 == b.stmts.size()
            if (last && used && s is ExprStmt) {
                value = checkExpr(s.expr, expected, true)
                b.mutates = b.mutates || s.expr.mutates
                if (value.isNothing()) terminates = true
                if (value.isKind(SemTypeKind.Range)) value = tc.errorT
                continue
            }
            if (checkStmt(s)) terminates = true
            b.mutates = b.mutates || stmtMutates(s)
        }
        if (newScope) popScope()
        return if (terminates) tc.nothingT else value
    }

    private fun stmtMutates(s: Stmt): Boolean = when (s) {
        is ExprStmt -> s.expr.mutates
        is VarDeclStmt -> s.init.mutates
        else -> true
    }

    private fun checkReturn(r: ReturnExpr): SemType {
        val fn = cur!!.fn
        if (fn == null) {
            val rv = r.value
            if (rv != null) checkExpr(rv, null, true)
            error(r.loc, "'return' is not allowed in a top-level initializer")
            return tc.nothingT
        }
        if (fn.isCtor) {
            val rv = r.value
            if (rv != null) checkExpr(rv, null, true)
            error(r.loc, "'return' is not allowed in a class initializer")
            return tc.nothingT
        }
        val ret = fn.ret
        if (ret == null) {
            val rv = r.value
            if (rv != null) checkExpr(rv, null, true)
            error(r.loc, "'return' is not allowed in '" + fn.name + "' because its return type is inferred from " +
                "the expression body; declare the return type")
            return tc.nothingT
        }
        val rv = r.value
        if (rv != null) {
            checkExpr(rv, ret, true)
            r.mutates = rv.mutates
            require(rv, ret)
        } else if (!ret.isUnit() && !ret.isError()) {
            error(r.loc, "this function must return a value of type " + ret.name())
        }
        return tc.nothingT
    }

    // --- Statements ---

    private fun loopEntryFacts(loop: Stmt): Facts {
        val assigned = HashMap<String, String>()
        collectAssignedStmt(loop, assigned)
        val out = Facts()
        val f = cur!!.facts
        for (i in 0 until f.entries.size()) {
            val e = f.entries[i]
            if (!assigned.containsKey(e.v.name)) out.entries.add(e)
        }
        return out
    }

    private fun checkStmt(s: Stmt): Boolean = when (s) {
        is ExprStmt -> checkExpr(s.expr, null, false).isNothing()
        is VarDeclStmt -> {
            checkVarDecl(s)
            s.init.type!!.isNothing()
        }
        is AssignStmt -> checkAssign(s)
        is WhileStmt -> {
            val entry = loopEntryFacts(s)
            cur!!.facts = entry.copy()
            val fl = checkCondFlow(s.cond)
            cur!!.facts = fl.t
            cur!!.loops.add(LoopInfo())
            checkBody(s.body, null, false)
            val loop = cur!!.loops.pop()
            cur!!.facts = if (loop.hasBreak) entry else fl.f
            val cond = s.cond
            cond.type!!.isNothing() || (cond is BoolLitExpr && cond.value && !loop.hasBreak)
        }
        is DoWhileStmt -> {
            val entry = loopEntryFacts(s)
            cur!!.facts = entry.copy()
            cur!!.loops.add(LoopInfo())
            pushScope()
            val b = s.body
            val bt = if (b is BlockExpr) {
                val r = checkBlock(b, null, false, false)
                b.type = r
                r
            } else {
                checkExpr(b, null, false)
            }
            if (cur!!.loops[cur!!.loops.size() - 1].hasContinue) cur!!.facts = entry.copy()
            val fl = checkCondFlow(s.cond)
            popScope()
            val loop = cur!!.loops.pop()
            cur!!.facts = if (loop.hasBreak) entry else fl.f
            val cond = s.cond
            val bodyExits = bt.isNothing() && !loop.hasContinue
            !loop.hasBreak && (bodyExits || cond.type!!.isNothing() || (cond is BoolLitExpr && cond.value))
        }
        is ForStmt -> checkFor(s)
    }

    private fun checkVarDecl(v: VarDeclStmt) {
        val tn = v.typeNode
        val declared = if (tn != null) resolveType(tn, false) else null
        val t = checkExpr(v.init, declared, true)
        val varType = if (declared != null) {
            require(v.init, declared)
            declared
        } else {
            inferDeclType(t, v.loc, "the type of", v.name)
        }
        val sym = newVar(v.name, varType, v.isVal, v.loc)
        v.sym = sym
        declareLocal(sym)
        if (varType.nullable && !t.nullable && t.isRef()) cur!!.facts.set(sym, tc.nonNull(varType))
    }

    private fun checkAssign(a: AssignStmt): Boolean {
        val target = checkAssignTarget(a.target, "assignment", a.op != null)
        val vt = target.type
        val hint = if (vt != null && !vt.isNothing()) vt else null
        var t = tc.errorT
        val op = a.op
        if (op != null) {
            t = checkLiteralOperand(a.value, hint)
            if (vt != null && poisoned2(vt, t) == null && (vt !== t || !vt.isNumeric())) {
                error(a.loc, "operator '" + binOpText(op) + "=' cannot be applied to " + vt.name() + " and " + t.name())
            }
        } else {
            t = checkExpr(a.value, hint, true)
            if (hint != null) require(a.value, hint)
        }
        val tv = target.v
        if (tv != null) {
            cur!!.facts.erase(tv)
            if (tv.type.nullable && t.isRef() && !t.nullable) cur!!.facts.set(tv, tc.nonNull(tv.type))
        }
        return (vt != null && vt.isNothing()) || t.isNothing()
    }

    private fun checkFor(f: ForStmt): Boolean {
        var elem = tc.errorT
        val iter = f.iterable
        if (iter is RangeExpr) {
            elem = checkRange(iter, true)
        } else if (iter is MemberExpr && iter.name == "indices" && !iter.safe) {
            val rt = checkExpr(iter.receiver, null, true)
            iter.mutates = iter.receiver.mutates
            if (rt.isError()) elem = tc.errorT
            else if (rt.isNothing()) elem = tc.nothingT
            else if (rt.nullable) {
                nullableReceiverError(iter.nameLoc, rt)
                elem = tc.errorT
            } else if (!rt.isKind(SemTypeKind.Array)) {
                error(iter.nameLoc, "unresolved reference 'indices' on " + rt.name())
                elem = tc.errorT
            } else {
                iter.builtin = Builtin.ArrayIndices
                elem = tc.intT
            }
            iter.type = if (elem.isIntegral()) tc.rangeOf(elem) else elem
        } else {
            val t = checkExpr(iter, null, true)
            if (t.isError()) elem = tc.errorT
            else if (t.isNothing()) elem = tc.nothingT
            else if (t.isKind(SemTypeKind.Array) && !t.nullable) elem = t.elem!!
            else if (t.isKind(SemTypeKind.Array)) {
                nullableReceiverError(startOf(iter), t)
                elem = tc.errorT
            } else if (t.isKind(SemTypeKind.String)) {
                error(startOf(iter), "iterating over a String is not supported yet (there is no Char type)")
                elem = tc.errorT
            } else if (t.isKind(SemTypeKind.Class) && !t.nullable) {
                val c = classOf(t)!!
                val sz = findMethod(c, "size")
                val gt = findMethod(c, "get")
                if (sz != null && sz.params.isEmpty() && ensureReturnType(sz, startOf(iter)).isKind(SemTypeKind.Int) &&
                    gt != null && gt.params.size() == 1 && gt.params[0].type.isKind(SemTypeKind.Int)) {
                    checkMemberAccess(sz.owner!!, sz.isPrivate, sz.name, startOf(iter))
                    checkMemberAccess(gt.owner!!, gt.isPrivate, gt.name, startOf(iter))
                    val ge = ensureReturnType(gt, startOf(iter))
                    if (ge.hasValue()) {
                        f.iterSizeFn = sz
                        f.iterGetFn = gt
                        f.iterOwner = c
                        elem = ge
                    } else {
                        error(startOf(iter), "for loops can only iterate over ranges, arrays, and lists")
                        elem = tc.errorT
                    }
                } else {
                    error(startOf(iter), "for loops can only iterate over ranges and arrays (for now)")
                    elem = tc.errorT
                }
            } else {
                error(startOf(iter), "for loops can only iterate over ranges and arrays (for now)")
                elem = tc.errorT
            }
        }
        val vt = f.varType
        if (vt != null) {
            val declared = resolveType(vt, false)
            if (poisoned2(declared, elem) == null && declared !== elem) {
                error(vt.loc, "loop variable type " + declared.name() + " does not match " + elem.name())
            }
        }
        val entry = loopEntryFacts(f)
        cur!!.facts = entry.copy()
        pushScope()
        val sym = newVar(f.varName, elem, true, f.varLoc)
        f.sym = sym
        declareLocal(sym)
        cur!!.loops.add(LoopInfo())
        checkBody(f.body, null, false)
        cur!!.loops.pop()
        popScope()
        cur!!.facts = entry
        return elem.isNothing()
    }
}

fun checkProgram(program: Program, diags: Diagnostics): Boolean =
    Checker(program, diags).run()

// a > b, both read as unsigned 64-bit values.
private fun unsignedGreater(a: Long, b: Long): Boolean =
    if ((a < 0L) != (b < 0L)) a < 0L else a > b

// An unsigned 64-bit value in decimal.
private fun unsignedToString(v: Long): String {
    if (v >= 0L) return longToString(v)
    val q = (v ushr 1) / 5L
    return longToString(q) + longToString(v - q * 10L)
}

private fun intLitText(lit: IntLitExpr): String =
    (if (lit.negative) "-" else "") + unsignedToString(lit.magnitude)

// One byte as a one-character String.
private fun oneByteString(b: Int): String {
    val sb = StringBuilder()
    sb.appendByte(b.toByte())
    return sb.toString()
}

private fun instantiationError(isInterface: Boolean, isSealed: Boolean, name: String): String =
    if (isInterface) "interface '" + name + "' cannot be instantiated"
    else (if (isSealed) "sealed" else "abstract") + " class '" + name + "' cannot be instantiated"

private fun typeArgCountError(kind: String, name: String, want: Int, got: Int): String =
    "generic " + kind + " '" + name + "' expects " + intToString(want) + " type argument" +
        (if (want == 1) "" else "s") + ", got " + intToString(got)

// Whether `s` can be used as an IR function name: [A-Za-z_][A-Za-z0-9_.]*.
private fun validIrIdent(s: String): Boolean {
    if (s.isEmpty()) return false
    for (i in 0 until s.length) {
        val c = s.byteAt(i).toInt() and 0xFF
        val start = (c >= 97 && c <= 122) || (c >= 65 && c <= 90) || c == 95
        if (!start && (i == 0 || !((c >= 48 && c <= 57) || c == 46))) return false
    }
    return true
}
