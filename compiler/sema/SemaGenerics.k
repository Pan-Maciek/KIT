import kit.collection.*
import kit.core.*

private val kMaxInstDepth = 64

// Generics: definitions, instances of classes and functions, and substitution
// of type arguments.

class Instantiation(val checker: Checker, private val instances: InstanceTable) {
    private val prog: Program = checker.prog
    private val tc: TypeContext = checker.prog.types
    // What an instance made now still needs: set as Checker's passes go.
    private var hierarchyStarted: Boolean = false
    private var layoutStarted: Boolean = false
    private var deferInstanceHierarchy: Boolean = false  // while supertypes are found

    // Instances made from now on are laid out as they are made.
    fun startLayout() {
        layoutStarted = true
    }

    // Instances made from now on have their hierarchy resolved as they are made.
    fun startHierarchy() {
        hierarchyStarted = true
    }

    fun deferHierarchy(on: Boolean) {
        deferInstanceHierarchy = on
    }

    internal fun displayName(base: String, args: ArrayList<SemType>): String {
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

    internal fun displayName(decl: ClassDecl, args: ArrayList<SemType>): String {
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

    internal fun validateTypeParams(tps: ArrayList<TypeParam>) {
        val seen = HashSet<String>()
        for (tp in tps) {
            if (tp.name in seen) checker.error(tp.loc, "duplicate type parameter '${tp.name}'")
            else seen.add(tp.name)
            if (isBuiltinTypeName(tp.name)) checker.error(tp.loc,
                "'${tp.name}' cannot be used as a type parameter name")
        }
    }

    fun checkTypeArgValid(t: SemType, loc: SourceLoc): Boolean {
        if (t.isError()) return false
        if (t.isUnit() || t.isNothing()) {
            checker.error(loc, "type '${t.name()}' cannot be used as a type argument")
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
            instances.nestsTooDeeply(checker.diags, useLoc, tpl.name)
            return null
        }

        val shown = displayName(tpl, args)
        val c = ClassSym(
            prog.allocId(), shown, shown, tpl, tpl, args,
            tpl.isPrivate, tpl.isTrait, tpl.isSealed, tpl.isEnum, tpl.loc.fileId
        )
        c.genericDef = def
        c.irPrefix = def.irPrefix
        c.irBaseName = def.irBaseName
        c.type = if (tpl.isStruct) tc.structType(c) else tc.classType(c)
        for (i in 0 until tpl.typeParams.size()) {
            c.typeEnv[tpl.typeParams[i].name] = args[i]
        }
        instances.classes.add(c)
        instances.classCache[key] = c

        // TODO: save/restore typeEnv, suppress and instances.depth through a CheckContext-style enter/leave
        // (see CheckContext in SemaContext.k); left as is because it only nudges suppress and has no body state.
        val savedEnv = checker.typeEnv
        checker.typeEnv = c.typeEnv
        instances.depth++

        for (i in 0 until tpl.typeParams.size()) {
            val bnd = tpl.typeParams[i].bound
            if (bnd != null) {
                val saved = checker.suppress
                checker.suppress++
                val bt = checker.resolveType(bnd)
                checker.suppress = saved
                if (!bt.isError() && !checker.assignable(args[i], bt)) {
                    checker.error(useLoc, "type argument ${args[i].name()} does not satisfy upper bound ${bt.name()}")
                }
            }
        }

        checker.decls.declareClass(c)
        if (tpl.isStruct && layoutStarted) checker.layout.layoutStruct(c)
        if (hierarchyStarted && !deferInstanceHierarchy) {
            checker.inheritance.resolveSupertypesFor(c)
            checker.inheritance.resolveHierarchyOne(c)
        }

        instances.depth--
        checker.typeEnv = savedEnv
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
            instances.nestsTooDeeply(checker.diags, useLoc, tpl.name)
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

        // TODO: as in instantiateClass, move this typeEnv/suppress/depth save-restore onto CheckContext.
        val savedEnv = checker.typeEnv
        checker.typeEnv = env
        instances.depth++

        for (i in 0 until tpl.typeParams.size()) {
            val bnd = tpl.typeParams[i].bound
            if (bnd != null) {
                val saved = checker.suppress
                checker.suppress++
                val bt = checker.resolveType(bnd)
                checker.suppress = saved
                if (!bt.isError() && !checker.assignable(args[i], bt)) {
                    checker.error(useLoc, "type argument ${args[i].name()} does not satisfy upper bound ${bt.name()}")
                }
            }
        }

        val saved = checker.suppress
        checker.suppress++
        val fn = checker.decls.declareFun(tpl, owner, def.irName, true)
        checker.suppress = saved
        fn.typeEnv = env
        fn.ownTypeArgs = args
        fn.defFun = def
        instances.funCache[key] = fn

        instances.depth--
        checker.typeEnv = savedEnv
        return fn
    }

    // The symbols of the type parameters `decls` of a definition, their types
    // (in `targs`), and those names in `env`.
    internal fun newTypeParams(
        decls: ArrayList<TypeParam>, tps: ArrayList<TypeParamSym>, targs: ArrayList<SemType>,
        env: HashMap<String, SemType>
    ) {
        var types = 0  // the parameters before that are not error parameters
        for (tp in decls) {
            val sym = TypeParamSym(prog.allocId(), tp.name, types, tp.loc, tp.bound)
            tps.add(sym)
            var pt = tc.errorT
            if (tp.isError) {
                sym.isError = true
                sym.emptyDefault = tp.emptyDefault
                val own = ArrayList<TypeParamSym>()
                own.add(sym)
                pt = tc.erasedUnion(prog.errorClass!!, ArrayList<ClassSym>(), own)
            } else {
                types++
                pt = tc.paramType(sym)
            }
            targs.add(pt)
            env[tp.name] = pt
        }
    }

    // Whether `t`, given for type parameter `tp`, is what it needs: an error type
    // for an error parameter.
    fun checkErrorArg(tp: TypeParam, t: SemType, loc: SourceLoc): Boolean {
        if (!tp.isError || t.isError() || (isErrorType(t) && !t.nullable)) return true
        checker.error(loc, "the type argument for error parameter '${tp.name}' must be an error type, " +
            "found '${t.name()}'")
        return false
    }

    // Type argument `t` for `tp`: an error parameter's takes its erased form.
    fun typeArg(tp: TypeParam, t: SemType): SemType =
        if (tp.isError && !t.isError()) tc.asErrorArg(prog.errorClass!!, t) else t

    // What an error parameter with a default stands for when nothing gives it.
    fun emptyErrorArg(): SemType = tc.emptyErrorSet(prog.errorClass!!)

    // Declares the definition of generic function / method `fd` (its own
    // type parameters as Param types).
    internal fun declareGenericDef(fd: FunDecl, owner: ClassSym?): FunSym {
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
        newTypeParams(fd.typeParams, tps, targs, env)
        val savedEnv = checker.typeEnv
        checker.typeEnv = env
        resolveBounds(tps)
        val fn = checker.decls.declareFun(fd, owner, "", false)
        fn.typeEnv = env
        fn.ownTypeParams.addAll(tps)
        fn.ownTypeArgs = targs
        instances.funCache[(fd, owner, targs)] = fn
        checker.typeEnv = savedEnv
        return fn
    }

    // The signature of virtual generic method `fd` on instance `owner`: its
    // own type parameters stay parameters. It is the slot's, never lowered.
    internal fun declareGenericSig(fd: FunDecl, owner: ClassSym): FunSym {
        val env = HashMap<String, SemType>()
        val ks = owner.typeEnv.keys()
        for (k in ks) {
            val v = owner.typeEnv[k]
            if (v != null) env[k] = v
        }
        val tps = ArrayList<TypeParamSym>()
        val targs = ArrayList<SemType>()
        newTypeParams(fd.typeParams, tps, targs, env)
        val savedEnv = checker.typeEnv
        checker.typeEnv = env
        resolveBounds(tps)
        val fn = checker.decls.declareFun(fd, owner, "${owner.irBase()}::${fd.name}", true)
        fn.typeEnv = env
        fn.ownTypeParams.addAll(tps)
        fn.ownTypeArgs = targs
        checker.typeEnv = savedEnv
        return fn
    }

    // Bounds of type parameters (under the current typeEnv, which has them).
    // Only class and interface bounds make a parameter a known reference.
    internal fun resolveBounds(tps: ArrayList<TypeParamSym>) {
        for (tp in tps) {
            val bn = tp.boundNode ?: continue
            val bt = checker.resolveType(bn)
            if (bt.isKind(SemTypeKind.Any)) checker.error(bn.loc, "'Any' is not supported as a bound yet")
            if (bt.isKind(SemTypeKind.Class) && !bt.nullable) tp.bound = bt
        }
    }

    // `t` with the type parameters `ps` replaced by `args`.
    internal fun subst(t: SemType, ps: ArrayList<TypeParamSym>, args: ArrayList<SemType>, loc: SourceLoc): SemType {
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
                if (t.errors != null) return tc.substErrors(t, ps, args)
                val c = t.cls
                if (c.genericDef == null) return t
                val nargs = ArrayList<SemType>()
                for (a in c.typeArgs) nargs.add(subst(a, ps, args, loc))
                if (nargs == c.typeArgs) return t
                val saved = checker.suppress
                checker.suppress++
                val inst = instantiateClass(c.genericTemplate!!, nargs, loc)
                checker.suppress = saved
                if (inst == null) return tc.errorT
                val r = inst.type
                return if (t.nullable) tc.nullable(r) else r
            }
            is FuncType -> {
                val nps = ArrayList<SemType>()
                for (p in t.params) nps.add(subst(p, ps, args, loc))
                val nr = subst(t.ret, ps, args, loc)
                val e = t.errors
                val ne = if (e == null) null else subst(e, ps, args, loc)
                if (nps == t.params && nr === t.ret && ne === e) return t
                val f = tc.funcType(nps, nr, ne)
                return if (t.nullable) tc.nullable(f) else f
            }
            is StructType -> {
                val c = t.cls
                if (c.genericDef == null) return t
                val nargs = ArrayList<SemType>()
                for (a in c.typeArgs) nargs.add(subst(a, ps, args, loc))
                if (nargs == c.typeArgs) return t
                val saved = checker.suppress
                checker.suppress++
                val inst = instantiateClass(c.genericTemplate!!, nargs, loc)
                checker.suppress = saved
                if (inst == null) return tc.errorT
                val r = inst.type
                return if (t.nullable) tc.nullable(r) else r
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
}
