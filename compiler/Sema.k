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

private fun shownName(fn: FunSym): String = if (fn.name == "__equals") "equals" else fn.name

private fun isEquality(op: BinaryOp): Boolean =
    op == BinaryOp.Eq || op == BinaryOp.Ne || op == BinaryOp.Identical || op == BinaryOp.NotIdentical

private fun conversionBuiltin(n: String): Builtin? = when (n) {
    "toByte" -> Builtin.ToByte
    "toUByte" -> Builtin.ToUByte
    "toShort" -> Builtin.ToShort
    "toUShort" -> Builtin.ToUShort
    "toInt" -> Builtin.ToInt
    "toUInt" -> Builtin.ToUInt
    "toLong" -> Builtin.ToLong
    "toULong" -> Builtin.ToULong
    "toDouble" -> Builtin.ToDouble
    else -> null
}

private fun isPlainIntLit(e: Expr): Boolean = e is IntLitExpr && !e.longSuffix

private fun isBuiltinTypeName(n: String): Boolean = when (n) {
    "Int", "Long", "Double", "Boolean", "Byte", "Char", "Unit", "Nothing", "String",
    "Array", "ImmutableArray", "ReadOnlyArray",
    "Any", "Short", "Float", "UByte", "UShort", "UInt", "ULong" -> true
    else -> false
}

// The array type named `n`, or null.
private fun arrayKindOf(n: String): ArrayKind? = when (n) {
    "Array" -> ArrayKind.Mutable
    "ImmutableArray" -> ArrayKind.Immutable
    "ReadOnlyArray" -> ArrayKind.ReadOnly
    else -> null
}

private fun isReservedIrTypeName(n: String): Boolean = when (n) {
    "i32", "i64", "f64", "bool", "u8", "i8", "i16", "u16", "u32", "u64", "char",
    "ref", "void", "String", "fn", "__kit_cell" -> true
    else -> false
}

private fun locLess(a: SourceLoc, b: SourceLoc): Boolean {
    if (a.file != b.file) return a.file < b.file
    if (a.line != b.line) return a.line < b.line
    return a.col < b.col
}

// --- Collect local names assigned in a loop (for smart-cast invalidation) ---

private fun collectAssigned(s: Stmt, out: HashSet<String>) {
    when (s) {
        is ExprStmt -> collectAssigned(s.expr, out)
        is VarDeclStmt -> collectAssigned(s.init, out)
        is DestructureStmt -> collectAssigned(s.init, out)
        is AssignStmt -> {
            val t = s.target
            if (t is NameExpr) out.add(t.name)
            else collectAssigned(t, out)
            collectAssigned(s.value, out)
        }
        is WhileStmt -> {
            collectAssigned(s.cond, out)
            collectAssigned(s.body, out)
        }
        is DoWhileStmt -> {
            collectAssigned(s.body, out)
            collectAssigned(s.cond, out)
        }
        is ForStmt -> {
            collectAssigned(s.iterable, out)
            collectAssigned(s.body, out)
        }
    }
}

private fun collectAssigned(e: Expr?, out: HashSet<String>) {
    if (e == null) return
    when (e) {
        is UnaryExpr -> collectAssigned(e.operand, out)
        is BinaryExpr -> {
            collectAssigned(e.lhs, out)
            collectAssigned(e.rhs, out)
        }
        is IncDecExpr -> {
            val t = e.target
            if (t is NameExpr) out.add(t.name)
            else collectAssigned(t, out)
        }
        is CallExpr -> for (a in e.args) collectAssigned(a, out)
        is MemberCallExpr -> {
            collectAssigned(e.receiver, out)
            for (a in e.args) collectAssigned(a, out)
        }
        is MemberExpr -> collectAssigned(e.receiver, out)
        is TupleExpr -> for (x in e.elems) collectAssigned(x, out)
        is IndexExpr -> {
            collectAssigned(e.target, out)
            collectAssigned(e.index, out)
        }
        is NotNullExpr -> collectAssigned(e.operand, out)
        is ElvisExpr -> {
            collectAssigned(e.lhs, out)
            collectAssigned(e.rhs, out)
        }
        is IsExpr -> collectAssigned(e.operand, out)
        is CastExpr -> collectAssigned(e.operand, out)
        is RangeExpr -> {
            collectAssigned(e.start, out)
            collectAssigned(e.end, out)
            collectAssigned(e.step, out)
        }
        is IfExpr -> {
            collectAssigned(e.cond, out)
            collectAssigned(e.thenBranch, out)
            collectAssigned(e.elseBranch, out)
        }
        is WhenExpr -> {
            collectAssigned(e.subject, out)
            val sv = e.subjectVar
            if (sv != null) collectAssigned(sv, out)
            for (br in e.branches) {
                for (c in br.conds) collectAssigned(c.expr, out)
                collectAssigned(br.body, out)
            }
        }
        is BlockExpr -> for (s in e.stmts) collectAssigned(s, out)
        is LambdaExpr -> collectAssigned(e.body, out)
        is InvokeExpr -> {
            collectAssigned(e.target, out)
            for (a in e.args) collectAssigned(a, out)
        }
        is ReturnExpr -> collectAssigned(e.value, out)
        is TemplateExpr -> for (p in e.parts) collectAssigned(p, out)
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

private type Flow = (t: Facts, f: Facts)  // facts if true, if false

private class FnState(val fn: FunSym?) {
    val scopes: ArrayList<HashMap<String, VarSym>> = ArrayList<HashMap<String, VarSym>>()
    val loops: ArrayList<LoopInfo> = ArrayList<LoopInfo>()
    var facts: Facts = Facts()
    var ctorInitialized: Int = 2147483647
    var globalInitialized: Int = 2147483647
    var parent: FnState? = null
    var lambda: LambdaExpr? = null
    var expectedRet: SemType? = null
    var inferredRet: SemType? = null
    var hadExplicitReturn: Boolean = false
}

private type AssignTarget = (v: VarSym?, type: SemType?)

private type DeclItem = (loc: SourceLoc, cls: ClassDecl?, fn: FunDecl?)

private type TypeArgsResult = (args: ArrayList<SemType>?, argsChecked: Boolean)

// An instantiation of type parameter `tp` with primitive `arg` at `loc`: an
// error if `tp` turns out to be used as `tp?` (checked at the end).
private type PrimInst = (tp: TypeParamSym, arg: SemType, loc: SourceLoc)

// Cache and set keys, compared by contents.
private type ClassInstKey = (template: ClassDecl, args: ArrayList<SemType>)
private type PrimInstSite = (tp: TypeParamSym, loc: SourceLoc)
private type MemberKey = (owner: String, member: String)

// `target` is instantiated with type parameter `arg` (in generic code): if
// `target` is used nullable, so is `arg`.
private type ParamEdge = (target: TypeParamSym, arg: TypeParamSym)

private class ModRef(val m: Int)

// Generic function or method `decl` (of `owner`) with type arguments `args`.
private type FunInstKey = (decl: FunDecl, owner: ClassSym?, args: ArrayList<SemType>)

private class AliasSym(val decl: TypeAliasDecl) {
    var state: CheckState = CheckState.Pending
    var type: SemType? = null
}

// The hidden class of a tuple shape:
//   class __tuple.x.y<T0, T1>(val x: T0, val y: T1) : Tuple() {
//       operator fun equals(other: ...): Boolean = x == other.x && y == other.y
//       override fun hashCode(): Int = hashOf(x) * 31 + hashOf(y)
//   }
private fun tupleClassDecl(shape: TupleShape): ClassDecl {
    val loc = shape.loc
    val name = shape.className()
    val typeParams = ArrayList<TypeParam>()
    val typeArgs = ArrayList<TypeNode>()
    val params = ArrayList<CtorParam>()
    for (i in 0 until shape.fields.size()) {
        typeParams.add(TypeParam("T$i", loc, null))
        val t = TypeNode("T$i", loc, ArrayList<TypeNode>(), false)
        typeArgs.add(t)
        params.add(CtorParam(CtorParamKind.Val, false, shape.fields[i], loc, t))
    }
    var equal: Expr? = null
    var hash: Expr? = null
    for (f in shape.fields) {
        // Through `this`: a field may have any name, `other` included.
        val theirs = MemberExpr(loc, NameExpr(loc, "__other"), f, loc, false)
        val same = BinaryExpr(loc, BinaryOp.Eq, MemberExpr(loc, ThisExpr(loc), f, loc, false), theirs)
        val eq = equal
        equal = if (eq == null) same else BinaryExpr(loc, BinaryOp.AndAnd, eq, same)
        val args = ArrayList<Expr>()
        args.add(MemberExpr(loc, ThisExpr(loc), f, loc, false))
        val of = CallExpr(loc, "hashOf", ArrayList<TypeNode>(), args)
        val h = hash
        hash = if (h == null) of else BinaryExpr(loc, BinaryOp.Add,
            BinaryExpr(loc, BinaryOp.Mul, h, IntLitExpr(loc, 31L, false, false, false)), of)
    }
    val otherParams = ArrayList<ParamDecl>()
    otherParams.add(ParamDecl("__other", loc, TypeNode(name, loc, typeArgs, false)))
    val equalsFn = FunDecl("__equals", loc, ArrayList<TypeParam>(), otherParams,
        TypeNode("Boolean", loc, ArrayList<TypeNode>(), false), equal, true,
        false, false, false, false, false, false, "")
    equalsFn.isOperator = true
    val hashFn = FunDecl("hashCode", loc, ArrayList<TypeParam>(), ArrayList<ParamDecl>(),
        TypeNode("Int", loc, ArrayList<TypeNode>(), false), hash, true,
        false, false, false, false, true, false, "")
    val members = ArrayList<ClassMember>()
    members.add(ClassMember(ClassMemberKind.Method, null, null, equalsFn))
    members.add(ClassMember(ClassMemberKind.Method, null, null, hashFn))
    val supertypes = ArrayList<SuperTypeEntry>()
    supertypes.add(SuperTypeEntry("Tuple", loc, ArrayList<TypeNode>(), true, ArrayList<Expr>()))
    val decl = ClassDecl(name, loc, typeParams, false, false, false, false, false, false,
        params, supertypes, ArrayList<EnumEntryDecl>(), members)
    decl.tuple = shape
    return decl
}

// The hidden class of `t` if it is a tuple type (nullable or not).
private fun tupleClass(t: SemType?): ClassSym? =
    if (t is ClassType && t.cls.decl.tuple != null) t.cls else null

// A candidate of an overloaded name: `fn` is the method, function or generic
// definition; `params` its parameter types as seen on `owner` (null: top level).
private class Overload(val fn: FunSym, val params: ArrayList<SemType>, val owner: ClassSym?)

private type Chosen = (fn: FunSym, argsChecked: Boolean)

// The nullability of type parameters, checked once every instantiation is
// known. Generic code that instantiates `T` with a non-null parameter `U`
// makes `U` nullable if `T` is used nullable (a ParamEdge). A primitive
// instantiation of a parameter used as `T?` is an error: `T?` is always a
// reference, so it cannot be a primitive.
private class NullableParams {
    private val paramEdges: ArrayList<ParamEdge> = ArrayList<ParamEdge>()
    private val seenParamEdges: HashSet<ParamEdge> = HashSet<ParamEdge>()
    private val primInsts: ArrayList<PrimInst> = ArrayList<PrimInst>()
    private val primInstSites: HashSet<PrimInstSite> = HashSet<PrimInstSite>()

    // Records the type arguments `args` of an instantiation of `tps` at `loc`.
    // Primitive instantiations are reported only if `reportable` (not inside
    // an instance, whose errors are those of the definition).
    fun record(tps: ArrayList<TypeParamSym>, args: ArrayList<SemType>, loc: SourceLoc, reportable: Boolean) {
        for (i in 0 until args.size()) {
            if (i >= tps.size()) break
            val a = args[i]
            val tp = tps[i]
            if (a is ParamType && !a.nullable) {
                val edge: ParamEdge = (tp, a.tp)
                if (seenParamEdges.add(edge)) paramEdges.add(edge)
            } else if (a.isPrimitiveKind() && reportable) {
                if (primInstSites.add((tp, loc))) {
                    primInsts.add((tp, a, loc))
                }
            }
        }
    }

    fun check(diags: Diagnostics) {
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
                diags.error(pi.loc, "nullable type '${pi.arg.name()}?' is not supported yet (it would need boxing)")
        }
    }
}

private fun markNullableUse(t: SemType) {
    if (t is ParamType) t.tp.usedNullable = true
}

// The instances made so far, by template and type arguments (interned types,
// so equal lists are the same instantiation), and the depth of the
// instantiation in progress.
private class InstanceTable {
    val classCache: HashMap<ClassInstKey, ClassSym> = HashMap<ClassInstKey, ClassSym>()
    val funCache: HashMap<FunInstKey, FunSym> = HashMap<FunInstKey, FunSym>()
    // Instances in creation order (their members are checked after the definitions).
    val classes: ArrayList<ClassSym> = ArrayList<ClassSym>()
    val funs: ArrayList<FunSym> = ArrayList<FunSym>()
    var depth: Int = 0
    private val nestSites: HashSet<SourceLoc> = HashSet<SourceLoc>()

    // Reported even inside instances (their expansion is what nests), once per site.
    fun nestsTooDeeply(diags: Diagnostics, loc: SourceLoc, name: String) {
        if (!nestSites.add(loc)) return
        diags.error(loc, "generic instantiation of '$name' nests too deeply")
    }
}

// The top-level declarations of the program, by qualified name (a simple name
// is qualified by Checker.topKey). Filled while declaring; read after.
private class TopLevelNames {
    val aliases: HashMap<String, AliasSym> = HashMap<String, AliasSym>()
    val funs: HashMap<String, FunSym> = HashMap<String, FunSym>()
    val classes: HashMap<String, ClassSym> = HashMap<String, ClassSym>()
    val globals: HashMap<String, GlobalSym> = HashMap<String, GlobalSym>()
    val genericClasses: HashMap<String, ClassDecl> = HashMap<String, ClassDecl>()
    val genericFuns: HashMap<String, FunDecl> = HashMap<String, FunDecl>()
    // Every top-level function of a name (generic ones as their definitions).
    val overloads: HashMap<String, ArrayList<FunSym>> = HashMap<String, ArrayList<FunSym>>()
}

// Packages, imports and visibility: every fully qualified top-level name,
// every package, and per file the explicit imports (simple name or alias ->
// qualified name); the module of each qualified top-level name, `internal`
// top-level names, and `internal` members as "Class#member".
private class PackageScope {
    val declaredNames: HashSet<String> = HashSet<String>()
    val packageNames: HashSet<String> = HashSet<String>()
    val importAliases: ArrayList<HashMap<String, String>> = ArrayList<HashMap<String, String>>()
    val declModule: HashMap<String, ModRef> = HashMap<String, ModRef>()
    val internalNames: HashSet<String> = HashSet<String>()
    val internalMembers: HashSet<MemberKey> = HashSet<MemberKey>()
}

class Checker(val prog: Program, val diags: Diagnostics) {
    private val nullableParams: NullableParams = NullableParams()
    val topLevel: TopLevelNames = TopLevelNames()
    val packageScope: PackageScope = PackageScope()
    private val tc: TypeContext = prog.types
    private val instances: InstanceTable = InstanceTable()
    var typeEnv: HashMap<String, SemType> = HashMap<String, SemType>()
    private var hierarchyStarted: Boolean = false
    // > 0 while declaring or resolving an instance of a generic class: its
    // errors are those of the definition, reported there.
    var suppress: Int = 0
    // The target of the type test being resolved, and its subject (see resolveTestType).
    private var testNode: TypeNode? = null
    private var testSubject: SemType? = null
    private lateinit var body: BodyChecker  // set by run

    fun run(): Boolean {
        body = BodyChecker(this)
        val errsBefore = diags.count()
        collectNames()
        declareAll()
        hierarchyStarted = true
        resolveHierarchy()
        body.checkEnumEntries()
        var gi = 0
        while (gi < prog.globals.size()) {
            val g = prog.globals[gi]
            if (g.state == CheckState.Pending) body.checkGlobal(g)
            gi++
        }
        var fi = 0
        while (fi < prog.funs.size()) {
            val fn = prog.funs[fi]
            if (fn.state == CheckState.Pending) body.checkFunction(fn)
            fi++
        }
        verifyInferredOverrideReturns()
        finishInstances()
        body.checkOverloadReturns()
        nullableParams.check(diags)
        return diags.count() == errsBefore
    }

    fun error(loc: SourceLoc, msg: String) {
        if (suppress == 0) diags.error(loc, msg)
    }

    // Instances' inferred member types come from their definitions, which
    // are all checked now; lowering needs them all.
    private fun finishInstances() {
        var i = 0
        while (i < instances.funs.size()) {
            val fn = instances.funs[i]
            if (fn.ret == null) body.ensureReturnType(fn, fn.definition().decl!!.loc)
            i++
        }
        i = 0
        while (i < instances.classes.size()) {
            val c = instances.classes[i]
            for (p in c.props) if (p.type == null) body.ensureType(p, p.loc)
            for (vs in c.vtable) if (vs.decl.ret == null) body.ensureReturnType(vs.decl, vs.decl.definition().decl!!.loc)
            i++
        }
    }

    fun classOf(base: SemType): ClassSym? {
        if (base is ClassType) return base.cls
        if (base.isKind(SemTypeKind.String)) return prog.stringClass
        if (base.isKind(SemTypeKind.Any)) return prog.anyClass
        if (base is ParamType) {
            val b = base.tp.bound
            if (b != null) return classOf(b)
        }
        return null
    }

    fun checkTopAccess(declFile: Int, isPrivate: Boolean, name: String, loc: SourceLoc) {
        if (isPrivate && declFile != loc.file) {
            error(loc, "cannot access '$name': it is private in another file")
            return
        }
        val dm = prog.moduleOf(declFile)
        val um = prog.moduleOf(loc.file)
        if (dm == um) return
        if (!canSee(um, dm)) {
            error(loc, "cannot access '$name': module '${prog.moduleNames[um]}' does not depend on module " +
                "'${prog.moduleNames[dm]}'")
        } else if (packageScope.internalNames.contains(name)) {
            error(loc, "cannot access '$name': it is internal in module '${prog.moduleNames[dm]}'")
        }
    }

    // --- Generics ---

    private fun displayName(base: String, args: ArrayList<SemType>): String {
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

    private fun displayName(decl: ClassDecl, args: ArrayList<SemType>): String {
        val shape = decl.tuple ?: return displayName(decl.name, args)
        val sb = StringBuilder()
        sb.append("(")
        for (i in 0 until args.size()) {
            if (i > 0) sb.append(", ")
            if (shape.named) sb.append(shape.fields[i]).append(": ")
            sb.append(args[i].name())
        }
        sb.append(")")
        return sb.toString()
    }

    private fun validateTypeParams(tps: ArrayList<TypeParam>) {
        val seen = HashSet<String>()
        for (tp in tps) {
            if (seen.contains(tp.name)) error(tp.loc, "duplicate type parameter '${tp.name}'")
            else seen.add(tp.name)
            if (isBuiltinTypeName(tp.name)) error(tp.loc, "'${tp.name}' cannot be used as a type parameter name")
        }
    }

    fun checkTypeArgValid(t: SemType, loc: SourceLoc): Boolean {
        if (t.isError()) return false
        if (t.isUnit() || t.isNothing()) {
            error(loc, "type '${t.name()}' cannot be used as a type argument")
            return false
        }
        return true
    }

    // The ClassSym of `tpl<args>`: the definition for its own parameters,
    // else an instance (declared from the template's type nodes under
    // `args`; its errors are the definition's, so they are not reported).
    fun instantiateClass(tpl: ClassDecl, args: ArrayList<SemType>, useLoc: SourceLoc): ClassSym? {
        for (a in args) if (a.isError()) return null
        val def = tpl.sym!!
        nullableParams.record(def.typeParams, args, useLoc, suppress == 0)
        val key: ClassInstKey = (tpl, args)
        val cached = instances.classCache[key]
        if (cached != null) return cached
        if (instances.depth >= kMaxInstDepth) {
            instances.nestsTooDeeply(diags, useLoc, tpl.name)
            return null
        }

        val shown = displayName(tpl, args)
        val c = ClassSym(
            prog.allocId(), shown, shown, tpl, tpl, args,
            tpl.isPrivate, tpl.isInterface, tpl.isOpen, tpl.isAbstract, tpl.isSealed, tpl.isEnum, tpl.loc.file
        )
        c.genericDef = def
        c.irPrefix = def.irPrefix
        c.type = tc.classType(c)
        for (i in 0 until tpl.typeParams.size()) {
            c.typeEnv[tpl.typeParams[i].name] = args[i]
        }
        instances.classes.add(c)
        instances.classCache[key] = c

        val savedEnv = typeEnv
        typeEnv = c.typeEnv
        instances.depth++

        for (i in 0 until tpl.typeParams.size()) {
            val bnd = tpl.typeParams[i].bound
            if (bnd != null) {
                val saved = suppress
                suppress++
                val bt = resolveType(bnd)
                suppress = saved
                if (!bt.isError() && !assignable(args[i], bt)) {
                    error(useLoc, "type argument ${args[i].name()} does not satisfy upper bound ${bt.name()}")
                }
            }
        }

        declareClass(c)
        if (hierarchyStarted) {
            resolveSupertypesFor(c)
            resolveHierarchyOne(c)
        }

        instances.depth--
        typeEnv = savedEnv
        return c
    }

    // The FunSym of generic function / method `tpl` with its own type
    // arguments `args` (on `owner`, which may be an instance): the
    // definition for its own parameters, else an instance (signature only).
    fun instantiateFun(tpl: FunDecl, owner: ClassSym?, args: ArrayList<SemType>, useLoc: SourceLoc): FunSym? {
        for (a in args) if (a.isError()) return null
        val key: FunInstKey = (tpl, owner, args)
        val cached = instances.funCache[key]
        if (cached != null) {
            nullableParams.record(cached.definition().ownTypeParams, args, useLoc, suppress == 0)
            return cached
        }
        if (instances.depth >= kMaxInstDepth) {
            instances.nestsTooDeeply(diags, useLoc, tpl.name)
            return null
        }
        // The definition: on the owner's definition (instances have none of their own).
        var defOwner: ClassSym? = owner
        if (owner != null && owner.isInstance()) defOwner = owner.genericDef
        val def = tpl.sym
        if (def == null) return null
        nullableParams.record(def.ownTypeParams, args, useLoc, suppress == 0)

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
        instances.depth++

        for (i in 0 until tpl.typeParams.size()) {
            val bnd = tpl.typeParams[i].bound
            if (bnd != null) {
                val saved = suppress
                suppress++
                val bt = resolveType(bnd)
                suppress = saved
                if (!bt.isError() && !assignable(args[i], bt)) {
                    error(useLoc, "type argument ${args[i].name()} does not satisfy upper bound ${bt.name()}")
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
        instances.funCache[key] = fn

        instances.depth--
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
        fn.ownTypeParams.addAll(tps)
        fn.ownTypeArgs = targs
        instances.funCache[(fd, owner, targs)] = fn
        typeEnv = savedEnv
        return fn
    }

    // Bounds of type parameters (under the current typeEnv, which has them).
    // Only class and interface bounds make a parameter a known reference.
    private fun resolveBounds(tps: ArrayList<TypeParamSym>) {
        for (tp in tps) {
            val bn = tp.boundNode ?: continue
            val bt = resolveType(bn)
            if (bt.isKind(SemTypeKind.Any)) error(bn.loc, "'Any' is not supported as a bound yet")
            if (bt.isKind(SemTypeKind.Class) && !bt.nullable) tp.bound = bt
        }
    }

    // `t` with the type parameters `ps` replaced by `args`.
    private fun subst(t: SemType, ps: ArrayList<TypeParamSym>, args: ArrayList<SemType>, loc: SourceLoc): SemType {
        when (t) {
            is ParamType -> {
                for (i in 0 until ps.size()) {
                    if (ps[i] === t.tp) {
                        val a = args[i]
                        return if (t.nullable) tc.nullable(a) else a
                    }
                }
                return t
            }
            is ArrayType -> {
                val e = subst(t.elem, ps, args, loc)
                if (e === t.elem) return t
                val r = tc.arrayOfKind(e, t.arrayKind)
                return if (t.nullable) tc.nullable(r) else r
            }
            is ClassType -> {
                val c = t.cls
                if (c.genericDef == null) return t
                val nargs = ArrayList<SemType>()
                for (a in c.typeArgs) nargs.add(subst(a, ps, args, loc))
                if (nargs == c.typeArgs) return t
                val saved = suppress
                suppress++
                val inst = instantiateClass(c.genericTemplate!!, nargs, loc)
                suppress = saved
                if (inst == null) return tc.errorT
                val r = inst.type
                return if (t.nullable) tc.nullable(r) else r
            }
            is FuncType -> {
                val nps = ArrayList<SemType>()
                for (p in t.params) nps.add(subst(p, ps, args, loc))
                val nr = subst(t.ret, ps, args, loc)
                if (nps == t.params && nr === t.ret) return t
                val f = tc.funcType(nps, nr)
                return if (t.nullable) tc.nullable(f) else f
            }
            else -> return t
        }
    }

    // A definition's type `t` as seen by instance class `c`.
    fun substFor(c: ClassSym, t: SemType, loc: SourceLoc): SemType =
        subst(t, c.genericDef!!.typeParams, c.typeArgs, loc)

    // A definition's type `t` as seen by instance function `fn`.
    fun substFor(fn: FunSym, t: SemType, loc: SourceLoc): SemType {
        val ps = ArrayList<TypeParamSym>()
        val args = ArrayList<SemType>()
        val own = fn.owner
        if (own != null && own.genericDef != null) {
            ps.addAll(own.genericDef!!.typeParams)
            args.addAll(own.typeArgs)
        }
        for (tp in fn.definition().ownTypeParams) ps.add(tp)
        args.addAll(fn.ownTypeArgs)
        return subst(t, ps, args, loc)
    }

    // --- Types ---

    fun resolveType(tn: TypeNode): SemType {
        val t = resolveBaseType(tn)
        if (t.isError()) return t
        if (!tn.nullable) return t
        if (t.isPrimitiveKind()) {
            error(tn.loc, "nullable type '${t.name()}?' is not supported yet (it would need boxing)")
            return tc.errorT
        }
        if (t.isUnit() || t.isNothing()) {
            error(tn.loc, "type '${t.name()}?' is not supported")
            return tc.errorT
        }
        markNullableUse(t)
        return tc.nullable(t)
    }

    // The target `tn` of a type test (`is`, `!is`, `as`, `as?`, a `when` `is`
    // branch) on a subject of static type `subject` (null: a `when` without a
    // subject). A generic class written without type arguments takes them from
    // the subject; anywhere else this is resolveType.
    fun resolveTestType(tn: TypeNode, subject: SemType?): SemType {
        val savedNode = testNode
        val savedSubject = testSubject
        testNode = tn
        testSubject = subject
        val t = resolveType(tn)
        testNode = savedNode
        testSubject = savedSubject
        return t
    }

    // The generic definition of an instance (or the class itself).
    private fun templateOf(c: ClassSym): ClassSym = c.genericDef ?: c

    // The type arguments of generic class `gtpl` for a type test on a subject
    // of type `subject`, as Kotlin infers them: `x is Fail` with x: Outcome<T>
    // means Fail<T>. They come from the subject's supertypes matched against
    // the supertypes of the definition (`class Ok<T> : Outcome<T>`, whose
    // arguments are written in its own parameters). The type arguments must
    // all be determined: a parameter the subject does not fix, or one it fixes
    // two ways, is an error, and so is a class with no relation to the subject.
    // Returns null after reporting the error.
    private fun inferTestArgs(tn: TypeNode, gtpl: ClassDecl, subject: SemType?): ArrayList<SemType>? {
        val name = gtpl.name
        val hint = "write them out, e.g. '$name<...>'"
        if (subject == null) {
            error(tn.loc, "cannot infer the type arguments of '$name': there is no subject to take them from; $hint")
            return null
        }
        if (subject.isError()) return null
        val s = tc.nonNull(subject)
        if (s !is ClassType) {
            error(tn.loc, "cannot infer the type arguments of '$name' from '${subject.name()}'; $hint")
            return null
        }
        val def = gtpl.sym!!
        val binds = HashMap<TypeParamSym, SemType>()
        if (!sharesSupertype(def, s.cls)) {
            error(tn.loc, "'$name' is not related to '${subject.name()}', so its type arguments cannot be " +
                "inferred from it; $hint")
            return null
        }
        if (!bindFromSupertypes(def, s.cls, binds)) {
            error(tn.loc, "the type arguments of '$name' do not fit '${subject.name()}'; $hint")
            return null
        }
        val out = ArrayList<SemType>()
        for (tp in def.typeParams) {
            val b = binds[tp]
            if (b == null) {
                error(tn.loc, "cannot infer type argument '${tp.name}' of '$name' from '${subject.name()}'; $hint")
                return null
            }
            out.add(b)
        }
        return out
    }

    // Whether the generic definition `a` and class `b` have a supertype in common
    // (other than Any).
    private fun sharesSupertype(a: ClassSym, b: ClassSym): Boolean {
        for (g in superClasses(a)) {
            if (g === prog.anyClass) continue
            for (sc in superClasses(b)) {
                if (templateOf(g) === templateOf(sc)) return true
            }
        }
        return false
    }

    // Matches the supertypes of `pat` (a generic definition, whose supertype
    // arguments are written in its own parameters) against those of class `act`,
    // binding the parameters in `binds`. False if a shared supertype does not fit.
    fun bindFromSupertypes(pat: ClassSym, act: ClassSym, binds: HashMap<TypeParamSym, SemType>): Boolean {
        var fits = true
        for (g in superClasses(pat)) {
            if (g === prog.anyClass) continue
            for (sc in superClasses(act)) {
                if (templateOf(g) !== templateOf(sc)) continue
                for (i in 0 until g.typeArgs.size()) {
                    if (!matchTypeArg(g.typeArgs[i], sc.typeArgs[i], binds)) fits = false
                }
            }
        }
        return fits
    }

    // Whether `act` (a type argument of the subject's class) is `pat` (written in
    // a generic definition's parameters) with each parameter bound in `binds` to
    // what `act` has in its place. A parameter bound twice must bind the same type.
    private fun matchTypeArg(pat: SemType, act: SemType, binds: HashMap<TypeParamSym, SemType>): Boolean {
        if (pat is ParamType) {
            if (pat.nullable && !act.nullable) return false
            val v = if (pat.nullable) tc.nonNull(act) else act
            val prev = binds[pat.tp]
            if (prev != null) return prev === v
            binds[pat.tp] = v
            return true
        }
        if (pat.nullable != act.nullable) return false
        if (pat is ClassType && act is ClassType) {
            if (templateOf(pat.cls) !== templateOf(act.cls)) return false
            for (i in 0 until pat.cls.typeArgs.size()) {
                if (!matchTypeArg(pat.cls.typeArgs[i], act.cls.typeArgs[i], binds)) return false
            }
            return true
        }
        if (pat is ArrayType && act is ArrayType) {
            return pat.arrayKind == act.arrayKind && matchTypeArg(pat.elem, act.elem, binds)
        }
        if (pat is FuncType && act is FuncType) {
            if (pat.params.size() != act.params.size()) return false
            for (i in 0 until pat.params.size()) {
                if (!matchTypeArg(pat.params[i], act.params[i], binds)) return false
            }
            return matchTypeArg(pat.ret, act.ret, binds)
        }
        return pat === act
    }

    // The type an alias stands for, resolved on first use and outside the
    // type parameters of that use.
    private fun aliasType(a: AliasSym, useLoc: SourceLoc): SemType {
        val done = a.type
        if (done != null) return done
        if (a.state == CheckState.InProgress) {
            diags.error(useLoc, "type alias '${a.decl.name}' refers to itself")
            a.type = tc.errorT
            return tc.errorT
        }
        a.state = CheckState.InProgress
        val savedEnv = typeEnv
        val savedSuppress = suppress
        typeEnv = HashMap<String, SemType>()
        suppress = 0
        val t = resolveType(a.decl.target)
        typeEnv = savedEnv
        suppress = savedSuppress
        a.state = CheckState.Done
        // A cycle found on the way has already set it.
        val cycle = a.type
        if (cycle != null) return cycle
        a.type = t
        return t
    }

    private fun resolveBaseType(tn: TypeNode): SemType {
        if (tn.isFunc) {
            val ps = ArrayList<SemType>()
            var bad = false
            for (pn in tn.args) {
                val pt = resolveType(pn)
                if (pt.isError()) {
                    bad = true
                } else if (pt.isUnit() || pt.isNothing()) {
                    error(pn.loc, "function parameter type cannot be ${pt.name()}")
                    bad = true
                } else {
                    ps.add(pt)
                }
            }
            val rt = resolveType(tn.retType!!)
            if (rt.isError() || bad) return tc.errorT
            return tc.funcType(ps, rt)
        }
        val n = tn.name
        val envT = typeEnv[n]
        if (envT != null) {
            if (!tn.args.isEmpty()) {
                error(tn.loc, "type parameter '$n' does not take type arguments")
                return tc.errorT
            }
            return envT
        }
        val arrayKind = arrayKindOf(n)
        if (arrayKind != null) {
            if (tn.args.size() != 1) {
                error(tn.loc, "'$n' needs one type argument")
                return tc.errorT
            }
            val a0 = tn.args[0]
            val elem = resolveType(a0)
            if (elem.isError()) return elem
            if (elem.isNullablePrimitive()) {
                error(a0.loc, "'$n<${elem.name()}>' is not supported")
                return tc.errorT
            }
            if (elem.isUnit() || elem.isNothing()) {
                error(a0.loc, "arrays of ${elem.name()} are not supported")
                return tc.errorT
            }
            return tc.arrayOfKind(elem, arrayKind)
        }
        val nk = topKey(n, tn.loc)
        val gtpl = topLevel.genericClasses[nk]
        if (gtpl != null) {
            checkTopAccess(gtpl.loc.file, gtpl.isPrivate, gtpl.name, tn.loc)
            val args = ArrayList<SemType>()
            if (tn.args.isEmpty() && testNode === tn) {
                args.addAll(inferTestArgs(tn, gtpl, testSubject) ?: return tc.errorT)
            } else {
                if (tn.args.size() != gtpl.typeParams.size()) {
                    error(tn.loc, typeArgCountError(if (gtpl.isInterface) "interface" else "class", gtpl.name,
                        gtpl.typeParams.size(), tn.args.size()))
                    return tc.errorT
                }
                for (a in tn.args) {
                    val at = resolveType(a)
                    if (!checkTypeArgValid(at, a.loc)) return tc.errorT
                    args.add(at)
                }
            }
            val inst = instantiateClass(gtpl, args, tn.loc) ?: return tc.errorT
            return inst.type
        }
        val alias = topLevel.aliases[nk]
        if (alias != null) {
            checkTopAccess(alias.decl.loc.file, alias.decl.isPrivate, alias.decl.name, tn.loc)
            if (!tn.args.isEmpty()) {
                error(tn.loc, "type '$n' does not take type arguments")
                return tc.errorT
            }
            return aliasType(alias, tn.loc)
        }
        if (!tn.args.isEmpty()) {
            error(tn.loc, "type '$n' does not take type arguments")
            return tc.errorT
        }
        return when (n) {
            "Int" -> tc.intT
            "Long" -> tc.longT
            "Double" -> tc.doubleT
            "Boolean" -> tc.boolT
            "Byte" -> tc.byteT
            "Char" -> tc.charT
            "UByte" -> tc.ubyteT
            "Short" -> tc.shortT
            "UShort" -> tc.ushortT
            "UInt" -> tc.uintT
            "ULong" -> tc.ulongT
            "Unit" -> tc.unitT
            "Nothing" -> tc.nothingT
            "String" -> tc.stringT
            "Any" -> tc.anyT
            else -> {
                val c = topLevel.classes[nk]
                if (c != null) {
                    checkTopAccess(c.fileId, c.isPrivate, c.name, tn.loc)
                    c.type
                } else {
                    error(tn.loc, "unresolved type '$n'")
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

    fun findProp(c: ClassSym, name: String): PropSym? {
        var cur: ClassSym? = c
        while (cur != null) {
            val p = cur.propsByName[name]
            if (p != null) return p
            cur = cur.parent
        }
        return null
    }

    fun findMethod(c: ClassSym, name: String): FunSym? {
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
        val top = prog.anyClass
        return if (c.isInterface && top != null) top.methodsByName[name] else null
    }

    fun findGenericMethodOwner(c: ClassSym, name: String): ClassSym? {
        var cur: ClassSym? = c
        while (cur != null) {
            if (cur.genericMethods.containsKey(name)) return cur
            cur = cur.parent
        }
        return null
    }

    fun assignable(from: SemType, to: SemType): Boolean {
        if (from === to || from.isError() || from.isNothing() || to.isError()) return true
        if (from.isKind(SemTypeKind.Null)) return to.nullable
        if (from.nullable && !to.nullable) return false
        val fb = tc.nonNull(from)
        val tb = tc.nonNull(to)
        if (fb === tb) return true
        if (tb.isKind(SemTypeKind.Any)) return from.isRef()
        if (fb is ClassType && tb is ClassType) {
            return isSubtypeClass(fb.cls, tb.cls)
        }
        if (fb is ArrayType && tb is ArrayType) {
            return tb.arrayKind == ArrayKind.ReadOnly && fb.elem === tb.elem
        }
        if (fb is ParamType && !tb.isParam()) {
            val bound = fb.tp.bound
            if (bound != null) return assignable(bound, tb)
        }
        return false
    }

    fun join(aIn: SemType, bIn: SemType): SemType? {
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
            if ((ab.isKind(SemTypeKind.Any) && b.isRef()) || (bb.isKind(SemTypeKind.Any) && a.isRef())) {
                return if (nul) tc.nullable(tc.anyT) else tc.anyT
            }
            if (ab is ArrayType && bb is ArrayType && ab.elem === bb.elem) {
                val view = tc.arrayOfKind(ab.elem, ArrayKind.ReadOnly)
                return if (nul) tc.nullable(view) else view
            }
            if (ab is ClassType && bb is ClassType) {
                val ca = ab.cls
                val cb = bb.cls
                if (isSubtypeClass(ca, cb)) return if (nul) tc.nullable(bb) else bb
                if (isSubtypeClass(cb, ca)) return if (nul) tc.nullable(ab) else ab
                val ancestors = HashSet<ClassSym>()
                var p: ClassSym? = ca
                while (p != null && p !== prog.anyClass) {
                    ancestors.add(p)
                    p = p.parent
                }
                var q: ClassSym? = cb
                while (q != null) {
                    if (ancestors.contains(q)) {
                        val qt = q.type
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
                    val cit = ci.type
                    return if (nul) tc.nullable(cit) else cit
                }
            }
        }
        return null
    }

    fun narrowFact(f: Facts, v: VarSym, narrowed: SemType) {
        if (v.boxed || narrowed.isError() || narrowed.isNothing()) return
        val curT = f.find(v) ?: v.type
        if (narrowed !== curT && assignable(narrowed, curT)) f.set(v, narrowed)
    }

    fun narrowNonNull(f: Facts, v: VarSym) {
        if (v.boxed) return
        val curT = f.find(v) ?: v.type
        if (curT.nullable && !curT.isKind(SemTypeKind.Null)) f.set(v, tc.nonNull(curT))
    }

    fun intersectFacts(a: Facts, b: Facts): Facts {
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

    fun newVar(name: String, type: SemType, isVal: Boolean, loc: SourceLoc): VarSym =
        VarSym(prog.allocId(), name, type, isVal, loc)

    // --- Packages and imports ---

    private fun noteDecl(name: String, loc: SourceLoc, isInternal: Boolean) {
        packageScope.declaredNames.add(name)
        if (isInternal) packageScope.internalNames.add(name)
        val m = prog.moduleOf(loc.file)
        val prev = packageScope.declModule[name]
        if (prev == null) {
            packageScope.declModule[name] = ModRef(m)
        } else if (prev.m != m) {
            error(loc, "'$name' is declared in both module '${prog.moduleNames[prev.m]}' and module " +
                "'${prog.moduleNames[m]}' (equal names in different modules are not supported yet)")
        }
    }

    private fun collectNames() {
        val shapes = HashSet<String>()
        for (shape in prog.file.tuples) {
            if (shapes.add(shape.className())) prog.file.classes.add(tupleClassDecl(shape))
        }
        for (a in prog.file.aliases) noteDecl(a.name, a.loc, a.isInternal)
        for (c in prog.file.classes) {
            noteDecl(c.name, c.loc, c.isInternal)
            for (p in c.params) if (p.isInternal) packageScope.internalMembers.add((c.name, p.name))
            for (mb in c.members) {
                val pd = mb.prop
                if (pd != null && pd.isInternal) packageScope.internalMembers.add((c.name, pd.name))
                val md = mb.method
                if (md != null && md.isInternal) packageScope.internalMembers.add((c.name, md.name))
            }
        }
        for (f in prog.file.funs) noteDecl(f.name, f.loc, f.isInternal)
        for (g in prog.file.globals) noteDecl(g.name, g.loc, g.isInternal)
        for (f in prog.files) {
            var p = f.pkg
            while (!p.isEmpty()) {
                packageScope.packageNames.add(p)
                val dot = lastDot(p)
                p = if (dot < 0) "" else p.substring(0, dot)
            }
        }
        for (f in prog.files) {
            val aliases = HashMap<String, String>()
            packageScope.importAliases.add(aliases)
            for (imp in f.imports) {
                if (imp.star) {
                    if (!packageScope.packageNames.contains(imp.path)) error(imp.loc, "unresolved import: package " +
                        "'${imp.path}' does not exist")
                    continue
                }
                if (!packageScope.declaredNames.contains(imp.path)) {
                    error(imp.loc, "unresolved import '${imp.path}'")
                    continue
                }
                val simple = if (imp.alias.isEmpty()) imp.path.substring(lastDot(imp.path) + 1) else imp.alias
                val prev = aliases[simple]
                if (prev != null && prev != imp.path) {
                    error(imp.loc, "conflicting imports: '$simple' is already imported as '$prev'")
                    continue
                }
                aliases[simple] = imp.path
            }
        }
    }

    // Whether code in module `from` may use declarations of module `to`: its
    // own module, std, its dependencies (an unrestricted module sees all).
    private fun canSee(from: Int, to: Int): Boolean {
        if (from == to || to == 0 || !prog.moduleRestricted[from]) return true
        val toName = prog.moduleNames[to]
        for (d in prog.moduleDeps[from]) if (d == toName) return true
        return false
    }

    private fun visibleName(k: String, loc: SourceLoc): Boolean {
        if (!packageScope.declaredNames.contains(k)) return false
        val dm = packageScope.declModule[k] ?: return true
        return canSee(prog.moduleOf(loc.file), dm.m)
    }

    // The qualified name a simple top-level name refers to in the file of
    // `loc`: an explicit import, then the file's own package, then star
    // imports (more than one match is ambiguous), then the root package.
    fun topKey(name: String, loc: SourceLoc): String {
        if (packageScope.declaredNames.contains(name) && lastDot(name) >= 0) return name  // already qualified
        val fi = loc.file
        if (fi < 0 || fi >= prog.files.size()) return name
        val al = packageScope.importAliases[fi][name]
        if (al != null) return al
        val file = prog.files[fi]
        if (!file.pkg.isEmpty()) {
            val own = "${file.pkg}.$name"
            if (visibleName(own, loc)) return own
        }
        var found = ""
        for (imp in file.imports) {
            if (!imp.star) continue
            val k = "${imp.path}.$name"
            if (!visibleName(k, loc)) continue
            if (found.isEmpty()) {
                found = k
            } else if (found != k) {
                error(loc, "'$name' is ambiguous: both '$found' and '$k' are imported")
                return found
            }
        }
        return if (found.isEmpty()) name else found
    }

    // --- Declaration pass ---

    private fun declareAll() {
        for (decl in prog.file.classes) {
            val stdString = decl.name == "String" && prog.isStdlib(decl.loc.file)
            val stdAny = decl.name == "Any" && prog.isStdlib(decl.loc.file)
            if (!stdString && !stdAny && (isBuiltinTypeName(decl.name) || isReservedIrTypeName(decl.name))) {
                error(decl.loc, "'${decl.name}' cannot be used as a class name")
                continue
            }
            if (!decl.typeParams.isEmpty()) {
                validateTypeParams(decl.typeParams)
                if (topLevel.classes.containsKey(decl.name) || topLevel.genericClasses.containsKey(decl.name)) {
                    error(decl.loc, "class '${decl.name}' is already declared")
                    continue
                }
                topLevel.genericClasses[decl.name] = decl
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
                    prog.allocId(), decl.name, displayName(decl, targs), decl, decl, targs,
                    decl.isPrivate, decl.isInterface, decl.isOpen, decl.isAbstract,
                    decl.isSealed, decl.isEnum, decl.loc.file
                )
                def.genericDef = def
                if (decl.tuple == null) def.irPrefix = prog.irPrefixOfFile(decl.loc.file)
                for (i in 0 until tps.size()) {
                    def.typeParams.add(tps[i])
                    def.typeEnv[tps[i].name] = targs[i]
                }
                def.type = tc.classType(def)
                decl.sym = def
                prog.classes.add(def)
                instances.classCache[(decl, targs)] = def
                continue
            }
            val c = ClassSym(
                prog.allocId(), decl.name, "", decl, null, ArrayList<SemType>(),
                decl.isPrivate, decl.isInterface, decl.isOpen, decl.isAbstract,
                decl.isSealed, decl.isEnum, decl.loc.file
            )
            if (!stdString && !stdAny) c.irPrefix = prog.irPrefixOfFile(decl.loc.file)
            decl.sym = c
            c.type = if (stdString) tc.stringT else if (stdAny) tc.anyT else tc.classType(c)
            if (stdString) prog.stringClass = c
            if (stdAny) prog.anyClass = c
            prog.classes.add(c)
            if (topLevel.classes.containsKey(c.name) || topLevel.genericClasses.containsKey(c.name)) {
                error(decl.loc, "class '${c.name}' is already declared")
            } else {
                topLevel.classes[c.name] = c
            }
        }

        for (c in prog.classes) {
            if (!c.isGenericDef()) continue
            val savedEnv = typeEnv
            typeEnv = c.typeEnv
            resolveBounds(c.typeParams)
            typeEnv = savedEnv
        }

        for (a in prog.file.aliases) {
            if (isBuiltinTypeName(a.name) || isReservedIrTypeName(a.name)) {
                error(a.loc, "'${a.name}' cannot be used as a type name")
            } else if (topLevel.classes.containsKey(a.name) || topLevel.genericClasses.containsKey(a.name) ||
                topLevel.aliases.containsKey(a.name)) {
                error(a.loc, "type '${a.name}' is already declared")
            } else {
                topLevel.aliases[a.name] = AliasSym(a)
            }
        }
        // Resolve unused aliases too, to report their errors.
        for (a in prog.file.aliases) {
            val sym = topLevel.aliases[a.name]
            if (sym != null) aliasType(sym, a.loc)
        }

        // Sort globals by (file, line, col) via insertion sort (stable).
        val gDecls = ArrayList<GlobalDecl>()
        gDecls.addAll(prog.file.globals)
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
                val rt = resolveType(tn)
                if (rt.isUnit() || rt.isNothing()) {
                    error(tn.loc, "properties of type ${rt.name()} are not supported")
                    gt = tc.errorT
                } else {
                    gt = rt
                }
            }
            val g = GlobalSym(
                prog.allocId(), gd.name, gt, gd.isVal, gd.isPrivate, gd.loc,
                prog.globals.size(), gd, null, 0, false
            )
            g.irName = prog.irPrefixOfFile(gd.loc.file) + gd.name
            gd.sym = g
            prog.globals.add(g)
            if (topLevel.globals.containsKey(g.name)) error(gd.loc, "top-level property '${g.name}' is already " +
                "declared")
            else topLevel.globals[g.name] = g
        }

        // Names declared by more than one top-level function.
        val funNames = HashSet<String>()
        val repeated = HashSet<String>()
        for (f in prog.file.funs) if (!funNames.add(f.name)) repeated.add(f.name)

        // Sort classes and functions together in source order.
        val items = ArrayList<DeclItem>()
        for (c in prog.file.classes) items.add((c.loc, c, null))
        for (f in prog.file.funs) items.add((f.loc, null, f))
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
                val generic = !fd.typeParams.isEmpty()
                if (generic) {
                    validateTypeParams(fd.typeParams)
                    if (fd.isExternal) error(fd.loc, "'external' functions cannot have type parameters")
                }
                if (fd.name == "__kit_init") error(fd.loc, "function name '__kit_init' is reserved for module initialization")
                if (topLevel.classes.containsKey(fd.name) || topLevel.genericClasses.containsKey(fd.name)) {
                    error(fd.loc, "function '${fd.name}' conflicts with the constructor of class '${fd.name}'")
                }
                declareTopFun(fd, generic, repeated.contains(fd.name))
            }
        }

        val aeq = topLevel.funs["anyEquals"]
        if (aeq != null && prog.isStdlib(aeq.fileId)) prog.anyEqualsFn = aeq
        val seq = topLevel.funs["stringEquals"]
        if (seq != null && prog.isStdlib(seq.fileId)) prog.stringEqualsFn = seq
        val sc = prog.stringClass
        if (sc != null) prog.stringPlusFn = sc.methodsByName["plus"]
    }

    private fun declareTopFun(fd: FunDecl, generic: Boolean, overloaded: Boolean) {
        val fn = if (generic) declareGenericDef(fd, null) else declareFun(fd, null, "", false)
        var set = topLevel.overloads[fd.name]
        if (set == null) {
            set = ArrayList<FunSym>()
            topLevel.overloads[fd.name] = set
        }
        if (overloaded) {
            if (fd.name == "main") error(fd.loc, "conflicting overloads: 'main' cannot be overloaded")
            val key = sigKey(paramTypes(fn), fn.ownTypeParams)
            for (other in set) {
                // Overloads are in one module; `collectNames` reports the others.
                if (prog.moduleOf(other.fileId) != prog.moduleOf(fn.fileId)) return
                if (sigKey(paramTypes(other), other.ownTypeParams) == key) {
                    error(fd.loc, "conflicting overloads: function '${fd.name}' is already declared with these " +
                        "parameter types")
                    return
                }
            }
            if (fd.nativeName.isEmpty()) {
                if (fd.isExternal) error(fd.loc, "overloaded 'external' functions need '@Native' names")
                fn.irName = "${fn.irName}\$$key"
            }
        }
        set.add(fn)
        if (generic) {
            if (!topLevel.genericFuns.containsKey(fd.name)) topLevel.genericFuns[fd.name] = fd
        } else if (!topLevel.funs.containsKey(fd.name)) {
            topLevel.funs[fd.name] = fn
        }
    }

    // `inst`: a member of an instance (or an instance of a generic function):
    // signature only, not checked or lowered, and not `decl.sym`.
    private fun declareFun(decl: FunDecl, owner: ClassSym?, explicitIrName: String, inst: Boolean): FunSym {
        if (decl.isOperator && (owner == null || decl.name != "__equals")) {
            error(decl.loc, "'operator' is only allowed on 'equals' member functions")
        }
        val irName = if (!explicitIrName.isEmpty()) explicitIrName
                     else if (!decl.nativeName.isEmpty()) decl.nativeName
                     else if (owner != null) "${owner.irBase()}::${decl.name}"
                     else prog.irPrefixOfFile(decl.loc.file) + decl.name
        val fn = FunSym(
            prog.allocId(), decl.name, irName, decl, owner,
            false, false, decl.isExternal, decl.isPrivate,
            decl.isOpen || (owner != null && owner.isInterface),
            decl.isAbstract, decl.isOverride, decl.isFinal, decl.loc.file
        )
        if (decl.isExternal && !validIrIdent(irName))
            error(decl.loc, "invalid @Native symbol name '$irName'")
        if (inst) {
            fn.isInstance = true
            instances.funs.add(fn)
        } else {
            decl.sym = fn
        }
        if (owner != null) {
            fn.thisVar = newVar("this", owner.type, true, decl.loc)
            fn.typeEnv = owner.typeEnv
        }
        for (p in decl.params) {
            var t = resolveType(p.typeNode)
            if (t.isUnit() || t.isNothing()) {
                error(p.typeNode.loc, "parameters of type ${t.name()} are not supported")
                t = tc.errorT
            }
            fn.params.add(newVar(p.name, t, true, p.loc))
        }
        val rt = decl.retType
        if (rt != null) fn.ret = resolveType(rt)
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
            error(loc, "property '$name' is already declared in class '${c.name}'")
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
                prog.allocId(), c.name, "${c.irBase()}::init", null, c,
                true, false, false, c.isPrivate, false, false, false, false, c.fileId
            )
            ctor.ret = c.type
            ctor.thisVar = newVar("this", c.type, true, decl.loc)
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
            val pnames = HashSet<String>()
            for (param in decl.params) {
                var t = resolveType(param.typeNode)
                if (t.isUnit() || t.isNothing()) {
                    error(param.typeNode.loc, "parameters of type ${t.name()} are not supported")
                    t = tc.errorT
                }
                if (pnames.contains(param.name)) error(param.loc, "conflicting declarations: parameter " +
                    "'${param.name}' is already declared")
                else pnames.add(param.name)
                ctor.params.add(newVar(param.name, t, true, param.loc))
                if (param.kind != CtorParamKind.Plain) {
                    addProp(c, param.name, t, param.kind == CtorParamKind.Val, param.isPrivate, param.loc, null)
                }
            }
            if (c.isInheritable()) {
                val ib = FunSym(
                    prog.allocId(), "${c.name}.__init_body", "${c.irBase()}::__init_body", null, c,
                    false, true, false, false, false, false, false, false, c.fileId
                )
                ib.ret = tc.unitT
                ib.thisVar = ctor.thisVar
                ib.params.addAll(ctor.params)
                ib.state = CheckState.Done
                c.initBody = ib
                if (inst) ib.isInstance = true
                else prog.funs.add(ib)
            }
        }
        val declaredSigs = HashSet<String>()  // name and parameter types of each method
        for (m in decl.members) {
            if (m.kind == ClassMemberKind.Property) {
                val pd = m.prop!!
                var t: SemType? = null
                val ptn = pd.typeNode
                if (ptn != null) {
                    val rt = resolveType(ptn)
                    if (rt.isUnit() || rt.isNothing()) {
                        error(ptn.loc, "properties of type ${rt.name()} are not supported")
                        t = tc.errorT
                    } else {
                        t = rt
                        if (pd.init == null && !rt.isError() && (!rt.isRef() || rt.nullable)) {
                            error(ptn.loc, "'lateinit' needs a non-null reference type, not ${rt.name()}")
                            t = tc.errorT
                        }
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
                    if (!c.genericMethods.containsKey(md.name)) c.genericMethods[md.name] = md
                    if (!inst) {
                        val def = declareGenericDef(md, c)
                        if (declaredSigs.add("${md.name}(${sigKey(paramTypes(def), def.ownTypeParams)}"))
                            c.genericDefs.add(def)
                        else duplicateMethod(md, c)
                    }
                    continue
                }
                val fn = declareFun(md, c, if (inst) "${c.irBase()}::${md.name}" else "", inst)
                c.declaredFuns.add(fn)
                if (fn.name == "init") error(md.loc, "a method cannot be named 'init' in kit (the name is used by the constructor)")
                // Substitution may make an instance's overloads equal; calls report that.
                if (!declaredSigs.add("${fn.name}(${sigKey(paramTypes(fn), fn.ownTypeParams)}") && !inst) {
                    duplicateMethod(md, c)
                } else {
                    c.methods.add(fn)
                    if (!c.methodsByName.containsKey(fn.name)) c.methodsByName[fn.name] = fn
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
                    prog.allocId(), "${c.name}.${entry.name}", c.type, true, c.isPrivate,
                    entry.loc, prog.globals.size(), null, c, i, false
                )
                g.state = CheckState.Done
                g.irName = "${c.irBase()}::${entry.name}"
                prog.globals.add(g)
                c.enumEntries.add(g)
                if (c.enumEntriesByName.containsKey(entry.name)) {
                    error(entry.loc, "enum entry '${entry.name}' is already declared in enum class '${c.name}'")
                } else {
                    c.enumEntriesByName[entry.name] = g
                }
            }
            val eg = GlobalSym(
                prog.allocId(), "${c.name}.entries", tc.arrayOf(c.type), true, c.isPrivate,
                decl.loc, prog.globals.size(), null, c, 0, true
            )
            eg.state = CheckState.Done
            eg.irName = "${c.irBase()}::entries"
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
        val seenIfaces = HashSet<ClassSym>()
        for (st in c.decl.supertypes) {
            var sup: ClassSym? = null
            val stKey = topKey(st.name, st.loc)
            val gtpl = topLevel.genericClasses[stKey]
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
                    val at = resolveType(ta)
                    if (!checkTypeArgValid(at, ta.loc)) {
                        ok = false
                        break
                    }
                    targs.add(at)
                }
                if (!ok) continue
                sup = instantiateClass(gtpl, targs, st.loc)
            } else {
                val found = topLevel.classes[stKey]
                if (found != null) {
                    if (!st.typeArgs.isEmpty()) {
                        error(st.loc, "type '${st.name}' does not take type arguments")
                        continue
                    }
                    checkTopAccess(found.fileId, found.isPrivate, found.name, st.loc)
                    sup = found
                } else {
                    error(st.loc, "unresolved supertype '${st.name}'")
                    continue
                }
            }
            if (sup == null) continue
            if (sup === c) {
                error(st.loc, "type '${c.prettyName()}' cannot inherit from itself")
                continue
            }
            if (sup.isInterface) {
                if (st.hasCtorCall) error(st.loc, "interface '${sup.prettyName()}' does not have a constructor")
                if (seenIfaces.contains(sup)) {
                    error(st.loc, "type '${c.prettyName()}' lists interface '${sup.prettyName()}' more than once")
                    continue
                }
                seenIfaces.add(sup)
                c.interfaces.add(sup)
                if (sup.isSealed) addSealedSub(sup, c)
            } else {
                if (c.isInterface) {
                    error(st.loc, "interface '${c.prettyName()}' cannot extend class '${sup.prettyName()}'")
                    continue
                }
                if (c.isEnum) {
                    error(st.loc, "enum class '${c.prettyName()}' cannot extend class '${sup.prettyName()}'")
                    continue
                }
                if (c.parent != null) {
                    error(st.loc, "class '${c.prettyName()}' cannot inherit from multiple classes")
                    continue
                }
                if (!sup.isInheritable()) {
                    error(st.loc, "cannot inherit from final class '${sup.prettyName()}'")
                    continue
                }
                if (!st.hasCtorCall) error(st.loc, "superclass '${sup.prettyName()}' must be initialized with " +
                    "'()'")
                c.parent = sup
                c.superArgs = st.ctorArgs
                if (sup.isSealed) addSealedSub(sup, c)
            }
        }
        typeEnv = savedEnv
    }

    private fun checkSigMatch(subFn: FunSym, baseFn: FunSym, baseName: String) {
        if (subFn.params.size() != baseFn.params.size()) {
            error(subFn.decl!!.loc, "'${subFn.name}' overrides '$baseName.${baseFn.name}' with a different " +
                "parameter count")
            return
        }
        for (i in 0 until subFn.params.size()) {
            if (subFn.params[i].type !== baseFn.params[i].type) {
                error(subFn.params[i].loc, "parameter type mismatch in override '${shownName(subFn)}'")
            }
        }
        val sr = subFn.ret
        val br = baseFn.ret
        if (sr == null && br != null) {
            subFn.ret = br
        } else if (sr != null && br != null && sr !== br) {
            error(subFn.decl!!.loc, "return type of '${subFn.name}' is ${sr.name()}, expected ${br.name()}")
        }
    }

    // How `==` compares non-null references of types `lb` and `rb`; null: by
    // reference, or by content for two Strings.
    fun equalityOf(lb: SemType, rb: SemType): Equality? {
        if (lb.isKind(SemTypeKind.String) && rb.isKind(SemTypeKind.String)) return null
        val lc = classOf(lb)
        val q = if (lc != null) lc.equality else null
        if (q != null) return Equality(q, lc, !assignable(rb, q.params[0].type))
        // The object may be of a class that declares `equals`.
        val open = lc != null && (lc === prog.anyClass || lc.isInterface || lc.isInheritable())
        return if (open) Equality(null, null, false) else null
    }

    // `c.equality`, and the rules for `operator fun equals`: at most one per
    // hierarchy, taking the declaring type, together with `hashCode()`.
    private fun resolveEquality(c: ClassSym) {
        var base: FunSym? = null
        val par = c.parent
        if (par != null) base = par.equality
        for (iface in c.interfaces) {
            val q = iface.equality ?: continue
            val b = base
            if (b == null) {
                base = q
            } else if (b.params[0].type !== q.params[0].type) {
                error(c.decl.loc, "'${c.prettyName()}' inherits more than one 'operator fun equals'")
            }
        }
        c.equality = base
        val plain = c.methodsByName["equals"]
        if (plain != null && c !== prog.anyClass) {
            error(plain.decl!!.loc, "declare 'operator fun equals' instead; 'equals(Any)' is generated")
        }
        val own = c.methodsByName["__equals"]
        var equalsCount = 0
        for (m in c.methods) if (m.name == "__equals") equalsCount++
        if (equalsCount > 1) error(c.decl.loc, "'${c.prettyName()}' declares more than one 'operator fun equals'")
        if (own == null) {
            // Inherited from an interface: Any's identity hash would not match it.
            val top = prog.anyClass
            if (base != null && top != null && !c.isInterface && !c.isAbstract && !c.isSealed) {
                val h = findByArity(c, "hashCode", 0)
                if (h != null && h.owner === top) {
                    error(c.decl.loc, "'${c.prettyName()}' has 'operator fun equals' and needs 'hashCode()'")
                }
            }
            return
        }
        val d = own.decl!!
        if (c.isEnum) error(d.loc, "enum classes cannot declare 'operator fun equals'")
        if (own.isPrivate) error(d.loc, "'operator fun equals' cannot be private")
        val ret = own.ret
        if (own.params.size() != 1 || ret == null || ret !== tc.boolT) {
            error(d.loc, "'operator fun equals' takes one parameter and must declare ': Boolean'")
            return
        }
        if (base == null && own.params[0].type !== c.type) {
            error(own.params[0].loc, "the parameter of 'operator fun equals' must have type ${c.type.name()}")
            return
        }
        val h = declaredByArity(c, "hashCode", 0)
        val hr = if (h != null) h.ret else null
        // An override keeps the inherited hashCode() unless it declares its own.
        if (base == null && (h == null || !h.params.isEmpty() || h.isPrivate || hr == null || hr !== tc.intT)) {
            error(d.loc, "'${c.prettyName()}' declares 'operator fun equals' and needs 'fun hashCode(): Int'")
        }
        c.equality = own
    }

    private fun hasIfaceCycle(cur: ClassSym, target: ClassSym, seen: HashSet<ClassSym>): Boolean {
        if (cur === target) return true
        if (seen.contains(cur)) return false
        seen.add(cur)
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
        val top = prog.anyClass
        if (top != null && !c.isInterface && c !== top && c.parent == null) c.parent = top

        val par0 = c.parent
        if (par0 != null) {
            val seen = HashSet<ClassSym>()
            seen.add(c)
            var p: ClassSym? = par0
            while (p != null) {
                if (seen.contains(p)) {
                    error(c.decl.loc, "inheritance cycle involving class '${c.prettyName()}'")
                    c.parent = null
                    c.superArgs = null
                    break
                }
                seen.add(p)
                p = p.parent
            }
        }
        if (c.isInterface) {
            var idx = 0
            while (idx < c.interfaces.size()) {
                val seen = HashSet<ClassSym>()
                if (hasIfaceCycle(c.interfaces[idx], c, seen)) {
                    error(c.decl.loc, "inheritance cycle involving interface '${c.prettyName()}'")
                    c.interfaces.removeAt(idx)
                } else {
                    idx++
                }
            }
        }

        val par = c.parent
        if (par != null) resolveHierarchyOne(par)
        for (iface in c.interfaces) resolveHierarchyOne(iface)

        val seenAll = HashSet<ClassSym>()
        if (par != null) {
            for (iface in par.allInterfaces) {
                if (seenAll.add(iface)) {
                    c.allInterfaces.add(iface)
                }
            }
        }
        for (iface in c.interfaces) {
            if (seenAll.add(iface)) {
                c.allInterfaces.add(iface)
            }
            for (si in iface.allInterfaces) {
                if (seenAll.add(si)) {
                    c.allInterfaces.add(si)
                }
            }
        }

        if (par != null) {
            for (p in c.props) {
                val inh = findProp(par, p.name)
                if (inh != null) error(p.loc, "property '${p.name}' hides property of superclass " +
                    "'${inh.owner.prettyName()}'")
            }
            for (vs in par.vtable) {
                val copy = VSlotSym(vs.name, vs.decl, vs.impl)
                c.vtable.add(copy)
                c.vtableByName[copy.name] = copy
            }
        }

        nameMethods(c)

        for (fn in c.declaredFuns) {
            val md = fn.decl!!
            if (c.isInterface) {
                if (fn.isPrivate) error(md.loc, "private methods in interfaces are not supported yet")
                if (fn.isFinal) error(md.loc, "'final' is not allowed on interface methods")
                var superIm: FunSym? = null
                for (found in overridden(c.allInterfaces, fn)) {
                    superIm = found
                    checkSigMatch(fn, found, found.owner!!.prettyName())
                }
                if (superIm != null && !fn.isOverride) {
                    error(md.loc, "'${fn.name}' hides member of super-interface and needs 'override'")
                }
                val any = prog.anyClass
                if (superIm == null && fn.isOverride && (any == null || !any.methodsByName.containsKey(fn.name))) {
                    error(md.loc, "'${fn.name}' overrides nothing")
                }
                if (superIm == null) {
                    val slot = VSlotSym(fn.slotName, fn, fn)
                    c.vtable.add(slot)
                    c.vtableByName[fn.slotName] = slot
                }
                continue
            }

            if (fn.isAbstract && !c.isAbstract && !c.isSealed) {
                error(md.loc, "abstract method '${fn.name}' cannot be declared in non-abstract class " +
                    "'${c.prettyName()}'")
            }
            if (fn.isOpen && !c.isInheritable()) {
                error(md.loc, "'open' method '${fn.name}' has no effect in final class '${c.prettyName()}'")
            }
            if (fn.isPrivate && (fn.isOpen || fn.isAbstract || fn.isOverride)) {
                error(md.loc, "method '${fn.name}' cannot be both 'private' and virtual/overriding")
            }
            if (fn.isFinal && !fn.isOverride) {
                error(md.loc, "'final' is only allowed on 'override' methods")
            }

            val parentM = overriddenInParents(c, fn)
            val ifaceMs = overridden(c.allInterfaces, fn)
            var overridesSomething = false
            if (parentM != null) {
                overridesSomething = true
                if (!parentM.isVirtual() || parentM.isFinal) {
                    error(md.loc, "cannot override final method '${parentM.owner!!.prettyName()}.${shownName(fn)}'")
                } else {
                    if (!fn.isOverride) error(md.loc, "'${shownName(fn)}' needs 'override'")
                    checkSigMatch(fn, parentM, parentM.owner!!.prettyName())
                }
            }
            for (im in ifaceMs) {
                overridesSomething = true
                if (!fn.isOverride) error(md.loc, "'${fn.name}' implements interface method and needs 'override'")
                checkSigMatch(fn, im, im.owner!!.prettyName())
            }
            if (fn.isOverride && !overridesSomething) error(md.loc, "'${fn.name}' overrides nothing")
            if (fn.isOverride && !fn.isFinal && c.isInheritable()) fn.isOpen = true

            val existing = c.vtableByName[fn.slotName]
            if (existing != null) {
                existing.impl = fn
            } else if (fn.isVirtual()) {
                val slot = VSlotSym(fn.slotName, fn, fn)
                c.vtable.add(slot)
                c.vtableByName[fn.slotName] = slot
            }
        }

        resolveEquality(c)

        if (!c.isInterface && !c.isAbstract && !c.isSealed) {
            for (vs in c.vtable) {
                if (vs.impl.isAbstract) {
                    error(c.decl.loc, "class '${c.prettyName()}' does not implement abstract method '${vs.decl.name}'")
                }
            }
            for (iface in c.allInterfaces) {
                for (ivs in iface.vtable) {
                    val imp = findImplementation(c, ivs.decl)
                    if (imp == null || imp.isAbstract) {
                        error(c.decl.loc, "class '${c.prettyName()}' does not implement " +
                            "'${iface.prettyName()}.${ivs.decl.name}'")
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
        while (i < instances.classes.size()) {
            resolveSupertypesFor(instances.classes[i])
            resolveHierarchyOne(instances.classes[i])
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
                    error(vs.impl.decl!!.loc, "return type of '${vs.impl.name}' is ${ir.name()}, expected " +
                        "${dr.name()}")
                }
            }
            for (iface in c.allInterfaces) {
                for (ivs in iface.vtable) {
                    val imp = findImplementation(c, ivs.decl)
                    if (imp != null && imp !== ivs.decl && imp.owner === c) {
                        val dr = ivs.decl.ret
                        val ir = imp.ret
                        if (dr != null && ir != null && !dr.isError() && !ir.isError() && dr !== ir) {
                            error(imp.decl!!.loc, "return type of '${imp.name}' is ${ir.name()}, expected " +
                                "${dr.name()}")
                        }
                    }
                }
            }
        }
    }

    // --- Overloading (docs/overloading.md) ---

    fun paramTypes(fn: FunSym): ArrayList<SemType> {
        val out = ArrayList<SemType>()
        for (p in fn.params) out.add(p.type)
        return out
    }

    // A parameter list as it appears in symbol names; equal keys conflict.
    // `own`: the function's type parameters (others are its class's).
    private fun sigKey(types: ArrayList<SemType>, own: ArrayList<TypeParamSym>): String {
        val sb = StringBuilder()
        for (i in 0 until types.size()) {
            if (i > 0) sb.append("\$")
            appendSig(sb, types[i], own)
        }
        return sb.toString()
    }

    private fun appendSig(sb: StringBuilder, t: SemType, own: ArrayList<TypeParamSym>) {
        if (t is ParamType) {
            var mine = false
            for (tp in own) if (tp === t.tp) mine = true
            sb.append("${if (mine) "T" else "C"}${t.tp.index}")
        } else if (t is ClassType) {
            sb.append(t.cls.decl.name)  // an instance's `name` includes its arguments
            if (!t.cls.typeArgs.isEmpty()) appendSigArgs(sb, t.cls.typeArgs, own)
        } else if (t is ArrayType) {
            sb.append("${arrayTypeName(t.arrayKind)}\$of\$")
            appendSig(sb, t.elem, own)
            sb.append("\$end")
        } else if (t is FuncType) {
            sb.append("Fn")
            val parts = ArrayList<SemType>()
            parts.addAll(t.params)
            parts.add(t.ret)
            appendSigArgs(sb, parts, own)
        } else {
            sb.append(t.baseName())
        }
        if (t.nullable) sb.append("\$n")
    }

    private fun appendSigArgs(sb: StringBuilder, args: ArrayList<SemType>, own: ArrayList<TypeParamSym>) {
        sb.append("\$of")
        for (a in args) {
            sb.append("\$")
            appendSig(sb, a, own)
        }
        sb.append("\$end")
    }

    private fun duplicateMethod(md: FunDecl, c: ClassSym) {
        error(md.loc, "conflicting overloads: method '${md.name}' is already declared in class " +
            "'${c.prettyName()}' with these parameter types")
    }

    private fun declaredByArity(c: ClassSym, name: String, arity: Int): FunSym? {
        for (m in c.methods) if (m.name == name && m.params.size() == arity) return m
        return c.methodsByName[name]
    }

    // For conventions (`get`, `toString`, ...): the first method `name` with
    // `arity` parameters, else any method `name` (to report its signature).
    fun findByArity(c: ClassSym, name: String, arity: Int): FunSym? {
        for (o in methodsNamed(c, name)) if (o.fn.ownTypeParams.isEmpty() && o.params.size() == arity) return o.fn
        return findMethod(c, name)
    }

    // The overloads of method `name` visible on `c`, overridden ones left out.
    fun methodsNamed(c: ClassSym, name: String): ArrayList<Overload> {
        val out = ArrayList<Overload>()
        val seen = HashSet<String>()
        var cur: ClassSym? = c
        while (cur != null) {
            addMethods(cur, name, out, seen)
            cur = cur.parent
        }
        for (iface in c.allInterfaces) addMethods(iface, name, out, seen)
        val top = prog.anyClass
        if (c.isInterface && top != null) addMethods(top, name, out, seen)
        return out
    }

    // Adds `c`'s own methods that no class in `seen` hides. Two of its own made
    // equal by type arguments are both kept, so a call is ambiguous.
    private fun addMethods(c: ClassSym, name: String, out: ArrayList<Overload>, seen: HashSet<String>) {
        val keys = ArrayList<String>()
        for (m in c.methods) {
            if (m.name != name) continue
            val types = paramTypes(m)
            val key = sigKey(types, m.ownTypeParams)
            if (!seen.contains(key)) out.add(Overload(m, types, c))
            keys.add(key)
        }
        val def = c.genericDef
        val generics = if (def != null) def.genericDefs else c.genericDefs
        for (g in generics) {
            if (g.name != name) continue
            val types = ArrayList<SemType>()
            for (p in g.params) types.add(if (def != null && c !== def) substFor(c, p.type, p.loc) else p.type)
            val key = sigKey(types, g.ownTypeParams)
            if (!seen.contains(key)) out.add(Overload(g, types, c))
            keys.add(key)
        }
        for (key in keys) seen.add(key)
    }

    private fun overriddenInParents(c: ClassSym, fn: FunSym): FunSym? {
        var p = c.parent
        while (p != null) {
            val m = declaredSame(p, fn)
            if (m != null) return m
            p = p.parent
        }
        // `override` with other parameter types: if there is only one
        // candidate, report how it differs.
        if (!fn.isOverride) return null
        for (iface in c.allInterfaces) if (declaredSame(iface, fn) != null) return null
        var only: FunSym? = null
        var count = 0
        p = c.parent
        while (p != null) {
            for (m in p.methods) {
                if (m.name != fn.name) continue
                if (only == null) only = m
                if (!sameParams(m, only!!)) count++
            }
            p = p.parent
        }
        return if (count == 0) only else null
    }

    // The interface methods `fn` overrides.
    private fun overridden(ifaces: ArrayList<ClassSym>, fn: FunSym): ArrayList<FunSym> {
        val out = ArrayList<FunSym>()
        for (iface in ifaces) {
            val m = declaredSame(iface, fn)
            if (m != null) out.add(m)
        }
        if (!out.isEmpty() || !fn.isOverride) return out
        val owner = fn.owner!!
        var p = owner.parent
        while (p != null) {
            if (declaredSame(p, fn) != null) return out
            p = p.parent
        }
        for (iface in ifaces) {
            var count = 0
            for (m in iface.methods) if (m.name == fn.name) count++
            if (count == 1) out.add(iface.methodsByName[fn.name]!!)
        }
        return out
    }

    // The method of `c` (own, inherited or default) implementing `like`.
    private fun findImplementation(c: ClassSym, like: FunSym): FunSym? {
        var cur: ClassSym? = c
        while (cur != null) {
            val m = declaredSame(cur, like)
            if (m != null) return m
            cur = cur.parent
        }
        var found: FunSym? = null
        for (iface in c.allInterfaces) {
            val m = declaredSame(iface, like) ?: continue
            if (!m.isAbstract) return m
            found = m
        }
        return found
    }

    // Sets the slot and IR names of `c`'s own methods; supertypes are named.
    private fun nameMethods(c: ClassSym) {
        val def = c.genericDef
        if (def != null && c !== def) {
            resolveHierarchyOne(def)
            for (fn in c.declaredFuns) {
                val d = fn.decl!!.sym!!
                fn.slotName = d.slotName
                fn.irName = d.irName
            }
            return
        }
        val all = ArrayList<FunSym>()
        all.addAll(c.declaredFuns)
        all.addAll(c.genericDefs)
        val used = HashSet<String>()  // member names taken in the IR
        for (fn in all) {
            // The method whose slot `fn` takes over: a superclass's, or for an
            // interface a super-interface's. (A class maps interface slots to
            // functions by itself, so their names need not match.)
            var base: FunSym? = null
            var inherited = false
            var p = c.parent
            while (p != null) {
                if (base == null) base = declaredSame(p, fn)
                if (p.methodsByName.containsKey(fn.name) || p.genericMethods.containsKey(fn.name)) inherited = true
                p = p.parent
            }
            for (iface in c.allInterfaces) {
                if (c.isInterface && base == null) base = declaredSame(iface, fn)
                for (m in iface.methods) if (m.name == fn.name && (c.isInterface || !sameParams(m, fn)))
                    inherited = true
            }
            var own = 0
            for (other in all) if (other.name == fn.name) own++
            val mangled = "${fn.name}\$${sigKey(paramTypes(fn), fn.ownTypeParams)}"
            if (base != null && fn.ownTypeParams.isEmpty()) {
                fn.slotName = base.slotName
            } else if (own > 1 || inherited) {
                fn.slotName = mangled
            }
            // Two super-interfaces may share a slot name.
            val member = if (used.add(fn.slotName)) fn.slotName else mangled
            fn.irName = "${c.irBase()}::$member"
        }
    }

    // `c`, its superclasses and its interfaces.
    fun superClasses(c: ClassSym): ArrayList<ClassSym> {
        val out = ArrayList<ClassSym>()
        var cur: ClassSym? = c
        while (cur != null) {
            out.add(cur)
            cur = cur.parent
        }
        out.addAll(c.allInterfaces)
        return out
    }

    // Records `c` as a direct subclass of sealed class `sup`. A generic subclass is
    // also kept on the template, which instantiates it for other arguments later.
    private fun addSealedSub(sup: ClassSym, c: ClassSym) {
        sup.sealedSubclasses.add(c)
        val tpl = sup.genericDef
        if (tpl != null && c.isGenericDef()) tpl.sealedGenericSubs.add(c)
    }
}

// Checks the code of function bodies and initializers: statements, expressions,
// calls and smart casts. Declarations, types and generics are Checker's.
private class BodyChecker(val checker: Checker) {
    private val prog: Program = checker.prog
    private val tc: TypeContext = checker.prog.types
    private var cur: FnState? = null  // null outside function bodies and initializers
    private var inferDepth: Int = 0
    private var allowIntToDouble: Boolean = false
    private var allowNullablePrim: Boolean = false

    private fun error(loc: SourceLoc, msg: String) {
        checker.error(loc, msg)
    }

    // The function being checked; only for code that runs inside one.
    private fun fnState(): FnState = cur!!

    private fun curClass(): ClassSym? {
        val st = cur ?: return null
        val fn = st.fn ?: return null
        return fn.owner
    }

    private fun checkMemberAccess(owner: ClassSym, isPrivate: Boolean, name: String, loc: SourceLoc) {
        if (!isPrivate) {
            val dm = prog.moduleOf(owner.fileId)
            if (dm != prog.moduleOf(loc.file) && checker.packageScope.internalMembers.contains((owner.decl.name, name))) {
                error(loc, "cannot access '$name': it is internal in module '${prog.moduleNames[dm]}'")
            }
            return
        }
        val cc = curClass()
        if (cc === owner) return
        if (cc != null && owner.genericTemplate != null && cc.genericTemplate === owner.genericTemplate) return
        error(loc, "cannot access '$name': it is private in '${owner.prettyName()}'")
    }

    // --- Bodies and initializers ---

    fun checkEnumEntries() {
        for (c in prog.classes) {
            if (!c.isEnum) continue
            val ctor = c.ctor!!
            for (entry in c.decl.enumEntries) {
                val st = FnState(null)
                val saved = cur
                cur = st
                pushScope()
                checkArgsList(entry.loc, entry.args, ctor.params, c.name, c.type)
                popScope()
                cur = saved
            }
        }
    }

    fun checkGlobal(g: GlobalSym) {
        g.state = CheckState.InProgress
        val savedSuppress = checker.suppress
        checker.suppress = 0
        val savedEnv = checker.typeEnv
        checker.typeEnv = HashMap<String, SemType>()
        val st = FnState(null)
        st.globalInitialized = g.index
        val saved = cur
        cur = st
        pushScope()
        val gd = g.decl!!
        val declared = if (gd.typeNode != null) g.type else null
        val t = checkExpr(gd.init, declared)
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
        checker.typeEnv = savedEnv
        checker.suppress = savedSuppress
        g.state = CheckState.Done
    }

    fun ensureType(g: GlobalSym, loc: SourceLoc): SemType {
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
        error(loc, "cannot infer the type of property '${g.name}'")
        return tc.errorT
    }

    fun checkFunction(fn: FunSym) {
        fn.state = CheckState.InProgress
        val savedSuppress = checker.suppress
        checker.suppress = 0
        val savedEnv = checker.typeEnv
        val own = fn.owner
        checker.typeEnv = if (!fn.typeEnv.isEmpty()) fn.typeEnv else if (own != null) own.typeEnv else HashMap<String, SemType>()
        val st = FnState(fn)
        val saved = cur
        cur = st
        pushScope()
        if (fn.isCtor) {
            val declParams = fn.owner!!.decl.params
            for (i in 0 until fn.params.size()) {
                if (declParams[i].kind == CtorParamKind.Plain) {
                    val sc = st.scopes.last()
                    if (!sc.containsKey(fn.params[i].name)) sc[fn.params[i].name] = fn.params[i]
                }
            }
            checkCtorBody(fn)
        } else {
            for (p in fn.params) declareLocal(p)
            val decl = fn.decl!!
            if (decl.exprBody) {
                val b = decl.body!!
                val t = checkExpr(b, fn.ret)
                val r = fn.ret
                if (r == null) fn.ret = inferDeclType(t, decl.loc, "the return type of", fn.name)
                else require(b, r)
            } else {
                val body = decl.body as BlockExpr
                val t = checkBlock(body, null, false, true)
                val r = fn.ret!!
                if (!r.isUnit() && !r.isError() && !t.isNothing()) {
                    error(body.rbrace, "missing 'return' in function '${fn.name}' with return type ${r.name()}")
                }
            }
        }
        popScope()
        cur = saved
        checker.typeEnv = savedEnv
        checker.suppress = savedSuppress
        fn.state = CheckState.Done
    }

    private fun inferDeclType(t: SemType, loc: SourceLoc, what: String, name: String): SemType {
        if (t.isKind(SemTypeKind.Range)) return tc.errorT
        if (t.isKind(SemTypeKind.Null)) {
            error(loc, "cannot infer $what '$name' from 'null'")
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
            val sc = st.scopes.last()
            for (p in fn.params) if (!sc.containsKey(p.name)) sc[p.name] = p
            checkArgsList(c.decl.loc, sargs, par.ctor!!.params, par.prettyName(), par.type)
            popScope()
            cur = saved
        }
        var initialized = 0
        while (initialized < c.props.size() && c.props[initialized].decl == null) initialized++
        fnState().ctorInitialized = initialized
        for (m in c.decl.members) {
            if (m.kind == ClassMemberKind.Property) {
                val pd = m.prop!!
                var prop: PropSym? = null
                for (p in c.props) if (p.decl === pd) prop = p
                val ps = prop!!
                val init = pd.init
                if (init != null) {
                    val declared = if (pd.typeNode != null) ps.type else null
                    val t = checkExpr(init, declared)
                    if (declared != null) {
                        require(init, declared)
                    } else {
                        var inf = inferDeclType(t, pd.loc, "the type of property", pd.name)
                        if (inf.isUnit() || inf.isNothing()) {
                            if (inf.isUnit()) error(pd.loc, "properties of type Unit are not supported")
                            inf = tc.errorT
                        }
                        ps.type = inf
                    }
                }
                fnState().ctorInitialized = ps.index + 1
            } else if (m.kind == ClassMemberKind.Init) {
                checkBlock(m.initBlock!!, null, false, true)
            }
        }
        for (p in c.props) if (p.type == null) p.type = tc.errorT
    }

    // --- Scopes ---

    private fun pushScope() {
        fnState().scopes.add(HashMap<String, VarSym>())
    }

    private fun popScope() {
        fnState().scopes.pop()
    }

    private fun declareLocal(v: VarSym) {
        val sc = fnState().scopes[fnState().scopes.size() - 1]
        if (sc.containsKey(v.name)) error(v.loc, "conflicting declarations: '${v.name}' is already declared in " +
            "this scope")
        else sc[v.name] = v
    }

    private fun recordCapture(v: VarSym, ownerState: FnState) {
        var s = cur
        while (s != null && s !== ownerState) {
            val lam = s.lambda
            if (lam != null) {
                var seen = false
                for (c in lam.captures) {
                    if (c === v) {
                        seen = true
                        break
                    }
                }
                if (!seen) lam.captures.add(v)
            }
            s = s.parent
        }
        if (!v.isVal) {
            v.boxed = true
            var f = cur
            while (f != null) {
                f.facts.erase(v)
                if (f === ownerState) break
                f = f.parent
            }
        }
    }

    private fun captureThis() {
        var st = cur
        if (st == null || st.lambda == null) return
        val fn = st.fn ?: return
        val tv = fn.thisVar ?: return
        while (st != null && st.lambda != null) st = st.parent
        if (st != null) recordCapture(tv, st)
    }

    private fun enclosesLoop(): Boolean {
        var s = fnState().parent
        while (s != null) {
            if (!s.loops.isEmpty()) return true
            s = s.parent
        }
        return false
    }

    private fun peekLocal(name: String): VarSym? {
        var st = cur
        while (st != null) {
            var i = st.scopes.size() - 1
            while (i >= 0) {
                val found = st.scopes[i][name]
                if (found != null) return found
                i--
            }
            st = st.parent
        }
        return null
    }

    private fun lookupLocal(name: String): VarSym? {
        var st = cur
        while (st != null) {
            var i = st.scopes.size() - 1
            while (i >= 0) {
                val found = st.scopes[i][name]
                if (found != null) {
                    if (st !== cur) recordCapture(found, st)
                    return found
                }
                i--
            }
            st = st.parent
        }
        return null
    }

    // --- Helpers ---

    private fun require(e: Expr, want: SemType): Boolean {
        val t = e.type
        if (checker.assignable(t, want) || retarget(e, want)) return true
        if (t.isKind(SemTypeKind.Null)) error(startOf(e), "null cannot be a value of the non-null type " +
            "${want.name()}")
        else error(startOf(e), "type mismatch: expected ${want.name()}, found ${t.name()}")
        return false
    }

    // Gives an unnamed tuple literal that was checked without an expected type
    // (as a generic argument) the named type `want`, if its elements fit.
    private fun retarget(e: Expr, want: SemType): Boolean {
        if (e !is TupleExpr || !e.names.isEmpty() || tupleClass(e.type) == null) return false
        val wc = tupleClass(want) ?: return false
        return buildTupleIfFits(e, wc)
    }

    private fun buildTupleIfFits(e: TupleExpr, c: ClassSym): Boolean {
        for (i in 0 until e.elems.size()) {
            if (c.typeArgs.size() != e.elems.size()) return false
            val x = e.elems[i]
            if (!checker.assignable(x.type, c.typeArgs[i]) && !retarget(x, c.typeArgs[i])) return false
        }
        buildTuple(e, c)
        return true
    }

    private fun buildTuple(e: TupleExpr, c: ClassSym) {
        val call = CallExpr(e.loc, c.decl.name, ArrayList<TypeNode>(), e.elems)
        call.fn = c.ctor
        call.type = c.type
        call.mutates = e.mutates
        e.ctorCall = call
        e.type = c.type
    }

    // A tuple takes its type from `expected` if that is a tuple of its size
    // (and names, if it has any), else from its elements.
    private fun checkTuple(e: TupleExpr, expected: SemType?): SemType {
        var want = tupleClass(expected)
        if (want != null) {
            val shape = want.decl.tuple!!
            if (shape.fields.size() != e.elems.size() ||
                (!e.names.isEmpty() && (!shape.named || shape.fields != e.names))) want = null
        }
        val types = ArrayList<SemType>()
        for (i in 0 until e.elems.size()) {
            val x = e.elems[i]
            types.add(checkExpr(x, if (want != null) want.typeArgs[i] else null))
            if (x.mutates) e.mutates = true
        }
        for (t in types) if (t.isError()) return tc.errorT
        for (t in types) if (t.isNothing()) return tc.nothingT
        if (want != null && buildTupleIfFits(e, want)) return want.type
        for (i in 0 until types.size()) {
            if (types[i].isKind(SemTypeKind.Null)) {
                error(startOf(e.elems[i]), "cannot infer the type of 'null' here; declare the tuple's type")
                return tc.errorT
            }
            if (!types[i].hasValue()) {
                error(startOf(e.elems[i]), "a tuple cannot hold a value of type ${types[i].name()}")
                return tc.errorT
            }
        }
        val named = !e.names.isEmpty()
        val fields = ArrayList<String>()
        if (named) fields.addAll(e.names)
        else for (i in 0 until e.elems.size()) fields.add("_$i")
        val tpl = checker.topLevel.genericClasses[tupleClassName(fields, named)]!!
        val c = checker.instantiateClass(tpl, types, e.loc) ?: return tc.errorT
        buildTuple(e, c)
        return c.type
    }

    private fun checkDestructure(s: DestructureStmt) {
        val t = checkExpr(s.init)
        var c = tupleClass(t)
        if (c != null && t.nullable) {
            error(startOf(s.init), "cannot destructure a value of the nullable type ${t.name()}")
            c = null
        } else if (c == null && !t.isError() && !t.isNothing()) {
            error(startOf(s.init), "only tuples can be destructured, found ${t.name()}")
        }
        if (c != null && c.typeArgs.size() != s.names.size()) {
            error(s.loc, "${t.name()} has ${c.typeArgs.size()} fields, but ${s.names.size()} names are declared")
            c = null
        }
        for (i in 0 until s.names.size()) {
            val n = s.names[i]
            if (n.name == "_") continue
            var type = tc.errorT
            if (c != null) {
                val prop = checker.findProp(c, c.decl.tuple!!.fields[i])!!
                n.prop = prop
                type = ensureType(prop, n.loc)
            }
            val sym = checker.newVar(n.name, type, s.isVal, n.loc)
            n.sym = sym
            declareLocal(sym)
        }
    }

    private fun checkCond(e: Expr) {
        checkExpr(e, tc.boolT)
        require(e, tc.boolT)
    }

    private fun localOf(e: Expr): VarSym? = if (e is NameExpr) e.sym else null

    private fun checkCondFlow(e: Expr): Flow {
        if (e is UnaryExpr && e.op == UnaryOp.Not) {
            val fl = checkCondFlow(e.operand)
            e.mutates = e.operand.mutates
            e.type = checkNotType(e)
            return (fl.f, fl.t)
        }
        if (e is BinaryExpr && (e.op == BinaryOp.AndAnd || e.op == BinaryOp.OrOr)) {
            val isAnd = e.op == BinaryOp.AndAnd
            val l = checkCondFlow(e.lhs)
            require(e.lhs, tc.boolT)
            fnState().facts = if (isAnd) l.t.copy() else l.f.copy()
            val r = checkCondFlow(e.rhs)
            require(e.rhs, tc.boolT)
            e.mutates = e.lhs.mutates || e.rhs.mutates
            e.type = logicType(e)
            return if (isAnd) (r.t, checker.intersectFacts(l.f, r.f))
                   else (checker.intersectFacts(l.t, r.t), r.f)
        }
        checkCond(e)
        val ft = fnState().facts.copy()
        val ff = fnState().facts.copy()
        if (e is BinaryExpr && isEquality(e.op)) {
            var other: Expr? = null
            if (e.rhs is NullLitExpr) other = e.lhs
            else if (e.lhs is NullLitExpr) other = e.rhs
            val v = if (other != null) localOf(other) else null
            if (v != null) {
                val eq = e.op == BinaryOp.Eq || e.op == BinaryOp.Identical
                checker.narrowNonNull(if (eq) ff else ft, v)
            }
        } else if (e is IsExpr) {
            val v = localOf(e.operand)
            val tt = e.targetType
            if (v != null && tt != null && !tt.isError() && !tt.nullable) {
                checker.narrowFact(if (e.negated) ff else ft, v, tt)
            }
        }
        return (ft, ff)
    }

    private fun checkNotType(u: UnaryExpr): SemType {
        val t = u.operand.type
        if (t.isError()) return tc.errorT
        if (t.isNothing()) return tc.nothingT
        if (!t.isKind(SemTypeKind.Boolean)) {
            error(u.loc, "operator '!' cannot be applied to ${t.name()}")
            return tc.errorT
        }
        return t
    }

    private fun logicType(b: BinaryExpr): SemType {
        val lt = b.lhs.type
        val rt = b.rhs.type
        if (lt.isError()) return tc.errorT
        if (lt.isNothing()) return tc.nothingT
        if (rt.isError()) return tc.errorT
        return tc.boolT
    }

    private fun checkLiteralOperand(e: Expr, other: SemType?): SemType {
        if (isPlainIntLit(e) && other != null && other.isKind(SemTypeKind.Double)) {
            allowIntToDouble = true
            val t = checkExpr(e, other)
            allowIntToDouble = false
            return t
        }
        val hint = if (other != null && (other.isNumeric() || other.isNarrowInt() ||
            (e is TupleExpr && tupleClass(other) != null))) other else null
        return checkExpr(e, hint)
    }

    private fun checkOperands(lhs: Expr, rhs: Expr): (lhs: SemType, rhs: SemType) {
        if (isPlainIntLit(lhs) && !isPlainIntLit(rhs)) {
            val rt = checkExpr(rhs)
            val lt = checkLiteralOperand(lhs, rt)
            return (lt, rt)
        }
        if (lhs is TupleExpr && rhs !is TupleExpr) {
            val rt = checkExpr(rhs)
            return (checkLiteralOperand(lhs, rt), rt)
        }
        val lt = checkExpr(lhs)
        val rt = checkLiteralOperand(rhs, lt)
        return (lt, rt)
    }

    private fun poisoned2(a: SemType, b: SemType): SemType? {
        if (a.isError() || b.isError()) return tc.errorT
        if (a.isNothing() || b.isNothing()) return tc.nothingT
        return null
    }

    private fun unify(a: SemType, b: SemType, loc: SourceLoc, what: String): SemType {
        val j = checker.join(a, b)
        if (j != null) {
            if (j.isNullablePrimitive()) {
                error(loc, "the $what expression would have type ${j.name()}; nullable ${tc.nonNull(j).name()} " +
                    "is not supported yet (it would need boxing)")
                return tc.errorT
            }
            return j
        }
        if ((a.isKind(SemTypeKind.Null) && b.isPrimitiveKind()) || (b.isKind(SemTypeKind.Null) && a.isPrimitiveKind())) {
            val prim = if (a.isKind(SemTypeKind.Null)) b else a
            error(loc, "the $what expression would have type ${prim.name()}?; nullable ${prim.name()} is not " +
                "supported yet (it would need boxing)")
            return tc.errorT
        }
        error(loc, "incompatible types in $what branches: ${a.name()} and ${b.name()}")
        return tc.errorT
    }

    private fun nullableReceiverError(loc: SourceLoc, t: SemType) {
        error(loc, "only safe (?.) or non-null asserted (!!.) calls are allowed on a nullable receiver of type " +
            "${t.name()}")
    }

    // --- Expressions ---

    private fun checkExpr(e: Expr): SemType = checkExpr(e, null, true)

    private fun checkExpr(e: Expr, expected: SemType?): SemType = checkExpr(e, expected, true)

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
        is TemplateExpr -> checkTemplate(e)
        is ThisExpr -> {
            val fn = fnState().fn
            val tv = if (fn != null) fn.thisVar else null
            if (tv == null) {
                error(e.loc, "'this' is not defined in this context")
                tc.errorT
            } else {
                captureThis()
                e.sym = tv
                tv.type
            }
        }
        is SuperExpr -> {
            error(e.loc, "'super' can only be used to call a superclass method")
            tc.errorT
        }
        is LambdaExpr -> checkLambda(e, expected)
        is InvokeExpr -> checkInvoke(e)
        is NameExpr -> checkName(e)
        is UnaryExpr -> checkUnary(e, expected)
        is BinaryExpr -> checkBinary(e)
        is IncDecExpr -> checkIncDec(e)
        is CallExpr -> checkCall(e, expected)
        is MemberCallExpr -> checkMemberCall(e, expected, allowNp)
        is MemberExpr -> checkMember(e, allowNp)
        is TupleExpr -> checkTuple(e, expected)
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
            val st = fnState()
            if (st.loops.isEmpty()) {
                if (enclosesLoop()) error(e.loc, "'break' cannot cross a lambda boundary")
                else error(e.loc, "'break' is not allowed outside a loop")
            } else {
                st.loops.last().hasBreak = true
            }
            tc.nothingT
        }
        is ContinueExpr -> {
            val st = fnState()
            if (st.loops.isEmpty()) {
                if (enclosesLoop()) error(e.loc, "'continue' cannot cross a lambda boundary")
                else error(e.loc, "'continue' is not allowed outside a loop")
            } else {
                st.loops.last().hasContinue = true
            }
            tc.nothingT
        }
    }

    private fun checkIntLit(lit: IntLitExpr, expected: SemType?): SemType {
        val mag = lit.magnitude
        val limit32 = if (lit.negative) 2147483648L else 2147483647L
        val limit64 = if (lit.negative) -9223372036854775807L - 1L else 9223372036854775807L
        if (lit.unsignedSuffix) {
            if (lit.negative) {
                error(lit.loc, "unary operator cannot be applied to an unsigned literal")
                return tc.errorT
            }
            if (lit.longSuffix) return tc.ulongT
            if (expected != null && !expected.nullable && expected.isUnsigned()) return sizedIntLit(lit, expected)
            return if (mag.toULong() > 4294967295uL) tc.ulongT else tc.uintT
        }
        if (lit.longSuffix) {
            if (mag.toULong() > limit64.toULong()) {
                error(lit.loc, "integer literal ${intLitText(lit)} is out of range for Long")
                return tc.errorT
            }
            return tc.longT
        }
        if (expected != null && expected.isKind(SemTypeKind.Double) && allowIntToDouble) return tc.doubleT
        if (expected != null && !expected.nullable && (expected.isNarrowInt() || expected.isUnsigned()))
            return sizedIntLit(lit, expected)
        val wantLong = expected != null && expected.isKind(SemTypeKind.Long)
        val wantInt = expected != null && expected.isKind(SemTypeKind.Int)
        if (!wantLong && mag.toULong() <= limit32.toULong()) return tc.intT
        if (wantInt) {
            error(lit.loc, "integer literal ${intLitText(lit)} is out of range for Int")
            return tc.errorT
        }
        if (mag.toULong() > limit64.toULong()) {
            error(lit.loc, "integer literal ${intLitText(lit)} is out of range for Long")
            return tc.errorT
        }
        return tc.longT
    }

    // A literal where a narrow or unsigned integer type is expected.
    private fun sizedIntLit(lit: IntLitExpr, expected: SemType): SemType {
        // The largest magnitude, as an unsigned value, of each sign.
        val max = when (expected.kind) {
            SemTypeKind.Byte -> if (lit.negative) 128L else 127L
            SemTypeKind.Short -> if (lit.negative) 32768L else 32767L
            SemTypeKind.UByte -> if (lit.negative) 0L else 255L
            SemTypeKind.UShort -> if (lit.negative) 0L else 65535L
            SemTypeKind.UInt -> if (lit.negative) 0L else 4294967295L
            else -> if (lit.negative) 0L else -1L
        }
        if (lit.magnitude.toULong() > max.toULong()) {
            error(lit.loc, "integer literal ${intLitText(lit)} is out of range for ${expected.name()}")
            return tc.errorT
        }
        return expected
    }

    private fun checkInitialized(p: PropSym, loc: SourceLoc) {
        val fn = fnState().fn
        if (p.isLateinit()) return  // checked at run time
        if (fn != null && fn.isCtor && p.owner === fn.owner && p.index >= fnState().ctorInitialized) {
            error(loc, "property '${p.name}' must be initialized before it is used")
        }
    }

    private fun checkInitialized(g: GlobalSym, loc: SourceLoc) {
        // Globals are initialized lazily per file: only a later property of
        // the same file is certainly unset here (other files run their own
        // initializer on first use; a cycle is a runtime error).
        if (fnState().fn == null && g.enumOwner == null && g.loc.file == loc.file && g.index >= fnState().globalInitialized) {
            error(loc, "property '${g.name}' must be initialized before it is used")
        }
    }

    fun ensureType(p: PropSym, loc: SourceLoc): SemType {
        val pt = p.type
        if (pt != null) return pt
        if (p.owner.isInstance()) {
            val dp = p.owner.genericDef!!.propsByName[p.name] ?: return tc.errorT
            val t = checker.substFor(p.owner, ensureType(dp, loc), loc)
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
        error(loc, "cannot infer the type of property '${p.name}'")
        return tc.errorT
    }

    private fun checkName(n: NameExpr): SemType {
        val v = lookupLocal(n.name)
        if (v != null) {
            n.sym = v
            val narrowed = fnState().facts.find(v)
            return if (narrowed != null) narrowed else v.type
        }
        val cc = curClass()
        if (cc != null) {
            val prop = checker.findProp(cc, n.name)
            if (prop != null) {
                captureThis()
                n.prop = prop
                checkMemberAccess(prop.owner, prop.isPrivate, prop.name, n.loc)
                checkInitialized(prop, n.loc)
                return ensureType(prop, n.loc)
            }
        }
        val nKey = checker.topKey(n.name, n.loc)
        val g = checker.topLevel.globals[nKey]
        if (g != null) {
            n.global = g
            checker.checkTopAccess(g.loc.file, g.isPrivate, g.name, n.loc)
            checkInitialized(g, n.loc)
            return ensureType(g, n.loc)
        }
        val cc2 = curClass()
        val ct = checker.topLevel.classes[nKey]
        val gct = checker.topLevel.genericClasses[nKey]
        if (checker.topLevel.funs.containsKey(nKey) || checker.topLevel.genericFuns.containsKey(nKey) ||
            (cc2 != null && (checker.findMethod(cc2, n.name) != null || cc2.genericMethods.containsKey(n.name)))) {
            error(n.loc, "function '${n.name}' cannot be used as a value (call it with '()')")
        } else if (ct != null) {
            if (ct.isEnum)
                error(n.loc, "enum class '${n.name}' cannot be used as a value (access an entry like " +
                    "'${n.name}.Entry')")
            else if (ct.isInterface)
                error(n.loc, "interface '${n.name}' cannot be used as a value")
            else
                error(n.loc, "class '${n.name}' cannot be used as a value (call its constructor with '()')")
        } else if (gct != null) {
            if (gct.isInterface)
                error(n.loc, "interface '${n.name}' cannot be used as a value")
            else
                error(n.loc, "class '${n.name}' cannot be used as a value (call its constructor with '()')")
        } else {
            error(n.loc, "unresolved reference '${n.name}'")
        }
        return tc.errorT
    }

    private fun checkUnary(u: UnaryExpr, expected: SemType?): SemType {
        if (u.op == UnaryOp.Not) {
            checkExpr(u.operand, tc.boolT)
            u.mutates = u.operand.mutates
            return checkNotType(u)
        }
        val t = checkExpr(u.operand, expected)
        u.mutates = u.operand.mutates
        if (t.isError()) return tc.errorT
        if (t.isNothing()) return tc.nothingT
        if (!t.isNumeric() || (u.op == UnaryOp.Neg && t.isUnsigned())) {
            error(u.loc, "unary operator cannot be applied to ${t.name()}")
            return tc.errorT
        }
        return t
    }

    private fun checkBinary(b: BinaryExpr): SemType {
        if (b.op == BinaryOp.AndAnd || b.op == BinaryOp.OrOr) {
            val fl = checkCondFlow(b)
            fnState().facts = checker.intersectFacts(fl.t, fl.f)
            return b.type
        }
        if (b.op == BinaryOp.In || b.op == BinaryOp.NotIn) {
            val r = b.rhs
            if (r !is RangeExpr) {
                checkExpr(b.lhs)
                checkExpr(b.rhs)
                error(startOf(b.rhs), "the right side of '${binOpText(b.op)}' must be a range")
                return tc.errorT
            }
            val lt = checkExpr(b.lhs)
            val elem = checkRange(r, false)
            b.mutates = b.lhs.mutates || b.rhs.mutates
            val p = poisoned2(lt, elem)
            if (p != null) return p
            if (lt !== elem) {
                error(b.loc, "operator '${binOpText(b.op)}' cannot be applied to ${lt.name()} and " +
                    "${r.type.name()}")
                return tc.errorT
            }
            return tc.boolT
        }

        val (lt, rt) = checkOperands(b.lhs, b.rhs)
        b.mutates = b.lhs.mutates || b.rhs.mutates
        val p = poisoned2(lt, rt)
        if (p != null) return p

        if ((b.op == BinaryOp.Eq || b.op == BinaryOp.Ne) && lt.isParam() && rt.isParam() &&
            tc.nonNull(lt) === tc.nonNull(rt)) {
            return tc.boolT
        }
        if (isEquality(b.op) && (lt.isRef() || rt.isRef())) {
            if (!lt.isRef() || !rt.isRef()) {
                error(b.loc, "operator '${binOpText(b.op)}' cannot be applied to ${lt.name()} and ${rt.name()}")
                return tc.errorT
            }
            val withNull = lt.isKind(SemTypeKind.Null) || rt.isKind(SemTypeKind.Null)
            val lb = tc.nonNull(lt)
            val rb = tc.nonNull(rt)
            val refCompat = withNull || lb === rb || checker.assignable(lb, rb) || checker.assignable(rb, lb) ||
                (lb is ClassType && rb is ClassType && (lb.cls.isInterface || rb.cls.isInterface))
            // Unrelated references compare (as unequal).
            val equals = b.op == BinaryOp.Eq || b.op == BinaryOp.Ne
            if (!equals && !withNull && (tupleClass(lb) != null || tupleClass(rb) != null)) {
                error(b.loc, "operator '${binOpText(b.op)}' cannot be applied to tuples: they have no identity")
                return tc.errorT
            }
            if (!refCompat && !equals) {
                error(b.loc, "operator '${binOpText(b.op)}' cannot be applied to ${lt.name()} and ${rt.name()}")
                return tc.errorT
            }
            if (!withNull && equals) {
                b.equality = checker.equalityOf(lb, rb)
            }
            return tc.boolT
        }
        if (b.op == BinaryOp.Add && lt.isKind(SemTypeKind.String) && !lt.nullable &&
            rt.isKind(SemTypeKind.String) && !rt.nullable && prog.stringPlusFn != null) {
            return tc.stringT
        }
        if (b.op == BinaryOp.Identical || b.op == BinaryOp.NotIdentical) {
            error(b.loc, "operator '${binOpText(b.op)}' cannot be applied to ${lt.name()} and ${rt.name()}")
            return tc.errorT
        }
        var ok = false
        if (lt === rt) {
            if (isArith(b.op)) ok = lt.isNumeric()
            else if (isCompare(b.op)) ok = lt.isNumeric() || lt.isNarrowInt() || lt.isKind(SemTypeKind.Char)
            else ok = lt.hasValue()
        }
        if (!ok) {
            error(b.loc, "operator '${binOpText(b.op)}' cannot be applied to ${lt.name()} and ${rt.name()}")
            return tc.errorT
        }
        return if (isArith(b.op)) lt else tc.boolT
    }

    // --- String templates ---

    private fun checkTemplate(e: TemplateExpr): SemType {
        var concat: Expr? = null
        var bad = false
        for (p in e.parts) {
            checkExpr(p)
            if (p.mutates) e.mutates = true
            val s = templateString(p)
            if (s == null) {
                bad = true
                continue
            }
            val lhs = concat
            if (lhs == null) {
                concat = s
            } else {
                val add = BinaryExpr(s.loc, BinaryOp.Add, lhs, s)
                add.type = if (lhs.type.isNothing() || s.type.isNothing()) tc.nothingT else tc.stringT
                add.mutates = lhs.mutates || s.mutates
                concat = add
            }
        }
        if (bad || concat == null) return tc.errorT
        e.concat = concat
        return concat.type
    }

    // The checked template part `p` as a String expression ("null" if null),
    // or null (after reporting) if its type has no string form.
    private fun templateString(p: Expr): Expr? {
        val t = p.type
        if (t.isError()) return null
        if (t.isNothing()) return p
        if (t.isKind(SemTypeKind.Null)) return orNullText(p)
        val base = tc.nonNull(t)
        if (base.isKind(SemTypeKind.String)) return if (t.nullable) orNullText(p) else p
        if (!t.nullable && t.isPrimitiveKind()) return conversionCall(p)
        // Arrays and function values have `Any`'s.
        val c = checker.classOf(base) ?: if (base is ArrayType || base is FuncType) prog.anyClass else null
        if (c != null) {
            val fn = checker.findByArity(c, "toString", 0)
            if (fn != null) return toStringCall(p, c, fn)
        }
        error(startOf(p), "a value of type ${t.name()} cannot be used in a string template: it has no " +
            "'toString()' method")
        return null
    }

    private fun orNullText(p: Expr): Expr {
        val text = StringLitExpr(p.loc, "null")
        text.type = tc.stringT
        val or = ElvisExpr(p.loc, p, text)
        or.type = tc.stringT
        or.mutates = p.mutates
        return or
    }

    // `stringOf(p)`: std overloads it for every primitive type.
    private fun conversionCall(p: Expr): Expr? {
        var fn: FunSym? = null
        val set = checker.topLevel.overloads["stringOf"]
        if (set != null) {
            for (f in set) if (prog.isStdlib(f.fileId) && f.params[0].type === p.type) fn = f
        }
        if (fn == null) {
            error(startOf(p), "string templates need 'stringOf(${p.type.name()})' from std")
            return null
        }
        val args = ArrayList<Expr>()
        args.add(p)
        val call = CallExpr(p.loc, "stringOf", ArrayList<TypeNode>(), args)
        call.fn = fn
        call.type = tc.stringT
        call.mutates = p.mutates
        return call
    }

    private fun toStringCall(p: Expr, c: ClassSym, fn: FunSym): Expr? {
        checkMemberAccess(fn.owner!!, fn.isPrivate, fn.name, p.loc)
        val ret = ensureReturnType(fn, p.loc)
        if (ret.isError()) return null
        if (!fn.params.isEmpty() || !ret.isKind(SemTypeKind.String) || ret.nullable) {
            error(startOf(p), "'toString' of ${c.prettyName()} must take no parameters and return String to be " +
                "used in a string template")
            return null
        }
        val nullable = p.type.nullable
        val call = MemberCallExpr(p.loc, p, "toString", p.loc, ArrayList<TypeNode>(), ArrayList<Expr>(), false, nullable)
        call.fn = fn
        call.dispatchOwner = c
        return safeString(call, nullable, true)
    }

    // A synthesized String member access, with "null" for a null receiver.
    private fun safeString(access: Expr, safe: Boolean, mutates: Boolean): Expr {
        access.mutates = mutates
        if (!safe) {
            access.type = tc.stringT
            return access
        }
        access.type = tc.nullable(tc.stringT)
        return orNullText(access)
    }

    private fun checkAssignTarget(target: Expr, what: String, needsRead: Boolean): AssignTarget {
        if (target is NameExpr) {
            val v = lookupLocal(target.name)
            if (v != null) {
                target.sym = v
                target.type = v.type
                if (v.type.isError()) return (null, null)
                if (v.isVal) {
                    error(target.loc, "'${target.name}' is a val and cannot be reassigned")
                    return (null, null)
                }
                return (v, v.type)
            }
            val cc = curClass()
            if (cc != null) {
                val prop = checker.findProp(cc, target.name)
                if (prop != null) {
                    captureThis()
                    target.prop = prop
                    checkMemberAccess(prop.owner, prop.isPrivate, prop.name, target.loc)
                    checkInitialized(prop, target.loc)
                    val pt = ensureType(prop, target.loc)
                    target.type = pt
                    if (prop.isVal) {
                        error(target.loc, "'${target.name}' is a val and cannot be reassigned")
                        return (null, null)
                    }
                    return (null, if (pt.isError()) null else pt)
                }
            }
            val g = checker.topLevel.globals[checker.topKey(target.name, target.loc)]
            if (g != null) {
                target.global = g
                checker.checkTopAccess(g.loc.file, g.isPrivate, g.name, target.loc)
                checkInitialized(g, target.loc)
                val gt = ensureType(g, target.loc)
                target.type = gt
                if (g.isVal) {
                    error(target.loc, "'${target.name}' is a val and cannot be reassigned")
                    return (null, null)
                }
                return (null, if (gt.isError()) null else gt)
            }
            checkExpr(target)
            return (null, null)
        }
        if (target is MemberExpr && !target.safe && isPackageRef(target.receiver)) {
            val q = NameExpr(target.nameLoc, "${dottedPath(target.receiver)}.${target.name}")
            target.qualified = q
            val r = checkAssignTarget(q, what, needsRead)
            target.type = q.type
            return r
        }
        if (target is MemberExpr) {
            val ec = resolveEnumReceiver(target.receiver)
            if (ec != null) {
                checker.checkTopAccess(ec.fileId, ec.isPrivate, ec.name, target.receiver.loc)
                target.type = tc.errorT
                if (target.name == "entries" || ec.enumEntriesByName.containsKey(target.name))
                    error(target.nameLoc, "'${target.name}' is a val and cannot be reassigned")
                else
                    error(target.nameLoc, "unresolved enum entry '${target.name}' on '${ec.name}'")
                return (null, null)
            }
            val rt = checkExpr(target.receiver)
            target.mutates = target.receiver.mutates
            if (rt.isNothing()) {
                target.type = tc.nothingT
                return (null, tc.nothingT)
            }
            target.type = tc.errorT
            if (rt.isError()) return (null, null)
            if (target.safe) {
                error(target.nameLoc, "$what through '?.' is not supported yet")
                return (null, null)
            }
            if (rt.nullable) {
                nullableReceiverError(target.nameLoc, rt)
                return (null, null)
            }
            val c = checker.classOf(rt)
            if (c != null) {
                val prop = checker.findProp(c, target.name)
                if (prop == null) {
                    error(target.nameLoc, "unresolved reference '${target.name}' on ${rt.name()}")
                    return (null, null)
                }
                target.prop = prop
                checkMemberAccess(prop.owner, prop.isPrivate, prop.name, target.nameLoc)
                if (target.receiver is ThisExpr) checkInitialized(prop, target.nameLoc)
                val pt = ensureType(prop, target.nameLoc)
                target.type = pt
                if (prop.isVal) {
                    error(target.nameLoc, "'${target.name}' is a val and cannot be reassigned")
                    return (null, null)
                }
                return (null, if (pt.isError()) null else pt)
            }
            if ((rt.isKind(SemTypeKind.String) && target.name == "length") ||
                (rt.isKind(SemTypeKind.Array) && (target.name == "size" || target.name == "lastIndex"))) {
                error(target.nameLoc, "'${target.name}' is a val and cannot be reassigned")
                return (null, null)
            }
            error(target.nameLoc, "unresolved reference '${target.name}' on ${rt.name()}")
            return (null, null)
        }
        if (target is IndexExpr) {
            val tt = checkExpr(target.target)
            if (tt.isError()) {
                checkExpr(target.index)
                target.type = tc.errorT
                return (null, null)
            }
            if (tt.isNothing()) {
                checkExpr(target.index)
                target.type = tc.nothingT
                return (null, tc.nothingT)
            }
            if (tt.nullable) {
                checkExpr(target.index)
                nullableReceiverError(target.loc, tt)
                target.type = tc.errorT
                return (null, null)
            }
            if (tt is ArrayType) {
                if (tt.arrayKind != ArrayKind.Mutable) {
                    checkExpr(target.index)
                    error(target.loc, "cannot assign to an element of ${tt.name()}: only an Array can be written to")
                    target.type = tc.errorT
                    return (null, null)
                }
                val it = checkExpr(target.index, tc.intT)
                target.mutates = target.target.mutates || target.index.mutates
                if (it.isError()) {
                    target.type = tc.errorT
                    return (null, null)
                }
                if (it.isNothing()) {
                    target.type = tc.nothingT
                    return (null, tc.nothingT)
                }
                if (!require(target.index, tc.intT)) {
                    target.type = tc.errorT
                    return (null, null)
                }
                target.type = tt.elem
                return (null, target.type)
            }
            val c = checker.classOf(tt)
            if (c != null) {
                val setFn = checker.findByArity(c, "set", 2)
                if (setFn == null || setFn.params.size() != 2) {
                    checkExpr(target.index)
                    error(target.loc, "type ${tt.name()} does not support indexed assignment")
                    target.type = tc.errorT
                    return (null, null)
                }
                checkMemberAccess(setFn.owner!!, setFn.isPrivate, setFn.name, target.loc)
                val idxWant = setFn.params[0].type
                val valWant = setFn.params[1].type
                val it = checkExpr(target.index, idxWant)
                target.mutates = target.target.mutates || target.index.mutates
                if (it.isError()) {
                    target.type = tc.errorT
                    return (null, null)
                }
                if (it.isNothing()) {
                    target.type = tc.nothingT
                    return (null, tc.nothingT)
                }
                if (!require(target.index, idxWant)) {
                    target.type = tc.errorT
                    return (null, null)
                }
                if (needsRead) {
                    val getFn = checker.findByArity(c, "get", 1)
                    if (getFn == null || getFn.params.size() != 1 || getFn.params[0].type !== idxWant) {
                        error(target.loc, "type ${tt.name()} does not support compound indexed assignment")
                        target.type = tc.errorT
                        return (null, null)
                    }
                    checkMemberAccess(getFn.owner!!, getFn.isPrivate, getFn.name, target.loc)
                    val gr = ensureReturnType(getFn, target.loc)
                    if (gr !== valWant && !gr.isError()) {
                        error(target.loc, "indexed $what requires matching get/set types")
                        target.type = tc.errorT
                        return (null, null)
                    }
                    target.getFn = getFn
                }
                target.setFn = setFn
                target.dispatchOwner = c
                target.type = valWant
                return (null, valWant)
            }
            checkExpr(target.index)
            error(target.loc, "a value of type ${tt.name()} cannot be indexed")
            target.type = tc.errorT
            return (null, null)
        }
        checkExpr(target)
        error(startOf(target), "invalid target for $what")
        return (null, null)
    }

    private fun checkIncDec(e: IncDecExpr): SemType {
        e.mutates = true
        val t = checkAssignTarget(e.target, if (e.increment) "'++'" else "'--'", true)
        val ty = t.type ?: return tc.errorT
        if (ty.isNothing()) return tc.nothingT
        if (!ty.isNumeric()) {
            error(e.loc, "operator '${if (e.increment) "++" else "--"}' cannot be applied to ${ty.name()}")
            return tc.errorT
        }
        return ty
    }

    fun ensureReturnType(fn: FunSym, loc: SourceLoc): SemType {
        val r = fn.ret
        if (r != null) return r
        if (fn.isInstance) {
            val t = checker.substFor(fn, ensureReturnType(fn.definition(), loc), loc)
            fn.ret = t
            return t
        }
        if (fn.state == CheckState.InProgress) {
            error(loc, "cannot infer the return type of '${fn.name}' because it is used recursively; declare it " +
                "explicitly")
            return tc.errorT
        }
        if (inferDepth >= kMaxInferDepth) {
            error(loc, "return type inference for '${fn.name}' nests too deeply; declare it explicitly")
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
            checkExpr(a, want)
            if (want != null && !require(a, want)) bad = true
            if (a.type.isUnit()) {
                error(startOf(a), "a Unit value cannot be passed as an argument")
                bad = true
            }
        }
        if (args.size() > params.size()) {
            error(startOf(args[params.size()]), "too many arguments for '$name': expected ${params.size()}, got " +
                "${args.size()}")
            bad = true
        } else if (args.size() < params.size()) {
            error(callLoc, "no value passed for parameter '${params[args.size()].name}' of '$name' (expected " +
                "${params.size()} argument${if (params.size() == 1) "" else "s"}, got ${args.size()})")
            bad = true
        }
        if (bad) return tc.errorT
        for (a in args) if (a.type.isError()) return tc.errorT
        for (a in args) if (a.type.isNothing()) return tc.nothingT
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
            if (a.type.isUnit()) {
                error(startOf(a), "a Unit value cannot be passed as an argument")
                bad = true
            }
        }
        if (args.size() > params.size()) {
            error(startOf(args[params.size()]), "too many arguments for '$name': expected ${params.size()}, got " +
                "${args.size()}")
            bad = true
        } else if (args.size() < params.size()) {
            error(callLoc, "no value passed for parameter '${params[args.size()].name}' of '$name' (expected " +
                "${params.size()} argument${if (params.size() == 1) "" else "s"}, got ${args.size()})")
            bad = true
        }
        if (bad) return tc.errorT
        for (a in args) if (a.type.isError()) return tc.errorT
        for (a in args) if (a.type.isNothing()) return tc.nothingT
        return ret
    }

    private fun typeNodeUsesParams(tn: TypeNode, tpNames: HashSet<String>): Boolean {
        if (tn.isFunc) {
            for (a in tn.args) if (typeNodeUsesParams(a, tpNames)) return true
            return typeNodeUsesParams(tn.retType!!, tpNames)
        }
        if (tn.args.isEmpty() && tpNames.contains(tn.name)) return true
        for (a in tn.args) if (typeNodeUsesParams(a, tpNames)) return true
        return false
    }

    private fun typeNodeHasUnresolved(
        tn: TypeNode, tpNames: HashSet<String>, inferred: HashMap<String, SemType>
    ): Boolean {
        if (tn.isFunc) {
            for (a in tn.args) if (typeNodeHasUnresolved(a, tpNames, inferred)) return true
            return typeNodeHasUnresolved(tn.retType!!, tpNames, inferred)
        }
        if (tn.args.isEmpty() && tpNames.contains(tn.name) && !inferred.containsKey(tn.name)) return true
        for (a in tn.args) if (typeNodeHasUnresolved(a, tpNames, inferred)) return true
        return false
    }

    private fun resolvePatternHint(
        tn: TypeNode, ownerEnv: HashMap<String, SemType>?, inferred: HashMap<String, SemType>
    ): SemType? {
        val env = HashMap<String, SemType>()
        if (ownerEnv != null) {
            val ks = ownerEnv.keys()
            for (k in ks) {
                val v = ownerEnv[k]
                if (v != null) env[k] = v
            }
        }
        val iks = inferred.keys()
        for (k in iks) {
            val v = inferred[k]
            if (v != null) env[k] = v
        }
        val savedEnv = checker.typeEnv
        val savedSuppress = checker.suppress
        checker.typeEnv = env
        checker.suppress++
        val t = checker.resolveType(tn)
        checker.suppress = savedSuppress
        checker.typeEnv = savedEnv
        return if (t.isError()) null else t
    }

    private fun unifyTypePattern(
        pat: TypeNode, actual: SemType?, tpNames: HashSet<String>,
        inferred: HashMap<String, SemType>
    ) {
        if (actual == null || actual.isError() || actual.isNothing()) return
        if (!pat.isFunc && pat.args.isEmpty() && tpNames.contains(pat.name)) {
            if (actual.isKind(SemTypeKind.Null)) return
            val cand = if (pat.nullable) tc.nonNull(actual) else actual
            val prev = inferred[pat.name]
            if (prev == null) {
                inferred[pat.name] = cand
            } else {
                val j = checker.join(prev, cand)
                if (j != null) inferred[pat.name] = j
            }
            return
        }
        val base = tc.nonNull(actual)
        if (pat.isFunc && base is FuncType) {
            val ap = base.params
            if (pat.args.size() == ap.size()) {
                for (i in 0 until ap.size()) {
                    unifyTypePattern(pat.args[i], ap[i], tpNames, inferred)
                }
                unifyTypePattern(pat.retType!!, base.ret, tpNames, inferred)
            }
            return
        }
        val patKind = arrayKindOf(pat.name)
        if (patKind != null && pat.args.size() == 1 && base is ArrayType &&
            (patKind == ArrayKind.ReadOnly || patKind == base.arrayKind)) {
            unifyTypePattern(pat.args[0], base.elem, tpNames, inferred)
            return
        }
        if (base is ClassType && !pat.args.isEmpty()) {
            val cls = base.cls
            val shape = cls.decl.tuple
            if (shape != null && !shape.named && pat.name.startsWith("__tuple.") &&
                pat.args.size() == cls.typeArgs.size()) {
                for (i in 0 until pat.args.size()) unifyTypePattern(pat.args[i], cls.typeArgs[i], tpNames, inferred)
                return
            }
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
        c: ClassSym, pat: TypeNode, tpNames: HashSet<String>,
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
        tpl: ClassDecl, expCls: ClassSym, tpNames: HashSet<String>,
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
            val stKey = checker.topKey(st.name, st.loc)
            if (stKey == expTpl.name && st.typeArgs.size() == expCls.typeArgs.size()) {
                for (i in 0 until st.typeArgs.size()) {
                    unifyTypePattern(st.typeArgs[i], expCls.typeArgs[i], tpNames, inferred)
                }
                return
            }
            val supTpl = checker.topLevel.genericClasses[stKey]
            if (supTpl != null && st.typeArgs.size() == supTpl.typeParams.size()) {
                val supTps = HashSet<String>()
                for (tp in supTpl.typeParams) supTps.add(tp.name)
                val supInf = HashMap<String, SemType>()
                matchExpectedClassSupertypes(supTpl, expCls, supTps, supInf, depth + 1)
                for (i in 0 until supTpl.typeParams.size()) {
                    val v = supInf[supTpl.typeParams[i].name]
                    if (v != null) unifyTypePattern(st.typeArgs[i], v, tpNames, inferred)
                }
            }
        }
    }

    private fun checkLambda(lam: LambdaExpr, expected: SemType?): SemType {
        var expFunc: FuncType? = null
        if (expected != null && !expected.isError() && !expected.isNothing()) {
            val eb = tc.nonNull(expected)
            if (eb is FuncType) expFunc = eb
        }
        val expParams = if (expFunc != null) expFunc.params else null
        val expRet = if (expFunc != null) expFunc.ret else null
        return checkLambdaRaw(lam, expParams, expRet)
    }

    private fun checkLambdaRaw(lam: LambdaExpr, expParams: ArrayList<SemType>?, expRet: SemType?): SemType {
        val saved = fnState()
        val st = FnState(saved.fn)
        st.parent = saved
        st.lambda = lam
        st.expectedRet = expRet
        st.ctorInitialized = saved.ctorInitialized
        st.globalInitialized = saved.globalInitialized
        for (fi in 0 until saved.facts.entries.size()) {
            val fe = saved.facts.entries[fi]
            if (fe.v.isVal) st.facts.entries.add(fe)
        }
        cur = st
        pushScope()

        val paramTypes = ArrayList<SemType>()
        if (!lam.hasArrow) {
            if (expParams != null) {
                if (expParams.size() > 1) {
                    error(lam.loc, "expected ${expParams.size()} parameters for lambda; add a parameter list")
                    popScope()
                    cur = saved
                    return tc.errorT
                }
                if (expParams.size() == 1) {
                    val sym = checker.newVar("it", expParams[0], true, lam.loc)
                    lam.paramSyms.add(sym)
                    paramTypes.add(expParams[0])
                    declareLocal(sym)
                }
            }
        } else {
            if (expParams != null && lam.params.size() != expParams.size()) {
                error(lam.loc, "lambda has ${lam.params.size()} " +
                    "parameter${if (lam.params.size() == 1) "" else "s"}, expected ${expParams.size()}")
                popScope()
                cur = saved
                return tc.errorT
            }
            for (i in 0 until lam.params.size()) {
                val lp = lam.params[i]
                var pt = tc.errorT
                val tn = lp.typeNode
                if (tn != null) {
                    pt = checker.resolveType(tn)
                    if (pt.isUnit() || pt.isNothing()) {
                        error(tn.loc, "parameters of type ${pt.name()} are not supported")
                        pt = tc.errorT
                    } else if (expParams != null && i < expParams.size() && !pt.isError() &&
                               !expParams[i].isError() && pt !== expParams[i]) {
                        error(lp.loc, "expected parameter of type ${expParams[i].name()}, found ${pt.name()}")
                    }
                    if (pt.isError() && expParams != null && i < expParams.size()) pt = expParams[i]
                } else if (expParams != null && i < expParams.size()) {
                    pt = expParams[i]
                } else {
                    error(lp.loc, "cannot infer type for lambda parameter '${lp.name}'; add a type annotation")
                }
                val sym = checker.newVar(lp.name, pt, true, lp.loc)
                lam.paramSyms.add(sym)
                paramTypes.add(pt)
                if (lp.name != "_") declareLocal(sym)
            }
        }

        val bodyRet = if (expRet != null && expRet.isUnit()) {
            checkBlock(lam.body, null, false, false)
        } else {
            checkBlock(lam.body, expRet, true, false)
        }
        lam.body.type = bodyRet
        lam.mutates = true

        var finalRet = tc.errorT
        if (expRet != null) {
            if (!expRet.isError() && !expRet.isUnit() && !bodyRet.isNothing() && !bodyRet.isError()) {
                if (!checker.assignable(bodyRet, expRet)) {
                    val errLoc = if (!lam.body.stmts.isEmpty() && lam.body.stmts.last() is ExprStmt)
                                     startOf((lam.body.stmts.last() as ExprStmt).expr)
                                 else lam.body.rbrace
                    if (bodyRet.isKind(SemTypeKind.Null))
                        error(errLoc, "null cannot be a value of the non-null type ${expRet.name()}")
                    else
                        error(errLoc, "type mismatch: expected ${expRet.name()}, found ${bodyRet.name()}")
                }
            }
            finalRet = expRet
        } else if (bodyRet.isNothing()) {
            val ir = st.inferredRet
            finalRet = if (ir != null) {
                if (ir.isKind(SemTypeKind.Null)) inferDeclType(ir, lam.loc, "the return type of", "lambda")
                else ir
            } else {
                tc.nothingT
            }
        } else {
            val ir = st.inferredRet
            if (ir != null) {
                finalRet = unify(ir, bodyRet, lam.body.rbrace, "lambda return")
            } else {
                finalRet = inferDeclType(bodyRet, lam.loc, "the return type of", "lambda")
            }
        }

        popScope()
        cur = saved
        if (finalRet.isError()) return tc.errorT
        for (pt in paramTypes) if (pt.isError()) return tc.errorT
        return tc.funcType(paramTypes, finalRet)
    }

    private fun checkFuncCallArgs(
        callLoc: SourceLoc, args: ArrayList<Expr>, fnType: SemType, name: String
    ): SemType {
        val ft = fnType as FuncType
        val ps = ft.params
        var bad = false
        for (i in 0 until args.size()) {
            val a = args[i]
            val want = if (i < ps.size()) ps[i] else null
            checkExpr(a, want)
            if (want != null && !require(a, want)) bad = true
            if (a.type.isUnit()) {
                error(startOf(a), "a Unit value cannot be passed as an argument")
                bad = true
            }
        }
        if (args.size() > ps.size()) {
            error(startOf(args[ps.size()]), "too many arguments for '$name': expected ${ps.size()}, got " +
                "${args.size()}")
            bad = true
        } else if (args.size() < ps.size()) {
            error(callLoc, "no value passed for argument #${args.size() + 1} of '$name' (expected ${ps.size()} " +
                "argument${if (ps.size() == 1) "" else "s"}, got ${args.size()})")
            bad = true
        }
        if (bad) return tc.errorT
        for (a in args) if (a.type.isError()) return tc.errorT
        for (a in args) if (a.type.isNothing()) return tc.nothingT
        return ft.ret
    }

    private fun checkInvoke(inv: InvokeExpr): SemType {
        val tt = checkExpr(inv.target)
        inv.mutates = true
        if (tt.isError()) {
            for (a in inv.args) checkExpr(a)
            return tc.errorT
        }
        if (tt.isNothing()) {
            for (a in inv.args) checkExpr(a)
            return tc.nothingT
        }
        val base = tc.nonNull(tt)
        if (!base.isKind(SemTypeKind.Func)) {
            for (a in inv.args) checkExpr(a)
            error(inv.loc, "cannot invoke value of type ${tt.name()}")
            return tc.errorT
        }
        if (tt.nullable) {
            for (a in inv.args) checkExpr(a)
            error(inv.loc, "cannot directly invoke nullable function type ${tt.name()}; use '?.invoke(...)' or " +
                "'!!'")
            return tc.errorT
        }
        return checkFuncCallArgs(inv.loc, inv.args, base, "closure")
    }

    private fun resolveOrInferTypeArgs(
        calleeName: String, callLoc: SourceLoc, typeParams: ArrayList<TypeParam>,
        paramTypes: ArrayList<TypeNode>, retTypeNode: TypeNode?, ctorTpl: ClassDecl?,
        explicitTypeArgs: ArrayList<TypeNode>, callArgs: ArrayList<Expr>, expected: SemType?,
        ownerEnv: HashMap<String, SemType>?, done: ArrayList<Boolean>?
    ): TypeArgsResult {
        if (!explicitTypeArgs.isEmpty()) {
            if (explicitTypeArgs.size() != typeParams.size()) {
                for (a in callArgs) checkExpr(a)
                error(callLoc, "'$calleeName' expects ${typeParams.size()} type " +
                    "argument${if (typeParams.size() == 1) "" else "s"}, got ${explicitTypeArgs.size()}")
                return (null, true)
            }
            val out = ArrayList<SemType>()
            for (ta in explicitTypeArgs) {
                val t = checker.resolveType(ta)
                if (!checker.checkTypeArgValid(t, ta.loc)) {
                    for (a in callArgs) checkExpr(a)
                    return (null, true)
                }
                out.add(t)
            }
            return (out, false)
        }

        val tpNames = HashSet<String>()
        for (tp in typeParams) tpNames.add(tp.name)
        val inferred = HashMap<String, SemType>()

        if (expected != null && !expected.isError() && !expected.isNothing()) {
            val eb = tc.nonNull(expected)
            if (retTypeNode != null) {
                unifyTypePattern(retTypeNode, expected, tpNames, inferred)
            } else if (ctorTpl != null && eb.isKind(SemTypeKind.Class)) {
                matchExpectedClassSupertypes(ctorTpl, (eb as ClassType).cls, tpNames, inferred, 0)
            }
        }

        var argsChecked = false
        if (inferred.size() < typeParams.size()) {
            argsChecked = true
            // Pass 1: check non-lambda arguments first so parameter types seed lambda hints.
            for (i in 0 until callArgs.size()) {
                val a = callArgs[i]
                if (a is LambdaExpr) continue
                var hint: SemType? = null
                if (i < paramTypes.size()) {
                    val pn = paramTypes[i]
                    if (!typeNodeHasUnresolved(pn, tpNames, inferred)) {
                        hint = resolvePatternHint(pn, ownerEnv, inferred)
                    } else if (!pn.isFunc && pn.args.isEmpty()) {
                        val bound = inferred[pn.name]
                        if (bound != null) hint = if (pn.nullable) tc.nullable(bound) else bound
                    }
                }
                val at = if (done != null && done[i]) a.type else checkExpr(a, hint)
                if (i < paramTypes.size()) unifyTypePattern(paramTypes[i], at, tpNames, inferred)
            }
            // Pass 2: check lambda arguments with partial parameter hints when available.
            for (i in 0 until callArgs.size()) {
                val a = callArgs[i]
                if (a !is LambdaExpr) continue
                var at: SemType = tc.errorT
                if (done != null && done[i]) {
                    at = a.type
                } else if (i < paramTypes.size() && paramTypes[i].isFunc) {
                    val pn = paramTypes[i]
                    var expParams: ArrayList<SemType>? = ArrayList<SemType>()
                    for (pa in pn.args) {
                        if (typeNodeHasUnresolved(pa, tpNames, inferred)) {
                            expParams = null
                            break
                        }
                        val pt = resolvePatternHint(pa, ownerEnv, inferred)
                        if (pt == null) {
                            expParams = null
                            break
                        }
                        expParams!!.add(pt)
                    }
                    val rtNode = pn.retType!!
                    val expRet = if (!typeNodeHasUnresolved(rtNode, tpNames, inferred)) {
                        resolvePatternHint(rtNode, ownerEnv, inferred)
                    } else {
                        null
                    }
                    at = checkLambdaRaw(a, expParams, expRet)
                    a.type = at
                } else {
                    at = checkExpr(a)
                }
                if (i < paramTypes.size()) unifyTypePattern(paramTypes[i], at, tpNames, inferred)
            }
        }

        val out = ArrayList<SemType>()
        for (tp in typeParams) {
            val t = inferred[tp.name]
            if (t == null || t.isError()) {
                error(callLoc, "cannot infer type argument for '${tp.name}' in '$calleeName'")
                return (null, argsChecked)
            }
            if (!checker.checkTypeArgValid(t, callLoc)) return (null, argsChecked)
            out.add(t)
        }
        return (out, argsChecked)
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

    // --- Overloading (docs/overloading.md) ---

    // Whether a parameter of type `pattern` accepts `actual`; `own` are the
    // type parameters being inferred, with their bindings in `bind`.
    private fun accepts(
        pattern: SemType, actual: SemType, own: ArrayList<TypeParamSym>,
        bind: HashMap<TypeParamSym, SemType>, top: Boolean
    ): Boolean {
        if (actual.isError() || actual.isNothing()) return true
        if (pattern is ParamType) {
            var mine = false
            for (tp in own) if (tp === pattern.tp) mine = true
            if (mine) {
                if (actual.isKind(SemTypeKind.Null)) return true
                val a = if (pattern.nullable) tc.nonNull(actual) else actual
                if (!a.hasValue()) return false
                val prior = bind[pattern.tp]
                if (prior != null) return a === prior || (top && checker.assignable(a, prior))
                bind[pattern.tp] = a
                val bound = pattern.tp.bound
                return bound == null || accepts(bound, a, own, bind, true)
            }
        }
        if (!mentions(pattern, own)) return if (top) checker.assignable(actual, pattern) else actual === pattern
        if (actual.nullable && !pattern.nullable) return false
        val a = tc.nonNull(actual)
        if (pattern is ArrayType) {
            if (a !is ArrayType) return false
            val view = top && pattern.arrayKind == ArrayKind.ReadOnly
            return (view || a.arrayKind == pattern.arrayKind) && accepts(pattern.elem, a.elem, own, bind, false)
        }
        if (pattern is FuncType) {
            if (a !is FuncType || a.params.size() != pattern.params.size()) return false
            for (i in 0 until a.params.size())
                if (!accepts(pattern.params[i], a.params[i], own, bind, false)) return false
            return accepts(pattern.ret, a.ret, own, bind, false)
        }
        if (pattern is ClassType) {
            val ac = checker.classOf(a) ?: return false
            val supers = checker.superClasses(ac)
            for (s in supers) {
                val sd = s.genericDef
                if (sd == null || sd !== pattern.cls.genericDef) continue
                for (i in 0 until s.typeArgs.size())
                    if (!accepts(pattern.cls.typeArgs[i], s.typeArgs[i], own, bind, false)) return false
                return true
            }
        }
        return false
    }

    private fun mentions(t: SemType, own: ArrayList<TypeParamSym>): Boolean {
        if (own.isEmpty()) return false
        if (t is ParamType) {
            for (tp in own) if (tp === t.tp) return true
        } else if (t is ArrayType) {
            return mentions(t.elem, own)
        } else if (t is ClassType) {
            for (a in t.cls.typeArgs) if (mentions(a, own)) return true
        } else if (t is FuncType) {
            for (p in t.params) if (mentions(p, own)) return true
            return mentions(t.ret, own)
        }
        return false
    }

    private fun applicable(o: Overload, args: ArrayList<Expr>, done: ArrayList<Boolean>): Boolean {
        val own = o.fn.ownTypeParams
        val bind = HashMap<TypeParamSym, SemType>()
        for (i in 0 until args.size()) {
            val a = args[i]
            if (done[i]) {
                if (!accepts(o.params[i], a.type, own, bind, true)) return false
            } else {
                // A lambda not checked yet.
                val p = tc.nonNull(o.params[i])
                if (p is FuncType) {
                    val lam = a as LambdaExpr
                    if (lam.hasArrow && lam.params.size() != p.params.size()) return false
                } else if (!p.isParam() && !p.isKind(SemTypeKind.Any)) {
                    return false
                }
            }
        }
        return true
    }

    // Whether `b` accepts everything `a`'s parameters are declared to take.
    private fun fits(a: Overload, b: Overload): Boolean {
        val bind = HashMap<TypeParamSym, SemType>()
        for (i in 0 until a.params.size())
            if (!accepts(b.params[i], a.params[i], b.fn.ownTypeParams, bind, true)) return false
        return true
    }

    private fun signatureText(o: Overload): String {
        val sb = StringBuilder()
        sb.append(o.fn.name)
        sb.append("(")
        for (i in 0 until o.params.size()) {
            if (i > 0) sb.append(", ")
            sb.append(o.params[i].name())
        }
        sb.append(")")
        return sb.toString()
    }

    private fun signatureList(os: ArrayList<Overload>): String {
        val sb = StringBuilder()
        for (i in 0 until os.size()) {
            if (i > 0) sb.append(", ")
            sb.append(signatureText(os[i]))
        }
        return sb.toString()
    }

    // The overload a call refers to (an instance, if generic), or null after
    // reporting an error. With `argsChecked` false the caller still checks the
    // arguments against its parameters.
    private fun chooseOverload(
        name: String, loc: SourceLoc, typeArgs: ArrayList<TypeNode>, args: ArrayList<Expr>,
        all: ArrayList<Overload>, expected: SemType?
    ): Chosen? {
        val here = curClass()
        val cands = ArrayList<Overload>()
        for (o in all) {
            val hidden = o.fn.isPrivate && (if (o.owner != null) o.owner !== here else o.fn.fileId != loc.file)
            if (hidden || o.params.size() != args.size()) continue
            if (!typeArgs.isEmpty() && o.fn.ownTypeParams.size() != typeArgs.size()) continue
            cands.add(o)
        }
        if (cands.isEmpty()) {
            for (a in args) checkExpr(a)
            error(loc, "no overload of '$name' takes these arguments; candidates: ${signatureList(all)}")
            return null
        }
        if (cands.size() == 1 && !cands[0].fn.ownTypeParams.isEmpty()) {
            return instantiateChosen(cands[0], loc, typeArgs, args, null, expected)
        }
        if (cands.size() == 1) return (cands[0].fn, false)

        val done = ArrayList<Boolean>()
        for (i in 0 until args.size()) {
            val a = args[i]
            var common: SemType? = cands[0].params[i]
            for (o in cands) if (o.params[i] !== cands[0].params[i] || mentions(o.params[i], o.fn.ownTypeParams))
                common = null
            val check = !(a is LambdaExpr) || common != null
            if (check) checkExpr(a, common)
            done.add(check)
        }
        for (i in 0 until args.size()) if (done[i] && args[i].type.isError()) return null

        val ok = ArrayList<Overload>()
        for (o in cands) if (applicable(o, args, done)) ok.add(o)
        val best = ArrayList<Overload>()
        for (a in ok) {
            var beats = true
            for (b in ok) if (a !== b && (!fits(a, b) || fits(b, a))) beats = false
            if (beats) best.add(a)
        }
        if (best.size() != 1) {
            for (i in 0 until args.size()) if (!done[i]) checkExpr(args[i])
            if (ok.isEmpty()) {
                error(loc, "no overload of '$name' takes these arguments; candidates: ${signatureList(cands)}")
            } else {
                error(loc, "call of '$name' is ambiguous between: ${signatureList(ok)}")
            }
            return null
        }
        val o = best[0]
        if (!o.fn.ownTypeParams.isEmpty()) return instantiateChosen(o, loc, typeArgs, args, done, null)
        for (i in 0 until args.size()) if (!done[i]) checkExpr(args[i], o.params[i])
        return (o.fn, true)
    }

    private fun instantiateChosen(
        o: Overload, loc: SourceLoc, typeArgs: ArrayList<TypeNode>, args: ArrayList<Expr>,
        done: ArrayList<Boolean>?, expected: SemType?
    ): Chosen? {
        val tpl = o.fn.decl!!
        val pnodes = ArrayList<TypeNode>()
        for (p in tpl.params) pnodes.add(p.typeNode)
        val owner = o.owner
        val env: HashMap<String, SemType>? = if (owner != null) owner.typeEnv else null
        val tr = resolveOrInferTypeArgs(tpl.name, loc, tpl.typeParams, pnodes, tpl.retType, null, typeArgs, args, expected, env, done)
        val targs = tr.args ?: return null
        val fn = checker.instantiateFun(tpl, owner, targs, loc) ?: return null
        if (done == null) return (fn, tr.argsChecked)
        if (!tr.argsChecked) {
            for (i in 0 until args.size()) if (!done[i]) checkExpr(args[i], fn.params[i].type)
        }
        return (fn, true)
    }

    // The return type as `_`-shape text: `hole` is written as `_`.
    private fun shapeText(t: SemType, hole: SemType?): String {
        if (t === hole) return "_"
        val mark = if (t.nullable) "?" else ""
        if (t is ParamType) return "${t.tp.name}$mark"
        if (t is ArrayType) return "${arrayTypeName(t.arrayKind)}<${shapeText(t.elem, hole)}>$mark"
        if (t is ClassType && !t.cls.typeArgs.isEmpty()) {
            val sb = StringBuilder()
            sb.append(t.cls.decl.name)
            sb.append("<")
            for (i in 0 until t.cls.typeArgs.size()) {
                if (i > 0) sb.append(", ")
                sb.append(shapeText(t.cls.typeArgs[i], hole))
            }
            sb.append(">$mark")
            return sb.toString()
        }
        return t.name()
    }

    // The shapes of `ret` and its supertypes (not Any) around parameter `hole`.
    private fun shapesOf(ret: SemType, hole: SemType?): ArrayList<String> {
        val out = ArrayList<String>()
        out.add(shapeText(ret, hole))
        val c = checker.classOf(tc.nonNull(ret))
        if (c != null) {
            for (s in checker.superClasses(c)) {
                if (s === c || s === prog.anyClass) continue
                out.add(shapeText(if (ret.nullable) tc.nullable(s.type) else s.type, hole))
            }
        }
        return out
    }

    // Overloads return the same type, or the same shape of one parameter.
    fun checkOverloadReturns() {
        for (name in checker.topLevel.overloads.keys()) {
            val set = checker.topLevel.overloads[name]!!
            if (set.size() < 2) continue
            val os = ArrayList<Overload>()
            for (f in set) os.add(Overload(f, checker.paramTypes(f), null))
            checkReturnsOf(name, os)
        }
        for (c in prog.classes) {
            val names = HashSet<String>()
            val own = ArrayList<FunSym>()
            own.addAll(c.declaredFuns)
            own.addAll(c.genericDefs)
            for (fn in own) {
                if (!names.add(fn.name)) continue
                val os = checker.methodsNamed(c, fn.name)
                if (os.size() > 1) checkReturnsOf(fn.name, os)
            }
        }
    }

    private fun checkReturnsOf(name: String, os: ArrayList<Overload>) {
        // `_` stands for a return type not shared with the others.
        val rets = ArrayList<SemType>()
        for (o in os) {
            val r = ensureReturnType(o.fn, o.fn.decl!!.loc)
            if (r.isError()) return
            rets.add(r)
        }
        var minParams = os[0].params.size()
        for (o in os) if (o.params.size() < minParams) minParams = o.params.size()
        var failedAt = 0
        var shared = ""
        // Position -1: no parameter, so the types themselves must match.
        for (pos in -1 until minParams) {
            var common: ArrayList<String>? = null
            var k = 0
            while (k < os.size()) {
                if (rets[k].isNothing()) {
                    k++
                    continue
                }
                val shapes = shapesOf(rets[k], if (pos < 0) null else os[k].params[pos])
                var next = shapes
                if (common != null) {
                    next = ArrayList<String>()
                    for (s in common) for (t in shapes) if (s == t) {
                        next.add(s)
                        break
                    }
                }
                if (next.isEmpty()) break
                common = next
                k++
            }
            if (k == os.size()) return
            if (k >= failedAt) {
                failedAt = k
                shared = common!![0]
            }
        }
        val o = os[failedAt]
        error(o.fn.decl!!.loc, "'$name' overloads return $shared, but ${signatureText(o)} returns " +
            "${rets[failedAt].name()}")
    }

    private fun checkCall(c: CallExpr, expected: SemType?): SemType {
        val locV = peekLocal(c.callee)
        if (locV != null) {
            val vt = fnState().facts.find(locV) ?: locV.type
            if (tc.nonNull(vt).isKind(SemTypeKind.Func)) {
                lookupLocal(c.callee)
                c.mutates = true
                if (!c.typeArgs.isEmpty()) {
                    for (a in c.args) checkExpr(a)
                    error(c.loc, "'${c.callee}' does not take type arguments")
                    return tc.errorT
                }
                if (vt.nullable) {
                    for (a in c.args) checkExpr(a)
                    error(c.loc, "cannot directly invoke nullable function type ${vt.name()}; use " +
                        "'?.invoke(...)' or '!!'")
                    return tc.errorT
                }
                c.closureVar = locV
                c.closureType = vt
                return checkFuncCallArgs(c.loc, c.args, vt, c.callee)
            }
        }
        val cls = curClass()
        var fn: FunSym? = null
        if (cls != null) {
            val ms = checker.methodsNamed(cls, c.callee)
            if (ms.size() > 1) {
                val r = chooseOverload(c.callee, c.loc, c.typeArgs, c.args, ms, expected) ?: return tc.errorT
                checkMemberAccess(r.fn.owner!!, r.fn.isPrivate, r.fn.name, c.loc)
                c.implicitThis = true
                captureThis()
                return finishGenericCall(c, r.fn, r.argsChecked)
            }
            val gmOwner = checker.findGenericMethodOwner(cls, c.callee)
            if (gmOwner != null) {
                val tpl = gmOwner.genericMethods[c.callee]!!
                checkMemberAccess(gmOwner, tpl.isPrivate, tpl.name, c.loc)
                val pnodes = ArrayList<TypeNode>()
                for (p in tpl.params) pnodes.add(p.typeNode)
                val tr = resolveOrInferTypeArgs(tpl.name, c.loc, tpl.typeParams, pnodes, tpl.retType, null, c.typeArgs, c.args, expected, gmOwner.typeEnv, null)
                val targs = tr.args ?: return tc.errorT
                c.implicitThis = true
                captureThis()
                return finishGenericCall(c, checker.instantiateFun(tpl, gmOwner, targs, c.loc), tr.argsChecked)
            }
            val m = checker.findMethod(cls, c.callee)
            if (m != null) {
                fn = m
                c.implicitThis = true
                captureThis()
            } else {
                val prop = checker.findProp(cls, c.callee)
                if (prop != null) {
                    val pt = ensureType(prop, c.loc)
                    if (tc.nonNull(pt).isKind(SemTypeKind.Func)) {
                        checkMemberAccess(prop.owner, prop.isPrivate, prop.name, c.loc)
                        checkInitialized(prop, c.loc)
                        captureThis()
                        c.mutates = true
                        if (!c.typeArgs.isEmpty()) {
                            for (a in c.args) checkExpr(a)
                            error(c.loc, "'${c.callee}' does not take type arguments")
                            return tc.errorT
                        }
                        if (pt.nullable) {
                            for (a in c.args) checkExpr(a)
                            error(c.loc, "cannot directly invoke nullable function type ${pt.name()}; use " +
                                "'?.invoke(...)' or '!!'")
                            return tc.errorT
                        }
                        c.closureProp = prop
                        c.closureType = pt
                        return checkFuncCallArgs(c.loc, c.args, pt, c.callee)
                    }
                }
            }
        }
        if (fn == null) {
            val set = checker.topLevel.overloads[checker.topKey(c.callee, c.loc)]
            if (set != null && set.size() > 1) {
                val cands = ArrayList<Overload>()
                for (f in set) cands.add(Overload(f, checker.paramTypes(f), null))
                val r = chooseOverload(c.callee, c.loc, c.typeArgs, c.args, cands, expected) ?: return tc.errorT
                checker.checkTopAccess(r.fn.fileId, r.fn.isPrivate, r.fn.name, c.loc)
                return finishGenericCall(c, r.fn, r.argsChecked)
            }
            val gfn = checker.topLevel.genericFuns[checker.topKey(c.callee, c.loc)]
            if (gfn != null) {
                checker.checkTopAccess(gfn.loc.file, gfn.isPrivate, gfn.name, c.loc)
                val pnodes = ArrayList<TypeNode>()
                for (p in gfn.params) pnodes.add(p.typeNode)
                val tr = resolveOrInferTypeArgs(gfn.name, c.loc, gfn.typeParams, pnodes, gfn.retType, null, c.typeArgs, c.args, expected, null, null)
                val targs = tr.args ?: return tc.errorT
                return finishGenericCall(c, checker.instantiateFun(gfn, null, targs, c.loc), tr.argsChecked)
            }
            val gcls = checker.topLevel.genericClasses[checker.topKey(c.callee, c.loc)]
            if (gcls != null) {
                checker.checkTopAccess(gcls.loc.file, gcls.isPrivate, gcls.name, c.loc)
                if (gcls.isInterface || gcls.isAbstract || gcls.isSealed) {
                    for (a in c.args) checkExpr(a)
                    error(c.loc, instantiationError(gcls.isInterface, gcls.isSealed, gcls.name))
                    return tc.errorT
                }
                val pnodes = ArrayList<TypeNode>()
                for (p in gcls.params) pnodes.add(p.typeNode)
                val tr = resolveOrInferTypeArgs(gcls.name, c.loc, gcls.typeParams, pnodes, null, gcls, c.typeArgs, c.args, expected, null, null)
                val targs = tr.args ?: return tc.errorT
                val inst = checker.instantiateClass(gcls, targs, c.loc) ?: return tc.errorT
                return finishGenericCall(c, inst.ctor, tr.argsChecked)
            }
            val calleeKey = checker.topKey(c.callee, c.loc)
            val topFn = checker.topLevel.funs[calleeKey]
            if (topFn != null) {
                fn = topFn
            } else {
                val target = checker.topLevel.classes[calleeKey]
                if (target != null) {
                    if (target.isInterface || target.isAbstract || target.isSealed) {
                        for (a in c.args) checkExpr(a)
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
                for (a in c.args) checkExpr(a)
                error(c.loc, "enum class '${fn.owner!!.name}' cannot be instantiated directly")
                return tc.errorT
            }
            if (fn.isCtor && fn.owner === prog.stringClass && !prog.isStdlib(c.loc.file)) {
                error(c.loc, "String cannot be constructed directly; use 'stringFromBytes(bytes, len)'")
                return tc.errorT
            }
            if (c.implicitThis) checkMemberAccess(fn.owner!!, fn.isPrivate, fn.name, c.loc)
            else checker.checkTopAccess(fn.fileId, fn.isPrivate, fn.name, c.loc)
            val res = checkArgsList(c.loc, c.args, fn.params, fn.name, tc.unitT)
            for (a in c.args) if (a.mutates) c.mutates = true
            val ret = if (fn.isCtor) fn.ret!! else ensureReturnType(fn, c.loc)
            if (!c.typeArgs.isEmpty()) {
                error(c.loc, "'${c.callee}' does not take type arguments")
                return tc.errorT
            }
            if (res.isError() || res.isNothing()) return res
            return ret
        }
        val bt = checkBuiltinCall(c, expected)
        if (bt != null) return bt
        val g = checker.topLevel.globals[checker.topKey(c.callee, c.loc)]
        if (g != null) {
            val gt = ensureType(g, c.loc)
            if (tc.nonNull(gt).isKind(SemTypeKind.Func)) {
                checker.checkTopAccess(g.loc.file, g.isPrivate, g.name, c.loc)
                checkInitialized(g, c.loc)
                c.mutates = true
                if (!c.typeArgs.isEmpty()) {
                    for (a in c.args) checkExpr(a)
                    error(c.loc, "'${c.callee}' does not take type arguments")
                    return tc.errorT
                }
                if (gt.nullable) {
                    for (a in c.args) checkExpr(a)
                    error(c.loc, "cannot directly invoke nullable function type ${gt.name()}; use " +
                        "'?.invoke(...)' or '!!'")
                    return tc.errorT
                }
                c.closureGlobal = g
                c.closureType = gt
                return checkFuncCallArgs(c.loc, c.args, gt, c.callee)
            }
        }
        for (a in c.args) checkExpr(a)
        if (locV != null || (cls != null && checker.findProp(cls, c.callee) != null) || g != null)
            error(c.loc, "'${c.callee}' is not a function")
        else
            error(c.loc, "unresolved reference '${c.callee}'")
        return tc.errorT
    }

    private fun checkAllArgs(c: CallExpr, hint: SemType?) {
        for (a in c.args) {
            checkExpr(a, hint)
            if (a.mutates) c.mutates = true
        }
    }

    private fun builtinArity(c: CallExpr, want: Int): Boolean {
        if (c.args.size() == want) return true
        error(c.loc, "'${c.callee}' expects $want argument${if (want == 1) "" else "s"}, got ${c.args.size()}")
        return false
    }

    private fun builtinNoTypeArgs(c: CallExpr): Boolean {
        if (c.typeArgs.isEmpty()) return true
        error(c.loc, "'${c.callee}' does not take type arguments")
        return false
    }

    private fun poisonedArgs(c: CallExpr): SemType? {
        for (a in c.args) if (a.type.isError()) return tc.errorT
        for (a in c.args) if (a.type.isNothing()) return tc.nothingT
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
            val t = c.args[0].type
            if (t.isNumeric() || t.isKind(SemTypeKind.Boolean) || t.isNarrowInt() ||
                t.isKind(SemTypeKind.String) || t.isKind(SemTypeKind.Null))
                return tc.unitT
            error(startOf(c.args[0]), "println of ${t.name()} is not supported yet")
            return tc.errorT
        }

        if (n == "arrayOfNulls") {
            c.builtin = Builtin.NewArray
            checkAllArgs(c, tc.intT)
            if (c.typeArgs.size() != 1) {
                error(c.loc, "'arrayOfNulls' needs a type argument, as in 'arrayOfNulls<String>(n)'")
                return tc.errorT
            }
            val elem = checker.resolveType(c.typeArgs[0])
            if (!builtinArity(c, 1) || elem.isError()) return tc.errorT
            if (!require(c.args[0], tc.intT)) return tc.errorT
            if (!elem.isRef() && !elem.isParam()) {
                error(c.typeArgs[0].loc, "'arrayOfNulls<${elem.name()}>' is not supported (it would box its " +
                    "elements)")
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
                val e = checker.resolveType(c.typeArgs[0])
                if (e.isError()) {
                    checkAllArgs(c, null)
                    return e
                }
                elem = e
            } else if (expected != null && expected is ArrayType) {
                elem = expected.elem
            }
            var ok = true
            var joined: SemType? = null
            for (a in c.args) {
                // With a known primitive element type, literals take it, as in
                // `arrayOf<Double>(1, 2)`.
                if (elem != null && elem.isPrimitiveKind() && !elem.nullable) checkLiteralOperand(a, elem)
                else checkExpr(a, elem)
                val t = a.type
                if (a.mutates) c.mutates = true
                if (elem != null) {
                    if (!require(a, elem)) ok = false
                } else if (joined == null) {
                    joined = t
                } else {
                    val j = checker.join(joined, t)
                    if (j != null) {
                        joined = j
                    } else {
                        error(startOf(a), "arrayOf elements have incompatible types ${joined.name()} and " +
                            "${t.name()}")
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
            if (fin.isNullablePrimitive() || fin.isUnit() || fin.isNothing()) {
                error(c.loc, "arrays of ${fin.name()} are not supported")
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
            val elem = checker.resolveType(c.typeArgs[0])
            if (!builtinArity(c, 1) || elem.isError()) return tc.errorT
            if (!require(c.args[0], tc.intT)) return tc.errorT
            if (elem.isUnit() || elem.isNothing() || elem.isNullablePrimitive()) {
                error(c.typeArgs[0].loc, "'allocArray<${elem.name()}>' is not supported")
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
            val t = checker.resolveType(c.typeArgs[0])
            if (!builtinArity(c, 0) || t.isError()) return tc.errorT
            if (!t.hasValue()) {
                error(c.typeArgs[0].loc, "'defaultValue<${t.name()}>' is not supported")
                return tc.errorT
            }
            return t
        }
        if (n == "identityHash") {
            c.builtin = Builtin.IdentityHash
            checkAllArgs(c, null)
            if (!builtinNoTypeArgs(c) || !builtinArity(c, 1)) return tc.errorT
            val p = poisonedArgs(c)
            if (p != null) return p
            if (!c.args[0].type.isRef()) {
                error(startOf(c.args[0]), "'identityHash' needs a reference, found ${c.args[0].type.name()}")
                return tc.errorT
            }
            return tc.intT
        }
        if (n == "hashOf") {
            c.builtin = Builtin.HashOf
            checkAllArgs(c, null)
            if (!builtinNoTypeArgs(c) || !builtinArity(c, 1)) return tc.errorT
            val p = poisonedArgs(c)
            if (p != null) return p
            val at = c.args[0].type
            if (!at.hasValue() && !at.isKind(SemTypeKind.Null)) {
                error(startOf(c.args[0]), "'hashOf' cannot be applied to ${at.name()}")
                return tc.errorT
            }
            val base = tc.nonNull(at)
            if (base.isParam()) {
                return tc.intT
            }
            val hc = checker.classOf(base)
            if (hc != null) {
                val hm = checker.findByArity(hc, "hashCode", 0)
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
        val ctorKind = arrayKindOf(n)
        if (ctorKind == ArrayKind.ReadOnly) {
            checkAllArgs(c, null)
            error(c.loc, "'ReadOnlyArray' cannot be constructed; pass an Array or an ImmutableArray where one is expected")
            return tc.errorT
        }
        if (ctorKind != null) {
            if (c.typeArgs.size() > 1) {
                checkAllArgs(c, null)
                error(c.loc, "'$n' takes at most one type argument")
                return tc.errorT
            }
            if (c.args.size() == 1) {  // Array<Int>(n): primitive elements start at zero
                var zeroed: SemType? = null
                if (c.typeArgs.size() == 1) zeroed = checker.resolveType(c.typeArgs[0])
                else if (expected != null && expected is ArrayType) zeroed = expected.elem
                if (zeroed != null && zeroed.isPrimitiveKind() && !zeroed.nullable) {
                    c.builtin = Builtin.NewArray
                    checkAllArgs(c, tc.intT)
                    if (!require(c.args[0], tc.intT)) return tc.errorT
                    val p = poisonedArgs(c)
                    if (p != null) return p
                    return tc.arrayOfKind(zeroed, ctorKind)
                }
            }
            if (c.args.size() != 2) {
                checkAllArgs(c, null)
                if (c.args.size() < 2)
                    error(c.loc, "the '$n' constructor needs an initializer lambda, which expects (size, init); " +
                        "use 'arrayOfNulls<T>(n)' or 'arrayOf(...)'")
                else
                    error(c.loc, "'$n' expects 2 arguments, got ${c.args.size()}")
                return tc.errorT
            }
            c.builtin = Builtin.ArrayInit
            c.mutates = true
            checkExpr(c.args[0], tc.intT)
            var ok = require(c.args[0], tc.intT)
            var elem: SemType? = null
            if (c.typeArgs.size() == 1) {
                val a0 = c.typeArgs[0]
                val e = checker.resolveType(a0)
                if (e.isError()) {
                    checkExpr(c.args[1])
                    return tc.errorT
                }
                if (e.isNullablePrimitive() || e.isUnit() || e.isNothing()) {
                    error(a0.loc, "arrays of ${e.name()} are not supported")
                    checkExpr(c.args[1])
                    return tc.errorT
                }
                elem = e
            } else if (expected != null && expected is ArrayType) {
                elem = expected.elem
            }
            val ps = ArrayList<SemType>()
            ps.add(tc.intT)
            if (elem != null) {
                val wantFn = tc.funcType(ps, elem)
                checkExpr(c.args[1], wantFn)
                if (!require(c.args[1], wantFn)) ok = false
            } else {
                val arg1 = c.args[1]
                var fnT: SemType = tc.errorT
                if (arg1 is LambdaExpr) {
                    fnT = checkLambdaRaw(arg1, ps, null)
                    arg1.type = fnT
                } else {
                    fnT = checkExpr(arg1)
                }
                if (fnT.isError()) return tc.errorT
                if (fnT !is FuncType || fnT.nullable || fnT.params.size() != 1 || fnT.params[0] !== tc.intT) {
                    error(startOf(arg1), "type mismatch: expected (Int) -> T, found ${fnT.name()}")
                    return tc.errorT
                }
                elem = (fnT as FuncType).ret
            }
            if (!ok) return tc.errorT
            val p = poisonedArgs(c)
            if (p != null) return p
            val fin = elem!!
            if (fin.isError()) return tc.errorT
            if (fin.isNullablePrimitive()) {
                error(c.loc, "nullable type '${tc.nonNull(fin).name()}?' is not supported yet (it would need " +
                    "boxing)")
                return tc.errorT
            }
            if (fin.isUnit() || fin.isNothing()) {
                error(c.loc, "arrays of ${fin.name()} are not supported")
                return tc.errorT
            }
            if (fin.isKind(SemTypeKind.Null)) {
                error(c.loc, "cannot infer the element type of 'Array'; add a type argument, as in 'Array<String?>(n) { null }'")
                return tc.errorT
            }
            return tc.arrayOfKind(fin, ctorKind)
        }
        if (!c.typeArgs.isEmpty()) {
            checkAllArgs(c, null)
            error(c.loc, "unresolved reference '$n'")
            return tc.errorT
        }
        return null
    }

    private fun safeResult(t: SemType, loc: SourceLoc, allowNp: Boolean): SemType {
        if (t.isError() || t.isUnit()) return t
        if (t.isNothing()) return tc.unitT
        if (t.isPrimitiveKind() && !allowNp) {
            error(loc, "this safe call has type ${t.name()}?; nullable ${t.name()} is not supported yet (it " +
                "would need boxing), so use '?:' to give a default or '!!'")
            return tc.errorT
        }
        markNullableUse(t)
        return tc.nullable(t)
    }

    // `a.b` as a dotted chain of plain names, or "".
    private fun dottedPath(e: Expr): String = when (e) {
        is NameExpr -> e.name
        is MemberExpr -> {
            if (e.safe) "" else {
                val r = dottedPath(e.receiver)
                if (r.isEmpty()) "" else "$r.${e.name}"
            }
        }
        else -> ""
    }

    private fun firstName(e: Expr): String = when (e) {
        is NameExpr -> e.name
        is MemberExpr -> firstName(e.receiver)
        else -> ""
    }

    // Whether `e` names a package (`a.b`): a dotted chain whose first name is
    // not a local, property or top-level declaration (those shadow packages).
    private fun isPackageRef(e: Expr): Boolean {
        val path = dottedPath(e)
        if (path.isEmpty() || !checker.packageScope.packageNames.contains(path)) return false
        val first = firstName(e)
        if (lookupLocal(first) != null) return false
        val cc = curClass()
        if (cc != null && (cc.propsByName.containsKey(first) || checker.findMethod(cc, first) != null)) return false
        val k = checker.topKey(first, e.loc)
        return !(checker.topLevel.globals.containsKey(k) || checker.topLevel.classes.containsKey(k) || checker.topLevel.funs.containsKey(k) ||
            checker.topLevel.genericClasses.containsKey(k) || checker.topLevel.genericFuns.containsKey(k))
    }

    private fun resolveEnumReceiver(recv: Expr): ClassSym? {
        if (recv is MemberExpr && isPackageRef(recv.receiver)) {
            val qc = checker.topLevel.classes["${dottedPath(recv.receiver)}.${recv.name}"]
            return if (qc != null && qc.isEnum) qc else null
        }
        if (recv !is NameExpr) return null
        if (lookupLocal(recv.name) != null) return null
        val cc = curClass()
        if (cc != null && cc.propsByName.containsKey(recv.name)) return null
        val rk = checker.topKey(recv.name, recv.loc)
        if (checker.topLevel.globals.containsKey(rk)) return null
        val c = checker.topLevel.classes[rk]
        if (c != null && c.isEnum) return c
        return null
    }

    private fun checkMember(m: MemberExpr, allowNp: Boolean): SemType {
        if (!m.safe && isPackageRef(m.receiver)) {
            val q = NameExpr(m.nameLoc, "${dottedPath(m.receiver)}.${m.name}")
            m.qualified = q
            val qt = checkExpr(q, null, allowNp)
            m.mutates = q.mutates
            return qt
        }
        val ec = resolveEnumReceiver(m.receiver)
        if (ec != null) {
            checker.checkTopAccess(ec.fileId, ec.isPrivate, ec.name, m.receiver.loc)
            m.receiver.type = ec.type
            if (m.safe) {
                error(m.nameLoc, "safe access '?.' cannot be used on enum class '${ec.name}'")
                return tc.errorT
            }
            if (m.name == "entries") {
                m.enumGlobal = ec.entriesGlobal
                return ec.entriesGlobal!!.type!!
            }
            val eg = ec.enumEntriesByName[m.name]
            if (eg != null) {
                m.enumGlobal = eg
                return ec.type
            }
            error(m.nameLoc, "unresolved enum entry '${m.name}' on '${ec.name}'")
            return tc.errorT
        }
        val rt = checkExpr(m.receiver)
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
        val c = checker.classOf(base)
        if (c != null) {
            val prop = checker.findProp(c, m.name)
            if (prop != null) {
                m.prop = prop
                checkMemberAccess(prop.owner, prop.isPrivate, prop.name, m.nameLoc)
                if (m.receiver is ThisExpr) checkInitialized(prop, m.nameLoc)
                t = ensureType(prop, m.nameLoc)
            } else if (checker.findMethod(c, m.name) != null) {
                error(m.nameLoc, "'${m.name}' is a method; call it with '()'")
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
            error(m.nameLoc, "unresolved reference '${m.name}' on ${rt.name()}")
            return tc.errorT
        }
        return if (m.safe) safeResult(t, m.nameLoc, allowNp) else t
    }

    private fun isArrayMethod(n: String): Boolean = n == "unsafeFreeze" || n == "toImmutableArray" || n == "toArray"

    // The conversions between the array types. `unsafeFreeze` makes the array
    // itself immutable without a copy; nothing checks that it is not written
    // through an older reference afterwards.
    private fun checkArrayMethod(m: MemberCallExpr, rt: SemType, base: ArrayType, allowNp: Boolean): SemType {
        for (a in m.args) checkExpr(a)
        if (!m.typeArgs.isEmpty()) {
            error(m.nameLoc, "'${m.name}' does not take type arguments")
            return tc.errorT
        }
        if (!m.args.isEmpty()) {
            error(m.nameLoc, "'${m.name}' expects 0 arguments")
            return tc.errorT
        }
        if (rt.nullable && !m.safe) {
            nullableReceiverError(m.nameLoc, rt)
            return tc.errorT
        }
        var kind = ArrayKind.Immutable
        if (m.name == "toArray") {
            m.builtin = Builtin.ArrayToArray
            kind = ArrayKind.Mutable
        } else if (m.name == "toImmutableArray") {
            m.builtin = Builtin.ArrayToImmutable
        } else {
            if (base.arrayKind != ArrayKind.Mutable) {
                error(m.nameLoc, "'unsafeFreeze' needs an Array, found ${rt.name()}; use 'toImmutableArray()'")
                return tc.errorT
            }
            m.builtin = Builtin.ArrayFreeze
        }
        val result = tc.arrayOfKind(base.elem, kind)
        return if (m.safe) safeResult(result, m.nameLoc, allowNp) else result
    }

    private fun checkMemberCall(m: MemberCallExpr, expected: SemType?, allowNp: Boolean): SemType {
        if (!m.safe && !m.infix && isPackageRef(m.receiver)) {
            val q = CallExpr(m.nameLoc, "${dottedPath(m.receiver)}.${m.name}", m.typeArgs, m.args)
            m.qualified = q
            val qt = checkExpr(q, expected, allowNp)
            m.mutates = q.mutates
            return qt
        }
        if (m.receiver is SuperExpr) {
            if (m.safe) {
                error(m.nameLoc, "safe call '?.' cannot be used on 'super'")
                return tc.errorT
            }
            val cc = curClass()
            val par = if (cc != null) cc.parent else null
            if (cc == null || par == null) {
                for (a in m.args) checkExpr(a)
                error(m.receiver.loc, if (cc == null) "'super' is only allowed inside a class"
                                      else "class '${cc.name}' has no superclass")
                return tc.errorT
            }
            m.receiver.type = par.type
            val supers = checker.methodsNamed(par, m.name)
            var fn = checker.findMethod(par, m.name)
            var argsChecked = false
            if (supers.size() > 1) {
                val r = chooseOverload(m.name, m.nameLoc, m.typeArgs, m.args, supers, expected) ?: return tc.errorT
                fn = r.fn
                argsChecked = r.argsChecked
            }
            if (fn == null) {
                for (a in m.args) checkExpr(a)
                error(m.nameLoc, if (par === prog.anyClass) "class '${cc.name}' has no superclass with a method '${m.name}'"
                                 else "unresolved method '${m.name}' on superclass")
                return tc.errorT
            }
            checkMemberAccess(fn.owner!!, fn.isPrivate, fn.name, m.nameLoc)
            if (fn.isAbstract) {
                if (!argsChecked) for (a in m.args) checkExpr(a)
                error(m.nameLoc, "cannot call abstract method via 'super'")
                return tc.errorT
            }
            m.isSuperCall = true
            captureThis()
            m.fn = fn
            m.dispatchOwner = par
            val res = if (argsChecked) checkCheckedArgs(m.nameLoc, m.args, fn.params, fn.name, tc.unitT)
                      else checkArgsList(m.nameLoc, m.args, fn.params, fn.name, tc.unitT)
            for (a in m.args) if (a.mutates) m.mutates = true
            val ret = ensureReturnType(fn, m.nameLoc)
            if (res.isError() || res.isNothing()) return res
            return ret
        }

        val rt = checkExpr(m.receiver)
        m.mutates = m.receiver.mutates
        val base = tc.nonNull(rt)
        if (!base.isRef()) m.safe = false

        val c = checker.classOf(base)
        if (c != null && !rt.isError()) {
            val ms = checker.methodsNamed(c, m.name)
            if (ms.size() > 1) {
                val before = fnState().facts.copy()
                val expHint = if (m.safe) null else expected
                val r = chooseOverload(m.name, m.nameLoc, m.typeArgs, m.args, ms, expHint)
                if (r == null) return tc.errorT
                val ofn = r.fn
                checkMemberAccess(ofn.owner!!, ofn.isPrivate, ofn.name, m.nameLoc)
                m.fn = ofn
                m.dispatchOwner = if (ofn.ownTypeParams.isEmpty() && ofn.ownTypeArgs.isEmpty()) c else ofn.owner
                val res = if (r.argsChecked) checkCheckedArgs(m.nameLoc, m.args, ofn.params, ofn.name, tc.unitT)
                          else checkArgsList(m.nameLoc, m.args, ofn.params, ofn.name, tc.unitT)
                if (m.safe) fnState().facts = checker.intersectFacts(before, fnState().facts)
                for (a in m.args) if (a.mutates) m.mutates = true
                val ret = ensureReturnType(ofn, m.nameLoc)
                if (!m.safe && rt.nullable) {
                    nullableReceiverError(m.nameLoc, rt)
                    return tc.errorT
                }
                if (res.isError()) return res
                if (res.isNothing() && !m.safe) return res
                return if (m.safe) safeResult(ret, m.nameLoc, allowNp) else ret
            }
            val gmOwner = checker.findGenericMethodOwner(c, m.name)
            if (gmOwner != null) {
                val tpl = gmOwner.genericMethods[m.name]!!
                checkMemberAccess(gmOwner, tpl.isPrivate, tpl.name, m.nameLoc)
                val pnodes = ArrayList<TypeNode>()
                for (p in tpl.params) pnodes.add(p.typeNode)
                val before = fnState().facts.copy()
                val expHint = if (m.safe) null else expected
                val tr = resolveOrInferTypeArgs(tpl.name, m.nameLoc, tpl.typeParams, pnodes, tpl.retType, null, m.typeArgs, m.args, expHint, gmOwner.typeEnv, null)
                if (m.safe) fnState().facts = checker.intersectFacts(before, fnState().facts)
                val targs = tr.args ?: return tc.errorT
                val gfn = checker.instantiateFun(tpl, gmOwner, targs, m.nameLoc) ?: return tc.errorT
                m.fn = gfn
                m.dispatchOwner = gmOwner
                val res = if (tr.argsChecked) checkCheckedArgs(m.nameLoc, m.args, gfn.params, gfn.name, tc.unitT)
                          else checkArgsList(m.nameLoc, m.args, gfn.params, gfn.name, tc.unitT)
                if (m.safe && !tr.argsChecked) fnState().facts = checker.intersectFacts(before, fnState().facts)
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
            val fn = checker.findMethod(c, m.name)
            if (fn == null) {
                val prop = checker.findProp(c, m.name)
                if (prop != null) {
                    checkMemberAccess(prop.owner, prop.isPrivate, prop.name, m.nameLoc)
                    if (m.receiver is ThisExpr) checkInitialized(prop, m.nameLoc)
                    val pt = ensureType(prop, m.nameLoc)
                    if (tc.nonNull(pt).isKind(SemTypeKind.Func)) {
                        m.mutates = true
                        if (!m.typeArgs.isEmpty()) {
                            for (a in m.args) checkExpr(a)
                            error(m.nameLoc, "'${m.name}' does not take type arguments")
                            return tc.errorT
                        }
                        if (pt.nullable) {
                            for (a in m.args) checkExpr(a)
                            error(m.nameLoc, "cannot directly invoke nullable function property '${m.name}' of " +
                                "type ${pt.name()}; use '?.invoke(...)' or '!!'")
                            return tc.errorT
                        }
                        m.prop = prop
                        m.closureType = pt
                        val before = fnState().facts.copy()
                        val res = checkFuncCallArgs(m.nameLoc, m.args, pt, m.name)
                        if (m.safe) fnState().facts = checker.intersectFacts(before, fnState().facts)
                        if (!m.safe && rt.nullable) {
                            nullableReceiverError(m.nameLoc, rt)
                            return tc.errorT
                        }
                        if (res.isError()) return res
                        if (res.isNothing() && !m.safe) return res
                        return if (m.safe) safeResult(res, m.nameLoc, allowNp) else res
                    }
                    for (a in m.args) checkExpr(a)
                    error(m.nameLoc, "'${m.name}' is a property of ${c.prettyName()}, not a method")
                } else {
                    for (a in m.args) checkExpr(a)
                    error(m.nameLoc, "unresolved reference '${m.name}' on ${rt.name()}")
                }
                return tc.errorT
            }
            if (!m.typeArgs.isEmpty()) {
                for (a in m.args) checkExpr(a)
                error(m.nameLoc, "'${m.name}' does not take type arguments")
                return tc.errorT
            }
            checkMemberAccess(fn.owner!!, fn.isPrivate, fn.name, m.nameLoc)
            m.fn = fn
            m.dispatchOwner = c
            val before = fnState().facts.copy()
            val res = checkArgsList(m.nameLoc, m.args, fn.params, fn.name, tc.unitT)
            if (m.safe) fnState().facts = checker.intersectFacts(before, fnState().facts)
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

        if (base.isKind(SemTypeKind.Func) && !rt.isError() && m.name == "invoke") {
            m.mutates = true
            if (!m.typeArgs.isEmpty()) {
                for (a in m.args) checkExpr(a)
                error(m.nameLoc, "'invoke' does not take type arguments")
                return tc.errorT
            }
            m.builtin = Builtin.ClosureInvoke
            m.closureType = base
            val before = fnState().facts.copy()
            val res = checkFuncCallArgs(m.nameLoc, m.args, base, "invoke")
            if (m.safe) fnState().facts = checker.intersectFacts(before, fnState().facts)
            if (rt.isNothing()) return tc.nothingT
            if (!m.safe && rt.nullable) {
                nullableReceiverError(m.nameLoc, rt)
                return tc.errorT
            }
            if (res.isError()) return res
            if (res.isNothing() && !m.safe) return res
            return if (m.safe) safeResult(res, m.nameLoc, allowNp) else res
        }

        if (base is ArrayType && !rt.isError() && isArrayMethod(m.name)) return checkArrayMethod(m, rt, base, allowNp)

        // Built-in primitive methods
        val n = m.name
        val isShift = n == "shl" || n == "shr" || n == "ushr"
        for (a in m.args) {
            val hint = if (isShift) tc.intT else if (rt.isIntegral()) rt else null
            checkExpr(a, hint)
            if (a.mutates) m.mutates = true
        }
        if (rt.isError()) return tc.errorT
        for (a in m.args) if (a.type.isError()) return tc.errorT
        if (rt.isNothing()) return tc.nothingT
        for (a in m.args) if (a.type.isNothing()) return tc.nothingT
        if (rt.nullable && !m.safe) {
            nullableReceiverError(m.nameLoc, rt)
            return tc.errorT
        }
        val isCh = rt.isKind(SemTypeKind.Char)
        val conversion = conversionBuiltin(n)
        if (conversion != null) {
            // Every integer converts to every integer type and to Double;
            // Double only to the 32- and 64-bit ones.
            val fromDouble = rt.isKind(SemTypeKind.Double) && (n == "toInt" || n == "toLong" ||
                n == "toUInt" || n == "toULong" || n == "toDouble")
            if (rt.isInteger() || isCh || fromDouble) {
                if (m.args.size() != 0) {
                    error(m.nameLoc, "'$n' expects 0 arguments")
                    return tc.errorT
                }
                m.builtin = conversion
                return conversionResult(conversion)
            }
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
        if (isShift && rt.isIntegral() && !(n == "ushr" && rt.isUnsigned())) {
            if (m.args.size() != 1 || !require(m.args[0], tc.intT)) return tc.errorT
            m.builtin = if (n == "shl") Builtin.Shl else if (n == "shr") Builtin.Shr else Builtin.Ushr
            return rt
        }
        if (m.infix)
            error(m.nameLoc, "unresolved infix function '$n' for ${rt.name()}")
        else
            error(m.nameLoc, "unresolved reference '$n' on ${rt.name()}")
        return tc.errorT
    }

    private fun conversionResult(b: Builtin): SemType = when (b) {
        Builtin.ToByte -> tc.byteT
        Builtin.ToUByte -> tc.ubyteT
        Builtin.ToShort -> tc.shortT
        Builtin.ToUShort -> tc.ushortT
        Builtin.ToInt -> tc.intT
        Builtin.ToUInt -> tc.uintT
        Builtin.ToLong -> tc.longT
        Builtin.ToULong -> tc.ulongT
        else -> tc.doubleT
    }

    private fun checkIndex(x: IndexExpr): SemType {
        val tt = checkExpr(x.target)
        if (tt.isError()) {
            checkExpr(x.index)
            x.mutates = x.target.mutates || x.index.mutates
            return tc.errorT
        }
        if (tt.isNothing()) {
            checkExpr(x.index)
            x.mutates = x.target.mutates || x.index.mutates
            return tc.nothingT
        }
        if (tt.nullable) {
            checkExpr(x.index)
            nullableReceiverError(x.loc, tt)
            return tc.errorT
        }
        if (tt.isKind(SemTypeKind.String)) {
            checkExpr(x.index, tc.intT)
            x.mutates = x.target.mutates || x.index.mutates
            error(x.loc, "indexing a String is not supported yet (there is no Char type)")
            return tc.errorT
        }
        if (tt is ArrayType) {
            val it = checkExpr(x.index, tc.intT)
            x.mutates = x.target.mutates || x.index.mutates
            val p = poisoned2(tt, it)
            if (p != null) return p
            if (!require(x.index, tc.intT)) return tc.errorT
            return tt.elem
        }
        val c = checker.classOf(tt)
        if (c != null) {
            val getFn = checker.findByArity(c, "get", 1)
            if (getFn != null && getFn.params.size() == 1) {
                checkMemberAccess(getFn.owner!!, getFn.isPrivate, getFn.name, x.loc)
                val idxWant = getFn.params[0].type
                val it = checkExpr(x.index, idxWant)
                x.mutates = x.target.mutates || x.index.mutates
                val p = poisoned2(tt, it)
                if (p != null) return p
                if (!require(x.index, idxWant)) return tc.errorT
                x.getFn = getFn
                x.dispatchOwner = c
                return ensureReturnType(getFn, x.loc)
            }
        }
        checkExpr(x.index)
        error(x.loc, "a value of type ${tt.name()} cannot be indexed")
        return tc.errorT
    }

    private fun checkNotNull(e: NotNullExpr, expected: SemType?): SemType {
        allowNullablePrim = true
        val t = checkExpr(e.operand, if (expected != null) tc.nullable(expected) else null)
        e.mutates = e.operand.mutates
        if (t.isError()) return tc.errorT
        if (t.isNothing()) return tc.nothingT
        if (t.isKind(SemTypeKind.Null)) return tc.nothingT
        val v = localOf(e.operand)
        if (v != null) checker.narrowNonNull(fnState().facts, v)
        return tc.nonNull(t)
    }

    private fun checkElvis(e: ElvisExpr, expected: SemType?): SemType {
        allowNullablePrim = true
        val lt = checkExpr(e.lhs, if (expected != null) tc.nullable(expected) else null)
        val afterLhs = fnState().facts.copy()
        val hint = if (expected != null) expected else if (lt.isRef() || lt.isPrimitiveKind()) tc.nonNull(lt) else null
        val rt = checkExpr(e.rhs, hint)
        e.mutates = e.lhs.mutates || e.rhs.mutates
        if (rt.isNothing()) {
            fnState().facts = afterLhs
            val v = localOf(e.lhs)
            if (v != null) checker.narrowNonNull(fnState().facts, v)
        } else {
            fnState().facts = checker.intersectFacts(afterLhs, fnState().facts)
        }
        if (lt.isError() || rt.isError()) return tc.errorT
        if (lt.isNothing()) return lt
        if (lt.isKind(SemTypeKind.Null)) return rt
        return unify(tc.nonNull(lt), rt, e.loc, "'?:'")
    }

    private fun checkIs(e: IsExpr): SemType {
        val ot = checkExpr(e.operand)
        e.mutates = e.operand.mutates
        val tt = checker.resolveTestType(e.target, ot)
        e.targetType = tt
        val p = poisoned2(ot, tt)
        if (p != null) return p
        if (!ot.isRef()) {
            error(e.loc, "'is' requires a reference operand, found ${ot.name()}")
            return tc.errorT
        }
        if (!tt.isRef() || tt.isKind(SemTypeKind.Null)) {
            error(e.target.loc, "'is' target must be a reference type, found ${tt.name()}")
            return tc.errorT
        }
        return tc.boolT
    }

    private fun checkCast(e: CastExpr): SemType {
        val ot = checkExpr(e.operand)
        e.mutates = e.operand.mutates
        val tt = checker.resolveTestType(e.target, ot)
        e.targetType = tt
        val p = poisoned2(ot, tt)
        if (p != null) return p
        if (!ot.isRef()) {
            error(e.loc, "'as' requires a reference operand, found ${ot.name()}")
            return tc.errorT
        }
        if (!tt.isRef() || tt.isKind(SemTypeKind.Null)) {
            error(e.target.loc, "'as' target must be a reference type, found ${tt.name()}")
            return tc.errorT
        }
        if (!e.safe && !tt.nullable) {
            val v = localOf(e.operand)
            if (v != null) checker.narrowFact(fnState().facts, v, tt)
        }
        return if (e.safe) tc.nullable(tt) else tt
    }

    private fun isRangeElem(t: SemType): Boolean = t.isIntegral() || t.isKind(SemTypeKind.Char)

    private fun checkRange(r: RangeExpr, allowStep: Boolean): SemType {
        val (st, et) = checkOperands(r.start, r.end)
        r.mutates = r.start.mutates || r.end.mutates
        var elem = tc.errorT
        val p = poisoned2(st, et)
        if (p != null) {
            elem = p
        } else if (st !== et || !isRangeElem(st)) {
            error(r.loc, "range bounds must both be Int, UInt, Long, ULong or Char")
            elem = tc.errorT
        } else {
            elem = st
        }
        val stepExpr = r.step
        if (stepExpr != null) {
            val stepWant = if (elem.isKind(SemTypeKind.Char)) tc.intT else if (elem.isIntegral()) elem else null
            val stt = checkExpr(stepExpr, stepWant)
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
        fnState().facts = fl.t
        val tt = checkBody(e.thenBranch, expected, used)
        val thenEnd = fnState().facts
        fnState().facts = fl.f
        val eb = e.elseBranch
        val et = if (eb != null) checkBody(eb, expected, used) else null
        val elseEnd = fnState().facts
        if (tt.isNothing()) fnState().facts = elseEnd
        else if (et != null && et.isNothing()) fnState().facts = thenEnd
        else fnState().facts = checker.intersectFacts(thenEnd, elseEnd)
        e.mutates = e.cond.mutates || e.thenBranch.mutates || (eb != null && eb.mutates)
        if (e.cond.type.isNothing()) return tc.nothingT
        if (!used) return if (et != null && tt.isNothing() && et.isNothing()) tc.nothingT else tc.unitT
        if (et == null) {
            error(e.loc, "'if' must have both main and 'else' branches if used as an expression")
            return tc.errorT
        }
        return unify(tt, et, e.loc, "'if'")
    }

    // The direct subclasses of sealed class `s` for the exhaustiveness check. A
    // generic subclass counts as the instance that `s` fixes its arguments to
    // (`is Fail` on an Outcome<Int> covers Fail<Int>, though no one has made it
    // yet). Null if a generic subclass has a type argument that `s` does not fix:
    // then the check cannot see all of them, and needs an `else`.
    private fun sealedSubsOf(s: ClassSym): ArrayList<ClassSym>? {
        val tpl = s.genericDef ?: return s.sealedSubclasses
        val out = ArrayList<ClassSym>()
        for (c in s.sealedSubclasses) {
            if (c.genericDef == null) out.add(c)
        }
        for (t in tpl.sealedGenericSubs) {
            val binds = HashMap<TypeParamSym, SemType>()
            if (!checker.bindFromSupertypes(t, s, binds)) continue  // not a subclass of this instance
            val args = ArrayList<SemType>()
            for (tp in t.typeParams) {
                val b = binds[tp] ?: return null
                args.add(b)
            }
            out.add(checker.instantiateClass(t.decl, args, t.decl.loc) ?: return null)
        }
        return out
    }

    private fun isSealedCovered(s: ClassSym, covered: HashSet<ClassSym>): Boolean {
        if (covered.contains(s)) return true
        if (s.isSealed) {
            val subs = sealedSubsOf(s) ?: return false
            if (!subs.isEmpty()) {
                for (sub in subs) {
                    if (!isSealedCovered(sub, covered)) return false
                }
                return true
            }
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
            subject = checkExpr(se)
            subjectLocal = localOf(se)
            e.mutates = se.mutates
        }
        var hasElse = false
        var hasTrue = false
        var hasFalse = false
        var coveredNull = false
        val coveredEnums = HashSet<GlobalSym>()
        val coveredSealed = HashSet<ClassSym>()
        var subjectCls: ClassSym? = null
        if (subject != null && subject is ClassType) subjectCls = subject.cls
        val isEnumSub = subjectCls != null && subjectCls.isEnum
        val isSealedSub = subjectCls != null && subjectCls.isSealed
        var result: SemType? = null
        var allNothing = true
        var next = fnState().facts.copy()
        var joined: Facts? = null

        for (i in 0 until e.branches.size()) {
            val br = e.branches[i]
            fnState().facts = next.copy()
            if (br.isElse) {
                if (hasElse) error(br.loc, "'when' can have only one 'else' branch")
                else if (i + 1 != e.branches.size()) error(br.loc, "'else' must be the last branch of 'when'")
                hasElse = true
            }
            var bodyFacts: Facts? = null
            for (c in br.conds) {
                if (c.kind == WhenCondKind.Is || c.kind == WhenCondKind.NotIs) {
                    val tt = checker.resolveTestType(c.typeTarget!!, subject)
                    c.resolvedType = tt
                    val condTrue = fnState().facts.copy()
                    if (subjectLocal != null && !tt.isError() && !tt.nullable) {
                        if (c.kind == WhenCondKind.Is) checker.narrowFact(condTrue, subjectLocal, tt)
                        else checker.narrowFact(fnState().facts, subjectLocal, tt)
                    }
                    if (c.kind == WhenCondKind.Is && isSealedSub && tt.isKind(SemTypeKind.Class) && !tt.nullable) {
                        coveredSealed.add((tt as ClassType).cls)
                    }
                    bodyFacts = if (bodyFacts != null) checker.intersectFacts(bodyFacts, condTrue) else condTrue
                } else if (c.kind != WhenCondKind.Value) {
                    val ce = c.expr!!
                    if (subject == null) {
                        checkExpr(ce)
                        error(br.loc, "'in' conditions require a 'when' subject")
                    } else if (ce !is RangeExpr) {
                        checkExpr(ce)
                        error(startOf(ce), "expected a range after 'in' (for now)")
                    } else {
                        val elem = checkRange(ce, false)
                        if (poisoned2(elem, subject) == null && elem !== subject)
                            error(startOf(ce), "incompatible types: ${subject.name()} subject and " +
                                "${ce.type.name()} condition")
                    }
                    bodyFacts = if (bodyFacts != null) checker.intersectFacts(bodyFacts, fnState().facts.copy()) else fnState().facts.copy()
                    e.mutates = e.mutates || ce.mutates
                } else if (subject != null) {
                    val ce = c.expr!!
                    val t = checkLiteralOperand(ce, subject)
                    val compat = t === subject ||
                        (subject.isKind(SemTypeKind.String) &&
                         (t.isKind(SemTypeKind.String) || (subject.nullable && t.isKind(SemTypeKind.Null)))) ||
                        (subject.isKind(SemTypeKind.Class) && (checker.assignable(t, subject) || checker.assignable(subject, t))) ||
                        (subject.isKind(SemTypeKind.Any) && subject.nullable && t.isKind(SemTypeKind.Null))
                    val anyRefs = subject.isRef() && t.isRef()  // unrelated: unequal
                    if (anyRefs && !t.isKind(SemTypeKind.Null)) {
                        c.equality = checker.equalityOf(tc.nonNull(subject), tc.nonNull(t))
                    }
                    if (poisoned2(t, subject) == null && !compat && !anyRefs)
                        error(startOf(ce), "incompatible types: ${subject.name()} subject and ${t.name()} " +
                            "condition")
                    if (ce is BoolLitExpr && subject.isKind(SemTypeKind.Boolean)) {
                        if (ce.value) hasTrue = true else hasFalse = true
                    }
                    if (ce is NullLitExpr) {
                        coveredNull = true
                        if (subjectLocal != null) checker.narrowNonNull(fnState().facts, subjectLocal)
                    } else if (isEnumSub && ce is MemberExpr) {
                        val eg = ce.enumGlobal
                        if (eg != null && eg.enumOwner === subjectCls && !eg.isEnumEntriesArray) {
                            coveredEnums.add(eg)
                        }
                    }
                    bodyFacts = if (bodyFacts != null) checker.intersectFacts(bodyFacts, fnState().facts.copy()) else fnState().facts.copy()
                    e.mutates = e.mutates || ce.mutates
                } else {
                    val ce = c.expr!!
                    val fl = checkCondFlow(ce)
                    bodyFacts = if (bodyFacts != null) checker.intersectFacts(bodyFacts, fl.t) else fl.t
                    fnState().facts = fl.f
                    e.mutates = e.mutates || ce.mutates
                }
            }
            next = fnState().facts.copy()
            if (bodyFacts != null) fnState().facts = bodyFacts
            val bt = checkBody(br.body, expected, used)
            if (!bt.isNothing()) {
                val jf = joined
                joined = if (jf != null) checker.intersectFacts(jf, fnState().facts) else fnState().facts.copy()
                allNothing = false
            }
            e.mutates = e.mutates || br.body.mutates
            if (used) {
                val r = result
                result = if (r != null) unify(r, bt, br.loc, "'when'") else bt
            }
        }
        popScope()

        val enumExh = isEnumSub && coveredEnums.size() == subjectCls!!.enumEntries.size() && (!subject!!.nullable || coveredNull)
        val sealedExh = isSealedSub && isSealedCovered(subjectCls!!, coveredSealed) && (!subject!!.nullable || coveredNull)
        val exhaustive = hasElse || (hasTrue && hasFalse) || enumExh || sealedExh
        if (!exhaustive) {
            val jf = joined
            joined = if (jf != null) checker.intersectFacts(jf, next) else next
        }
        fnState().facts = joined ?: next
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
                value = checkExpr(s.expr, expected)
                b.mutates = b.mutates || s.expr.mutates
                if (value.isNothing()) terminates = true
                if (value.isKind(SemTypeKind.Range)) value = tc.errorT
                continue
            }
            if (checkStmt(s)) terminates = true
            b.mutates = b.mutates || stmtMutates(s)
        }
        if (newScope) popScope()
        val t = if (terminates) tc.nothingT else value
        b.type = t
        return t
    }

    private fun stmtMutates(s: Stmt): Boolean = when (s) {
        is ExprStmt -> s.expr.mutates
        is VarDeclStmt -> s.init.mutates
        is DestructureStmt -> s.init.mutates
        else -> true
    }

    private fun checkReturn(r: ReturnExpr): SemType {
        val st = fnState()
        if (st.lambda != null) {
            st.hadExplicitReturn = true
            val rv = r.value
            val exp = st.expectedRet
            if (exp != null) {
                if (rv != null) {
                    checkExpr(rv, exp)
                    r.mutates = rv.mutates
                    require(rv, exp)
                } else if (!exp.isUnit() && !exp.isError()) {
                    error(r.loc, "this lambda must return a value of type ${exp.name()}")
                }
            } else if (rv != null) {
                val t = checkExpr(rv, st.inferredRet)
                r.mutates = rv.mutates
                if (!t.isNothing() && !t.isError()) {
                    val ir = st.inferredRet
                    st.inferredRet = if (ir != null) unify(ir, t, r.loc, "'return'") else t
                }
            } else {
                val ir = st.inferredRet
                if (ir == null) st.inferredRet = tc.unitT
                else if (!ir.isUnit() && !ir.isError())
                    error(r.loc, "this lambda must return a value of type ${ir.name()}")
            }
            return tc.nothingT
        }
        val fn = st.fn
        if (fn == null) {
            val rv = r.value
            if (rv != null) checkExpr(rv)
            error(r.loc, "'return' is not allowed in a top-level initializer")
            return tc.nothingT
        }
        if (fn.isCtor) {
            val rv = r.value
            if (rv != null) checkExpr(rv)
            error(r.loc, "'return' is not allowed in a class initializer")
            return tc.nothingT
        }
        val ret = fn.ret
        if (ret == null) {
            val rv = r.value
            if (rv != null) checkExpr(rv)
            error(r.loc, "'return' is not allowed in '${fn.name}' because its return type is inferred from the " +
                "expression body; declare the return type")
            return tc.nothingT
        }
        val rv = r.value
        if (rv != null) {
            checkExpr(rv, ret)
            r.mutates = rv.mutates
            require(rv, ret)
        } else if (!ret.isUnit() && !ret.isError()) {
            error(r.loc, "this function must return a value of type ${ret.name()}")
        }
        return tc.nothingT
    }

    // --- Statements ---

    private fun loopEntryFacts(loop: Stmt): Facts {
        val assigned = HashSet<String>()
        collectAssigned(loop, assigned)
        val out = Facts()
        val f = fnState().facts
        for (i in 0 until f.entries.size()) {
            val e = f.entries[i]
            if (!assigned.contains(e.v.name)) out.entries.add(e)
        }
        return out
    }

    private fun checkStmt(s: Stmt): Boolean = when (s) {
        is ExprStmt -> checkExpr(s.expr, null, false).isNothing()
        is VarDeclStmt -> {
            checkVarDecl(s)
            s.init.type.isNothing()
        }
        is DestructureStmt -> {
            checkDestructure(s)
            s.init.type.isNothing()
        }
        is AssignStmt -> checkAssign(s)
        is WhileStmt -> {
            val entry = loopEntryFacts(s)
            fnState().facts = entry.copy()
            val fl = checkCondFlow(s.cond)
            fnState().facts = fl.t
            fnState().loops.add(LoopInfo())
            checkBody(s.body, null, false)
            val loop = fnState().loops.pop()
            fnState().facts = if (loop.hasBreak) entry else fl.f
            val cond = s.cond
            cond.type.isNothing() || (cond is BoolLitExpr && cond.value && !loop.hasBreak)
        }
        is DoWhileStmt -> {
            val entry = loopEntryFacts(s)
            fnState().facts = entry.copy()
            fnState().loops.add(LoopInfo())
            pushScope()
            val b = s.body
            val bt = if (b is BlockExpr) {
                val r = checkBlock(b, null, false, false)
                b.type = r
                r
            } else {
                checkExpr(b, null, false)
            }
            if (fnState().loops[fnState().loops.size() - 1].hasContinue) fnState().facts = entry.copy()
            val fl = checkCondFlow(s.cond)
            popScope()
            val loop = fnState().loops.pop()
            fnState().facts = if (loop.hasBreak) entry else fl.f
            val cond = s.cond
            val bodyExits = bt.isNothing() && !loop.hasContinue
            !loop.hasBreak && (bodyExits || cond.type.isNothing() || (cond is BoolLitExpr && cond.value))
        }
        is ForStmt -> checkFor(s)
    }

    private fun checkVarDecl(v: VarDeclStmt) {
        val tn = v.typeNode
        val declared = if (tn != null) checker.resolveType(tn) else null
        val t = checkExpr(v.init, declared)
        val varType = if (declared != null) {
            require(v.init, declared)
            declared
        } else {
            inferDeclType(t, v.loc, "the type of", v.name)
        }
        val sym = checker.newVar(v.name, varType, v.isVal, v.loc)
        v.sym = sym
        declareLocal(sym)
        if (!sym.boxed && varType.nullable && !t.nullable && t.isRef()) fnState().facts.set(sym, tc.nonNull(varType))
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
                error(a.loc, "operator '${binOpText(op)}=' cannot be applied to ${vt.name()} and ${t.name()}")
            }
        } else {
            t = checkExpr(a.value, hint)
            if (hint != null) require(a.value, hint)
        }
        val tv = target.v
        if (tv != null) {
            fnState().facts.erase(tv)
            if (!tv.boxed && tv.type.nullable && t.isRef() && !t.nullable) fnState().facts.set(tv, tc.nonNull(tv.type))
        }
        return (vt != null && vt.isNothing()) || t.isNothing()
    }

    private fun checkFor(f: ForStmt): Boolean {
        var elem = tc.errorT
        val iter = f.iterable
        if (iter is RangeExpr) {
            elem = checkRange(iter, true)
        } else if (iter is MemberExpr && iter.name == "indices" && !iter.safe) {
            val rt = checkExpr(iter.receiver)
            iter.mutates = iter.receiver.mutates
            if (rt.isError()) elem = tc.errorT
            else if (rt.isNothing()) elem = tc.nothingT
            else if (rt.nullable) {
                nullableReceiverError(iter.nameLoc, rt)
                elem = tc.errorT
            } else if (!rt.isKind(SemTypeKind.Array)) {
                error(iter.nameLoc, "unresolved reference 'indices' on ${rt.name()}")
                elem = tc.errorT
            } else {
                iter.builtin = Builtin.ArrayIndices
                elem = tc.intT
            }
            iter.type = if (elem.isIntegral()) tc.rangeOf(elem) else elem
        } else {
            val t = checkExpr(iter)
            if (t.isError()) elem = tc.errorT
            else if (t.isNothing()) elem = tc.nothingT
            else if (t is ArrayType && !t.nullable) elem = t.elem
            else if (t.isKind(SemTypeKind.Array)) {
                nullableReceiverError(startOf(iter), t)
                elem = tc.errorT
            } else if (t.isKind(SemTypeKind.String)) {
                error(startOf(iter), "iterating over a String is not supported yet (there is no Char type)")
                elem = tc.errorT
            } else if (t.isKind(SemTypeKind.Class) && !t.nullable) {
                val c = checker.classOf(t)!!
                val sz = checker.findByArity(c, "size", 0)
                val gt = checker.findByArity(c, "get", 1)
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
            val declared = checker.resolveType(vt)
            if (poisoned2(declared, elem) == null && declared !== elem) {
                error(vt.loc, "loop variable type ${declared.name()} does not match ${elem.name()}")
            }
        }
        val entry = loopEntryFacts(f)
        fnState().facts = entry.copy()
        pushScope()
        val sym = checker.newVar(f.varName, elem, true, f.varLoc)
        f.sym = sym
        declareLocal(sym)
        fnState().loops.add(LoopInfo())
        checkBody(f.body, null, false)
        fnState().loops.pop()
        popScope()
        fnState().facts = entry
        return elem.isNothing()
    }
}

fun checkProgram(program: Program, diags: Diagnostics): Boolean =
    Checker(program, diags).run()

private fun intLitText(lit: IntLitExpr): String =
    (if (lit.negative) "-" else "") + stringOf(lit.magnitude.toULong())

private fun instantiationError(isInterface: Boolean, isSealed: Boolean, name: String): String =
    if (isInterface) "interface '$name' cannot be instantiated"
    else "${if (isSealed) "sealed" else "abstract"} class '$name' cannot be instantiated"

private fun typeArgCountError(kind: String, name: String, want: Int, got: Int): String =
    "generic $kind '$name' expects $want type argument${if (want == 1) "" else "s"}, got $got"

// Whether `s` can be used as an IR function name: [A-Za-z_][A-Za-z0-9_.]*.
private fun validIrIdent(s: String): Boolean {
    if (s.isEmpty()) return false
    for (i in 0 until s.length) {
        val c = s.byteAt(i).toInt()
        val start = isAsciiLetter(c) || c == '_'.code
        if (!start && (i == 0 || !(isAsciiDigit(c) || c == '.'.code))) return false
    }
    return true
}

// Index of the last '.' in `s`, or -1.
private fun lastDot(s: String): Int {
    var i = s.length - 1
    while (i >= 0) {
        if (s.byteAt(i).toInt() == '.'.code) return i
        i--
    }
    return -1
}
