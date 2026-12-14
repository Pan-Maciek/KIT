// Semantic analysis, type checking, generic monomorphization, and smart casts.

private val kMaxInstDepth = 64

private fun shownName(fn: FunSym): String = if (fn.name == "__equals") "equals" else fn.name

private fun isBuiltinTypeName(n: String): Boolean = when (n) {
    "Int", "Long", "Double", "Boolean", "Byte", "Char", "Unit", "Nothing", "String",
    "Array", "ImmutableArray", "ReadOnlyArray",
    "Any", "Short", "Float", "UByte", "UShort", "UInt", "ULong" -> true
    else -> false
}

// The array type named `n`, or null.
fun arrayKindOf(n: String): ArrayKind? = when (n) {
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

private type DeclItem = (loc: SourceLoc, cls: ClassDecl?, fn: FunDecl?)

// The hidden class of a tuple shape:
//   class __tuple.x.y<T0, T1>(val x: T0, val y: T1) : Tuple() {
//       operator fun equals(other: ...): Boolean = x == other.x && y == other.y
//       override fun hashCode(): ULong = hashOf(x) * 31uL + hashOf(y)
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
            BinaryExpr(loc, BinaryOp.Mul, h, IntLitExpr(loc, 31L, false, true, true)), of)
    }
    val otherParams = ArrayList<ParamDecl>()
    otherParams.add(ParamDecl("__other", loc, TypeNode(name, loc, typeArgs, false)))
    val equalsFn = FunDecl("__equals", loc, ArrayList<TypeParam>(), otherParams,
        TypeNode("Boolean", loc, ArrayList<TypeNode>(), false), equal, true,
        false, false, false, false, false, false, "")
    equalsFn.isOperator = true
    val hashFn = FunDecl("hashCode", loc, ArrayList<TypeParam>(), ArrayList<ParamDecl>(),
        TypeNode("ULong", loc, ArrayList<TypeNode>(), false), hash, true,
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

// A candidate of an overloaded name: `fn` is the method, function or generic
// definition; `params` its parameter types as seen on `owner` (null: top level).
class Overload(val fn: FunSym, val params: ArrayList<SemType>, val owner: ClassSym?)

class Checker(val prog: Program, val diags: Diagnostics) {
    val topLevel: TopLevelNames = TopLevelNames()
    val packageScope: PackageScope = PackageScope()
    private val tc: TypeContext = prog.types
    private val instances: InstanceTable = InstanceTable()
    var typeEnv: HashMap<String, SemType> = HashMap<String, SemType>()
    private var hierarchyStarted: Boolean = false
    private var layoutStarted: Boolean = false
    private var deferInstanceHierarchy: Boolean = false  // while supertypes are found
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
        // After every declaration: a struct's layout needs those of its fields. Instances of
        // generic structs made later are laid out as they are made.
        layoutStarted = true
        for (c in prog.classes) if (c.isStruct()) layoutStruct(c)
        var ii = 0
        while (ii < instances.classes.size()) {
            if (instances.classes[ii].isStruct()) layoutStruct(instances.classes[ii])
            ii++
        }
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
        if (base is StructType) return base.cls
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
        c.type = if (tpl.isStruct) tc.structType(c) else tc.classType(c)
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
        if (tpl.isStruct && layoutStarted) layoutStruct(c)
        if (hierarchyStarted && !deferInstanceHierarchy) {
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

    // The signature of virtual generic method `fd` on instance `owner`: its
    // own type parameters stay parameters. It is the slot's, never lowered.
    private fun declareGenericSig(fd: FunDecl, owner: ClassSym): FunSym {
        val env = HashMap<String, SemType>()
        val ks = owner.typeEnv.keys()
        for (k in ks) {
            val v = owner.typeEnv[k]
            if (v != null) env[k] = v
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
        val fn = declareFun(fd, owner, "${owner.irBase()}::${fd.name}", true)
        fn.typeEnv = env
        fn.ownTypeParams.addAll(tps)
        fn.ownTypeArgs = targs
        typeEnv = savedEnv
        return fn
    }

    // The methods `c` declares that override checks and slots cover.
    private fun declaredMethods(c: ClassSym): ArrayList<FunSym> {
        val out = ArrayList<FunSym>()
        out.addAll(c.declaredFuns)
        out.addAll(if (c.isInstance()) c.virtualGenerics else c.genericDefs)
        return out
    }

    // `c.methods` and its virtual generic methods.
    private fun slotMethods(c: ClassSym): ArrayList<FunSym> {
        val out = ArrayList<FunSym>()
        out.addAll(c.methods)
        out.addAll(c.virtualGenerics)
        return out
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
        if (t.isUnit() || t.isNothing()) {
            error(tn.loc, "type '${t.name()}?' is not supported")
            return tc.errorT
        }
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
        for (iface in c.allInterfaces) if (iface.genericMethods.containsKey(name)) return iface
        return null
    }

    // Whether a struct converts to `t`, by boxing.
    fun isBoxType(t: SemType): Boolean {
        val b = tc.nonNull(t)
        if (b.isKind(SemTypeKind.Any)) return true
        return b is ClassType && b.cls === prog.valueTypeClass
    }

    // Whether a value of `from` converts to `to` by boxing it: a struct to `Any`
    // or `ValueType`, a primitive to `Any`; `P?` and `Int?` to the nullable ones.
    fun boxes(from: SemType, to: SemType): Boolean {
        if (from.nullable && !to.nullable) return false
        if (from.kind == SemTypeKind.Struct) return isBoxType(to)
        return from.isPrimitiveKind() && tc.nonNull(to).isKind(SemTypeKind.Any)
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
                return tc.nullable(a)
            }
            return if (a.isRef() || a.isPrimitiveKind() || a.kind == SemTypeKind.Struct) tc.nullable(a) else null
        }
        if (a.isParam() && tc.nonNull(a) === tc.nonNull(b)) {
            return if (a.nullable) a else b
        }
        if ((a.isPrimitiveKind() || a.kind == SemTypeKind.Struct) && tc.nonNull(a) === tc.nonNull(b)) {
            return tc.nullable(a)  // `Int` and `Int?`, `P` and `P?`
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
        if (narrowed !== curT && (assignable(narrowed, curT) || (!narrowed.nullable && boxes(narrowed, curT))))
            f.set(v, narrowed)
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

    private fun primitiveNamed(name: String): SemType? = when (name) {
        "Byte" -> tc.byteT
        "UByte" -> tc.ubyteT
        "Short" -> tc.shortT
        "UShort" -> tc.ushortT
        "Int" -> tc.intT
        "UInt" -> tc.uintT
        "Long" -> tc.longT
        "ULong" -> tc.ulongT
        "Char" -> tc.charT
        "Boolean" -> tc.boolT
        "Double" -> tc.doubleT
        else -> null
    }

    // std's `class Int { fun ... }`: the methods of the primitive, as functions
    // taking the value as `this`. The class is in no list of classes: it has no
    // constructor, fields or supertypes, and its box is generated.
    private fun declarePrimitive(decl: ClassDecl, type: SemType) {
        val c = ClassSym(
            prog.allocId(), decl.name, "", decl, null, ArrayList<SemType>(),
            false, false, false, false, false, false, decl.loc.file
        )
        c.type = type
        decl.sym = c
        prog.primitiveClasses[decl.name] = c
        prog.primitiveClassList.add(c)
    }

    private fun declarePrimitiveMethods(c: ClassSym) {
        for (m in c.decl.members) {
            val fn = declareFun(m.method!!, c, "", false)
            c.methods.add(fn)
            c.methodsByName[fn.name] = fn
        }
    }

    // The class holding method `name` of the primitive `t`, if std declares it.
    fun primitiveClassWith(t: SemType, name: String): ClassSym? {
        if (!t.isPrimitiveKind()) return null
        val c = prog.primitiveClasses[t.baseName()]
        return if (c != null && c.methodsByName.containsKey(name)) c else null
    }

    // --- Declaration pass ---

    private fun declareAll() {
        for (decl in prog.file.classes) {
            val stdString = decl.name == "String" && prog.isStdlib(decl.loc.file)
            val stdAny = decl.name == "Any" && prog.isStdlib(decl.loc.file)
            val primitive = if (prog.isStdlib(decl.loc.file)) primitiveNamed(decl.name) else null
            if (primitive != null) {
                declarePrimitive(decl, primitive)
                continue
            }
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
                def.type = if (decl.isStruct) tc.structType(def) else tc.classType(def)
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
            c.type = if (stdString) tc.stringT else if (stdAny) tc.anyT else if (decl.isStruct) tc.structType(c)
                     else tc.classType(c)
            if (stdString) prog.stringClass = c
            if (stdAny) prog.anyClass = c
            if (decl.name == "ValueType" && prog.isStdlib(decl.loc.file)) prog.valueTypeClass = c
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
            if (fd.nativeName.isEmpty() && fd.isExternal) {
                error(fd.loc, "overloaded 'external' functions need '@Native' names")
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
                     else if (owner != null) "${owner.irBase()}::${decl.name}"
                     else prog.irPrefixOfFile(decl.loc.file) + decl.name
        val fn = FunSym(
            prog.allocId(), decl.name, irName, decl, owner,
            false, false, decl.isExternal, decl.isPrivate,
            decl.isOpen || (owner != null && owner.isInterface),
            decl.isAbstract, decl.isOverride, decl.isFinal, decl.loc.file
        )
        if (!decl.nativeName.isEmpty() && !validIrIdent(decl.nativeName))
            error(decl.loc, "invalid @Native symbol name '${decl.nativeName}'")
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

    // The size of a primitive struct field of type `t`, which is also its
    // alignment; 0 if not a primitive.
    private fun fieldSize(t: SemType): Int {
        if (t.nullable) return 0
        return when (t.kind) {
            SemTypeKind.Byte, SemTypeKind.UByte, SemTypeKind.Boolean -> 1
            SemTypeKind.Short, SemTypeKind.UShort -> 2
            SemTypeKind.Int, SemTypeKind.UInt, SemTypeKind.Char -> 4
            SemTypeKind.Long, SemTypeKind.ULong, SemTypeKind.Double -> 8
            else -> 0
        }
    }

    // The bytes a struct field of type `t` takes.
    private fun storedSize(t: SemType): Int = when {
        t is StructType -> if (t.nullable) optStructSize(t.cls) else t.cls.structSize
        t.isValueOptional() -> 2 * fieldSize(tc.nonNull(t))
        isRefField(t) -> 8
        else -> fieldSize(t)
    }

    // A reference a struct field may hold: a class, interface, String, array or
    // function, nullable or not. Not a type parameter, which may be a value.
    private fun isRefField(t: SemType): Boolean = t.isRef() && !t.isParam() && !t.isKind(SemTypeKind.Null)

    // The size of `P?`: the struct, with a presence byte in the first byte no
    // field covers, else after it (the runtime's opt_struct_layout).
    private fun optStructSize(c: ClassSym): Int {
        var free = 0
        var moved = true
        while (moved) {
            moved = false
            for (p in c.props) {
                val at = c.structOffsets[p.index]
                val end = at + storedSize(p.type!!)
                if (at <= free && end > free) {
                    free = end
                    moved = true
                }
            }
        }
        if (free < c.structSize) return c.structSize
        return (c.structSize + c.structAlign) / c.structAlign * c.structAlign
    }

    // C# layout rules: fields in order, each aligned to its size (sequential),
    // or at their `@FieldOffset`s (explicit; they may overlap). The struct's
    // alignment is its widest field's, and its size a multiple of that.
    private fun layoutStruct(c: ClassSym) {
        if (c.layout != CheckState.Pending) return
        c.layout = CheckState.InProgress
        val decl = c.decl
        var end = 0
        var align = 1
        var hasRefs = false
        var zeroValid = true
        for (param in decl.params) {
            val p = c.propsByName[param.name] ?: continue
            val t = p.type!!
            var size = fieldSize(t)
            var fieldAlign = size
            if (t is StructType && !t.nullable) {
                val inner = t.cls
                layoutStruct(inner)
                if (inner.layout == CheckState.InProgress) {
                    error(param.typeNode.loc, "struct '${c.prettyName()}' cannot contain itself")
                } else {
                    size = inner.structSize
                    fieldAlign = inner.structAlign
                    hasRefs = hasRefs || inner.structHasRefs
                    zeroValid = zeroValid && inner.structZeroValid
                }
            } else if (t is StructType) {  // `P?`: absent while zero, so valid whatever it holds
                val inner = t.cls
                layoutStruct(inner)
                if (inner.layout == CheckState.InProgress) {
                    error(param.typeNode.loc, "struct '${c.prettyName()}' cannot contain itself")
                } else {
                    size = optStructSize(inner)
                    fieldAlign = inner.structAlign
                    hasRefs = hasRefs || inner.structHasRefs
                }
            } else if (isRefField(t)) {  // one GC-scanned slot
                size = 8
                fieldAlign = 8
                hasRefs = true
                if (!t.nullable) zeroValid = false
                if (decl.explicitLayout && param.offset % 8 != 0)
                    error(param.typeNode.loc, "reference field '${param.name}' must be at a multiple of 8")
            } else if (t.isParam()) {  // a generic struct's, laid out per instantiation: maybe a reference
                size = 8
                fieldAlign = 8
                hasRefs = true
            } else if (t.isValueOptional()) {  // a presence byte, then the payload at half the size
                val payload = fieldSize(tc.nonNull(t))
                size = 2 * payload
                fieldAlign = payload
            } else if (size == 0 && !t.isError()) {
                error(param.typeNode.loc, "a struct field must have a primitive, reference or struct type, not ${t.name()}")
            }
            if (size == 0) {
                size = 1
                fieldAlign = 1
            }
            if (fieldAlign > align) align = fieldAlign
            val at = if (decl.explicitLayout) param.offset else (end + fieldAlign - 1) / fieldAlign * fieldAlign
            while (c.structOffsets.size() <= p.index) c.structOffsets.add(0)
            c.structOffsets[p.index] = at
            if (at + size > end) end = at + size
        }
        if (decl.params.isEmpty()) error(decl.loc, "a struct needs at least one field")
        if (decl.explicitLayout && hasRefs) checkRefOverlaps(c)
        c.structHasRefs = hasRefs
        c.structZeroValid = zeroValid
        c.structAlign = align
        c.structSize = (end + align - 1) / align * align
        if (c.structSize > 4096) error(decl.loc, "struct '${c.prettyName()}' is larger than 4096 bytes")
        c.layout = CheckState.Done
    }

    // In an explicit layout nothing may overlap a reference, so the GC never
    // reads other bytes as a reference, and no write tears one.
    private fun checkRefOverlaps(c: ClassSym) {
        val ps = c.decl.params
        for (i in 0 until ps.size()) {
            val a = c.propsByName[ps[i].name] ?: continue
            val aAt = c.structOffsets[a.index]
            val aEnd = aAt + storedSize(a.type!!)
            for (k in 0 until ps.size()) {
                if (k == i) continue
                val b = c.propsByName[ps[k].name] ?: continue
                if (!refsInside(a.type!!) && !refsInside(b.type!!)) continue
                val bAt = c.structOffsets[b.index]
                if (k > i && aAt < bAt + storedSize(b.type!!) && bAt < aEnd)
                    error(ps[k].typeNode.loc, "field '${ps[k].name}' overlaps field '${ps[i].name}', and one of them holds a reference")
            }
        }
    }

    private fun refsInside(t: SemType): Boolean = isRefField(t) || (t is StructType && t.cls.structHasRefs)

    private fun checkStructMembers(c: ClassSym) {
        for (m in c.decl.members) {
            if (m.kind != ClassMemberKind.Method) {
                val pd = m.prop
                val loc = if (pd != null) pd.loc else m.initBlock!!.loc
                error(loc, if (pd != null) "a struct's fields are declared in its constructor"
                           else "a struct cannot have 'init' blocks")
                continue
            }
            val md = m.method!!
            // As for classes, custom equality is `operator fun equals(S)` with `hashCode()`.
            val inherited = md.name == "hashCode" || md.name == "toString"
            if (inherited && !md.isOverride)
                error(md.loc, "'${md.name}' overrides 'ValueType.${md.name}' and needs 'override'")
            if (md.isOpen || md.isAbstract || (md.isOverride && !inherited) || md.isFinal ||
                (md.isOperator && md.name != "__equals") || md.isExternal)
                error(md.loc, "a struct method cannot be 'open', 'abstract', 'override', 'final' or 'operator'")
            if (!md.typeParams.isEmpty()) error(md.loc, "struct methods cannot declare type parameters yet")
        }
    }

    private fun declareClassInner(c: ClassSym) {
        val decl = c.decl
        if (c.type.isPrimitiveKind()) {
            declarePrimitiveMethods(c)
            return
        }
        val inst = c.isInstance()
        if (decl.isStruct) checkStructMembers(c)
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
            if (decl.isStruct && (m.kind != ClassMemberKind.Method || !m.method!!.typeParams.isEmpty())) continue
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
                    val virtual = c.isInterface || md.isOpen || md.isAbstract || md.isOverride
                    if (md.name == "init") error(md.loc, "a method cannot be named 'init' in kit (the name is used by the constructor)")
                    if (!c.genericMethods.containsKey(md.name)) c.genericMethods[md.name] = md
                    if (!inst) {
                        val def = declareGenericDef(md, c)
                        if (declaredSigs.add("${md.name}(${sigKey(paramTypes(def), def.ownTypeParams)}")) {
                            c.genericDefs.add(def)
                            if (virtual) c.virtualGenerics.add(def)
                        } else duplicateMethod(md, c)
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
        if (decl.isStruct) addValueTypeMethods(c)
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

    // The methods a struct inherits from ValueType and does not declare.
    // `equals` here is the typed one: `a == b` and generic code use it too.
    private fun addValueTypeMethods(c: ClassSym) {
        addValueTypeMethod(c, "equals", tc.boolT, c.type)
        addValueTypeMethod(c, "hashCode", tc.ulongT, null)
        addValueTypeMethod(c, "toString", tc.stringT, null)
    }

    private fun addValueTypeMethod(c: ClassSym, name: String, ret: SemType, param: SemType?) {
        if (c.methodsByName.containsKey(name)) return
        val loc = c.decl.loc
        val fn = FunSym(
            prog.allocId(), name, "${c.irBase()}::$name", null, c,
            false, false, false, false, false, false, true, false, c.fileId
        )
        fn.synthetic = true
        fn.isInstance = c.isInstance()  // its definition is the generic struct's (FunSym.definition)
        fn.ret = ret
        fn.thisVar = newVar("this", c.type, true, loc)
        if (param != null) fn.params.add(newVar("other", param, true, loc))
        fn.state = CheckState.Done
        c.methods.add(fn)
        c.methodsByName[name] = fn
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
        val own = subFn.ownTypeParams
        val theirs = baseFn.ownTypeParams
        if (own.size() != theirs.size()) {
            error(subFn.decl!!.loc, "'${subFn.name}' overrides '$baseName.${baseFn.name}' with a different " +
                "number of type parameters")
            return
        }
        for (i in 0 until own.size()) {
            val a = own[i].bound
            val b = theirs[i].bound
            val same = if (a == null || b == null) a == null && b == null else sameTypeUnder(a, own, b, theirs)
            if (!same) {
                error(subFn.decl!!.loc, "type parameter '${own[i].name}' of '${subFn.name}' needs the bound of " +
                    "'${theirs[i].name}' in '$baseName.${baseFn.name}'")
            }
        }
        for (i in 0 until subFn.params.size()) {
            if (!sameTypeUnder(subFn.params[i].type, own, baseFn.params[i].type, theirs)) {
                error(subFn.params[i].loc, "parameter type mismatch in override '${shownName(subFn)}'")
            }
        }
        val sr = subFn.ret
        val br = baseFn.ret
        if (sr == null && br != null) {
            subFn.ret = subst(br, theirs, subFn.ownTypeArgs, subFn.decl!!.loc)
        } else if (sr != null && br != null && !sameTypeUnder(sr, own, br, theirs)) {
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
        if (plain != null && !plain.synthetic && c !== prog.anyClass) {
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
        if (base == null && (h == null || h.synthetic || !h.params.isEmpty() || h.isPrivate || hr == null ||
            hr !== tc.ulongT)) {
            error(d.loc, "'${c.prettyName()}' declares 'operator fun equals' and needs 'fun hashCode(): ULong'")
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
        if (top != null && !c.isInterface && !c.isStruct() && c !== top && c.parent == null) c.parent = top
        if (c.parent != null && c.parent === prog.valueTypeClass && !prog.isStdlib(c.fileId)) {
            error(c.decl.loc, "only structs derive from 'ValueType'")
            c.parent = top
        }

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

        orderInterfaces(c.allInterfaces)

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

        for (fn in declaredMethods(c)) {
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

            var parentM = overriddenInParents(c, fn)
            // A struct's parent is ValueType: `hashCode` and `toString` override Any's.
            val top = prog.anyClass
            if (c.isStruct() && top != null && (fn.name == "hashCode" || fn.name == "toString"))
                parentM = declaredSame(top, fn)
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
            if (fn.isOverride && !overridesSomething) {
                var finalGeneric = false
                var p = c.parent
                while (p != null) {
                    if (p.genericMethods.containsKey(fn.name)) finalGeneric = true
                    p = p.parent
                }
                error(md.loc, if (finalGeneric) "cannot override final method '${fn.name}', or its type parameters " +
                    "or parameters differ" else "'${fn.name}' overrides nothing")
            }
            if (c.isStruct()) continue  // no virtual calls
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
        checkInheritedDefaults(c)

        if (!c.isInterface && !c.isAbstract && !c.isSealed) {
            // An instance may lack its own generic methods (declareSupertypeGenerics); its definition is checked.
            for (vs in c.vtable) {
                if (c.isInstance() && !vs.decl.ownTypeParams.isEmpty()) continue
                if (vs.impl.isAbstract) {
                    error(c.decl.loc, "class '${c.prettyName()}' does not implement abstract method '${vs.decl.name}'")
                }
            }
            for (iface in c.allInterfaces) {
                for (ivs in iface.vtable) {
                    if (c.isInstance() && !ivs.decl.ownTypeParams.isEmpty()) continue
                    val imp = findImplementation(c, ivs.decl)
                    if (imp == null || imp.isAbstract) {
                        error(c.decl.loc, "class '${c.prettyName()}' does not implement " +
                            "'${iface.prettyName()}.${ivs.decl.name}'")
                    }
                }
            }
        }
    }

    // Declares the virtual generic methods of the instances that declared
    // classes derive from. Only those need slots for them: a call on another
    // instance goes by its definition's. Declaring them for every instance
    // would not end (`map` on `List<T>` returns a `List<R>`, which has a `map`).
    private fun declareSupertypeGenerics() {
        val found = ArrayList<ClassSym>()
        val seen = HashSet<ClassSym>()
        for (c in prog.classes) findInstanceSupertypes(c, found, seen)
        for (s in found) {
            val savedEnv = typeEnv
            val savedSuppress = suppress
            typeEnv = s.typeEnv
            suppress = 1
            for (m in s.decl.members) {
                if (m.kind != ClassMemberKind.Method) continue
                val md = m.method!!
                if (!md.typeParams.isEmpty() && (s.isInterface || md.isOpen || md.isAbstract || md.isOverride))
                    s.virtualGenerics.add(declareGenericSig(md, s))
            }
            typeEnv = savedEnv
            suppress = savedSuppress
        }
    }

    private fun findInstanceSupertypes(c: ClassSym, found: ArrayList<ClassSym>, seen: HashSet<ClassSym>) {
        resolveSupertypesFor(c)
        val supers = ArrayList<ClassSym>()
        val par = c.parent
        if (par != null) supers.add(par)
        supers.addAll(c.interfaces)
        for (s in supers) {
            if (!seen.add(s)) continue
            if (s.isInstance()) found.add(s)
            findInstanceSupertypes(s, found, seen)
        }
    }

    private fun resolveHierarchy() {
        deferInstanceHierarchy = true
        var i = 0
        while (i < prog.classes.size()) {
            resolveSupertypesFor(prog.classes[i])
            i++
        }
        declareSupertypeGenerics()
        deferInstanceHierarchy = false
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
                if (vs.decl !== vs.impl && dr != null && ir != null && !dr.isError() && !ir.isError() &&
                    !sameTypeUnder(ir, vs.impl.ownTypeParams, dr, vs.decl.ownTypeParams)) {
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
                        if (dr != null && ir != null && !dr.isError() && !ir.isError() &&
                            !sameTypeUnder(ir, imp.ownTypeParams, dr, ivs.decl.ownTypeParams)) {
                            error(imp.decl!!.loc, "return type of '${imp.name}' is ${ir.name()}, expected " +
                                "${dr.name()}")
                        }
                    }
                }
            }
        }
    }

    // --- Overloading (docs/language/overloading.md) ---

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
            appendClassSig(sb, t.cls)
            if (!t.cls.typeArgs.isEmpty()) appendSigArgs(sb, t.cls.typeArgs, own)
        } else if (t is StructType) {
            appendClassSig(sb, t.cls)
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

    // Encodes a class's module (for named modules or packaged std classes) and
    // package-qualified name using only IR identifier characters [A-Za-z0-9_.].
    private fun appendClassSig(sb: StringBuilder, c: ClassSym) {
        if (c.decl.tuple == null) {
            val m = prog.moduleOf(c.fileId)
            val pkg = if (c.fileId >= 0 && c.fileId < prog.files.size()) prog.files[c.fileId].pkg else ""
            if (!c.irPrefix.isEmpty() && (m != 0 || !pkg.isEmpty()) && m >= 0 && m < prog.moduleNames.size()) {
                val modName = prog.moduleNames[m]
                for (i in 0 until modName.length) {
                    val ch = modName.byteAt(i).toInt()
                    if (ch == '_'.code) sb.append("__")
                    else if (ch == '-'.code) sb.append("_d")
                    else if (ch == '.'.code) sb.append("_p")
                    else sb.appendByte(ch.toUByte())
                }
                sb.append("..")
            }
        }
        sb.append(c.decl.name)  // an instance's `name` includes its arguments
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
            for (m in slotMethods(p)) {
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

    // Puts every interface before those it extends, so that a lookup by name meets the most derived one first.
    private fun orderInterfaces(ifaces: ArrayList<ClassSym>) {
        val pending = ArrayList<ClassSym>()
        pending.addAll(ifaces)
        for (k in 0 until ifaces.size()) {
            var next = 0
            for (i in 0 until pending.size()) {
                var extended = false
                for (other in pending) if (other.allInterfaces.contains(pending[i])) extended = true
                if (!extended) {
                    next = i
                    break
                }
            }
            ifaces.set(k, pending[next])
            pending.removeAt(next)
        }
    }

    // A class or interface that inherits different default methods from unrelated interfaces has to say which one it
    // means by overriding the method.
    private fun checkInheritedDefaults(c: ClassSym) {
        val def = c.genericDef
        if (def != null && c !== def) return  // reported for the declaration
        val seen = HashSet<String>()
        val any = prog.anyClass
        for (iface in c.allInterfaces) {
            for (ivs in iface.vtable) {
                if (ivs.name == "__equals" || (any != null && declaredSame(any, ivs.decl) != null)) continue
                var declared = false
                var cur: ClassSym? = c
                while (cur != null && cur !== any) {
                    if (declaredSame(cur, ivs.decl) != null) declared = true
                    cur = cur.parent
                }
                if (declared) continue
                val defaults = inheritedDefaults(c, ivs.decl)
                if (defaults.size() < 2 || !seen.add(sigKey(paramTypes(ivs.decl), ivs.decl.ownTypeParams) + ivs.decl.name)) {
                    continue
                }
                val from = StringBuilder()
                for (m in defaults) {
                    if (from.length > 0) from.append(", ")
                    from.append("'${m.owner!!.prettyName()}'")
                }
                val kind = if (c.isInterface) "interface" else "class"
                error(c.decl.loc, "$kind '${c.prettyName()}' inherits more than one implementation of " +
                    "'${ivs.decl.name}' (from ${from.toString()}); override it")
            }
        }
    }

    // The method of `c` (own, inherited or default) implementing `like`.
    private fun findImplementation(c: ClassSym, like: FunSym): FunSym? {
        var cur: ClassSym? = c
        while (cur != null) {
            val m = declaredSame(cur, like)
            if (m != null) return m
            cur = cur.parent
        }
        val defaults = inheritedDefaults(c, like)
        if (!defaults.isEmpty()) return defaults[0]
        for (iface in c.allInterfaces) {
            val m = declaredSame(iface, like)
            if (m != null) return m
        }
        return null
    }

    // Sets the slot and IR names of `c`'s own methods; supertypes are named.
    private fun nameMethods(c: ClassSym) {
        val def = c.genericDef
        if (def != null && c !== def) {
            resolveHierarchyOne(def)
            for (fn in declaredMethods(c)) {
                val d = fn.decl!!.sym!!
                fn.slotName = d.slotName
                fn.irName = d.irName
            }
            return
        }
        val all = declaredMethods(c)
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
                for (m in slotMethods(iface)) if (m.name == fn.name && (c.isInterface || !sameParams(m, fn)))
                    inherited = true
            }
            var own = 0
            for (other in all) if (other.name == fn.name) own++
            val mangled = "${fn.name}\$${sigKey(paramTypes(fn), fn.ownTypeParams)}"
            if (base != null && (fn.ownTypeParams.isEmpty() || fn.isGenericVirtual())) {
                fn.slotName = base.slotName
            } else if (own > 1 || inherited) {
                fn.slotName = mangled
                // A new overload gets a new slot, even if the key, which numbers each class's own type parameters,
                // equals that of an inherited one (`Mid<U>.put(U)` under `Box<T>.put(T)`).
                if (c.vtableByName.containsKey(mangled)) fn.slotName = "${mangled}@${c.irBase()}"
            }
            // IR declarations share their source name; references select the
            // declaration by its open signature (structured linking L1).
            // `slotName` remains an internal key until linker-assigned slots (L3).
            fn.irName = "${c.irBase()}::${fn.name}"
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

fun checkProgram(program: Program, diags: Diagnostics): Boolean =
    Checker(program, diags).run()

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
