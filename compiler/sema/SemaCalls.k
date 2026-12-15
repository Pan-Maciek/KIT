// Calls by name and of function values, and the checking of their arguments.

class CallChecker(val body: BodyChecker) {
    private val checker: Checker = body.checker
    private val prog: Program = body.checker.prog
    private val tc: TypeContext = body.checker.prog.types
    private val scopes: BodyScopes = body.scopes

    internal fun checkArgsList(
        callLoc: SourceLoc, args: ArrayList<Expr>, params: ArrayList<VarSym>,
        name: String, ret: SemType
    ): SemType {
        var bad = false
        for (i in 0 until args.size()) {
            val a = args[i]
            val want = if (i < params.size()) params[i].type else null
            body.checkExpr(a, want)
            if (want != null && !body.require(a, want)) bad = true
            if (a.type.isUnit()) {
                checker.error(startOf(a), "a Unit value cannot be passed as an argument")
                bad = true
            }
        }
        if (args.size() > params.size()) {
            checker.error(startOf(args[params.size()]),
                "too many arguments for '$name': expected ${params.size()}, got " +
                "${args.size()}")
            bad = true
        } else if (args.size() < params.size()) {
            checker.error(callLoc, "no value passed for parameter '${params[args.size()].name}' of '$name' (expected " +
                "${params.size()} argument${if (params.size() == 1) "" else "s"}, got ${args.size()})")
            bad = true
        }
        if (bad) return tc.errorT
        for (a in args) if (a.type.isError()) return tc.errorT
        for (a in args) if (a.type.isNothing()) return tc.nothingT
        return ret
    }

    internal fun checkCheckedArgs(
        callLoc: SourceLoc, args: ArrayList<Expr>, params: ArrayList<VarSym>,
        name: String, ret: SemType
    ): SemType {
        var bad = false
        for (i in 0 until args.size()) {
            val a = args[i]
            val want = if (i < params.size()) params[i].type else null
            if (want != null && !body.require(a, want)) bad = true
            if (a.type.isUnit()) {
                checker.error(startOf(a), "a Unit value cannot be passed as an argument")
                bad = true
            }
        }
        if (args.size() > params.size()) {
            checker.error(startOf(args[params.size()]),
                "too many arguments for '$name': expected ${params.size()}, got " +
                "${args.size()}")
            bad = true
        } else if (args.size() < params.size()) {
            checker.error(callLoc, "no value passed for parameter '${params[args.size()].name}' of '$name' (expected " +
                "${params.size()} argument${if (params.size() == 1) "" else "s"}, got ${args.size()})")
            bad = true
        }
        if (bad) return tc.errorT
        for (a in args) if (a.type.isError()) return tc.errorT
        for (a in args) if (a.type.isNothing()) return tc.nothingT
        return ret
    }

    internal fun checkFuncCallArgs(
        callLoc: SourceLoc, args: ArrayList<Expr>, fnType: SemType, name: String
    ): SemType {
        val ft = fnType as FuncType
        val ps = ft.params
        var bad = false
        for (i in 0 until args.size()) {
            val a = args[i]
            val want = if (i < ps.size()) ps[i] else null
            body.checkExpr(a, want)
            if (want != null && !body.require(a, want)) bad = true
            if (a.type.isUnit()) {
                checker.error(startOf(a), "a Unit value cannot be passed as an argument")
                bad = true
            }
        }
        if (args.size() > ps.size()) {
            checker.error(startOf(args[ps.size()]), "too many arguments for '$name': expected ${ps.size()}, got " +
                "${args.size()}")
            bad = true
        } else if (args.size() < ps.size()) {
            checker.error(callLoc,
                "no value passed for argument #${args.size() + 1} of '$name' (expected ${ps.size()} " +
                "argument${if (ps.size() == 1) "" else "s"}, got ${args.size()})")
            bad = true
        }
        if (bad) return tc.errorT
        for (a in args) if (a.type.isError()) return tc.errorT
        for (a in args) if (a.type.isNothing()) return tc.nothingT
        return ft.ret
    }

    internal fun checkInvoke(inv: InvokeExpr): SemType {
        val tt = body.checkExpr(inv.target)
        inv.mutates = true
        if (tt.isError()) {
            for (a in inv.args) body.checkExpr(a)
            return tc.errorT
        }
        if (tt.isNothing()) {
            for (a in inv.args) body.checkExpr(a)
            return tc.nothingT
        }
        val base = tc.nonNull(tt)
        if (!base.isKind(SemTypeKind.Func)) {
            for (a in inv.args) body.checkExpr(a)
            checker.error(inv.loc, "cannot invoke value of type ${tt.name()}")
            return tc.errorT
        }
        if (tt.nullable) {
            for (a in inv.args) body.checkExpr(a)
            checker.error(inv.loc,
                "cannot directly invoke nullable function type ${tt.name()}; use '?.invoke(...)' or " +
                "'!!'")
            return tc.errorT
        }
        return checkFuncCallArgs(inv.loc, inv.args, base, "closure")
    }

    private fun finishGenericCall(c: CallExpr, fn: FunSym?, argsChecked: Boolean): SemType {
        if (fn == null) return tc.errorT
        c.fn = fn
        val res = if (argsChecked) checkCheckedArgs(c.loc, c.args, fn.params, fn.name, tc.unitT)
                  else checkArgsList(c.loc, c.args, fn.params, fn.name, tc.unitT)
        for (a in c.args) if (a.mutates) c.mutates = true
        val ret = if (fn.isCtor) fn.ret!! else body.ensureReturnType(fn, c.loc)
        if (res.isError() || res.isNothing()) return res
        return ret
    }

    internal fun checkCall(c: CallExpr, expected: SemType?): SemType {
        val locV = scopes.peekLocal(c.callee)
        if (locV != null) {
            val vt = scopes.fnState().facts.find(locV) ?: locV.type
            if (tc.nonNull(vt).isKind(SemTypeKind.Func)) {
                scopes.lookupLocal(c.callee)
                c.mutates = true
                if (!c.typeArgs.isEmpty()) {
                    for (a in c.args) body.checkExpr(a)
                    checker.error(c.loc, "'${c.callee}' does not take type arguments")
                    return tc.errorT
                }
                if (vt.nullable) {
                    for (a in c.args) body.checkExpr(a)
                    checker.error(c.loc, "cannot directly invoke nullable function type ${vt.name()}; use " +
                        "'?.invoke(...)' or '!!'")
                    return tc.errorT
                }
                c.closureVar = locV
                c.closureType = vt
                return checkFuncCallArgs(c.loc, c.args, vt, c.callee)
            }
        }
        val cls = scopes.curClass()
        var fn: FunSym? = null
        if (cls != null) {
            val ms = checker.methodsNamed(cls, c.callee)
            if (ms.size() > 1) {
                val r = body.genericCall.chooseOverload(body, c.callee, c.loc, c.typeArgs, c.args, ms,
                    expected) ?: return tc.errorT
                body.names.checkMemberAccess(r.fn.owner!!, r.fn.isPrivate, r.fn.name, c.loc)
                c.implicitThis = true
                scopes.captureThis()
                return finishGenericCall(c, r.fn, r.argsChecked)
            }
            val gmOwner = checker.findGenericMethodOwner(cls, c.callee)
            if (gmOwner != null) {
                val tpl = gmOwner.genericMethods[c.callee]!!
                body.names.checkMemberAccess(gmOwner, tpl.isPrivate, tpl.name, c.loc)
                val pnodes = ArrayList<TypeNode>()
                for (p in tpl.params) pnodes.add(p.typeNode)
                val tr = body.genericCall.resolveOrInferTypeArgs(body, tpl.name, c.loc, tpl.typeParams, pnodes,
                    tpl.retType, null, c.typeArgs, c.args, expected, gmOwner.typeEnv, null)
                val targs = tr.args ?: return tc.errorT
                c.implicitThis = true
                scopes.captureThis()
                return finishGenericCall(c, checker.instantiateFun(tpl, gmOwner, targs, c.loc), tr.argsChecked)
            }
            val m = checker.findMethod(cls, c.callee)
            if (m != null) {
                fn = m
                c.implicitThis = true
                scopes.captureThis()
            } else {
                val prop = checker.findProp(cls, c.callee)
                if (prop != null) {
                    val pt = body.ensureType(prop, c.loc)
                    if (tc.nonNull(pt).isKind(SemTypeKind.Func)) {
                        body.names.checkMemberAccess(prop.owner, prop.isPrivate, prop.name, c.loc)
                        body.names.checkInitialized(prop, c.loc)
                        scopes.captureThis()
                        c.mutates = true
                        if (!c.typeArgs.isEmpty()) {
                            for (a in c.args) body.checkExpr(a)
                            checker.error(c.loc, "'${c.callee}' does not take type arguments")
                            return tc.errorT
                        }
                        if (pt.nullable) {
                            for (a in c.args) body.checkExpr(a)
                            checker.error(c.loc, "cannot directly invoke nullable function type ${pt.name()}; use " +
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
                val r = body.genericCall.chooseOverload(body, c.callee, c.loc, c.typeArgs, c.args, cands,
                    expected) ?: return tc.errorT
                checker.checkTopAccess(r.fn.fileId, r.fn.isPrivate, r.fn.name, c.loc)
                return finishGenericCall(c, r.fn, r.argsChecked)
            }
            val gfn = checker.topLevel.genericFuns[checker.topKey(c.callee, c.loc)]
            if (gfn != null) {
                checker.checkTopAccess(gfn.loc.file, gfn.isPrivate, gfn.name, c.loc)
                val pnodes = ArrayList<TypeNode>()
                for (p in gfn.params) pnodes.add(p.typeNode)
                val tr = body.genericCall.resolveOrInferTypeArgs(body, gfn.name, c.loc, gfn.typeParams, pnodes,
                    gfn.retType, null, c.typeArgs, c.args, expected, null, null)
                val targs = tr.args ?: return tc.errorT
                return finishGenericCall(c, checker.instantiateFun(gfn, null, targs, c.loc), tr.argsChecked)
            }
            val gcls = checker.topLevel.genericClasses[checker.topKey(c.callee, c.loc)]
            if (gcls != null) {
                checker.checkTopAccess(gcls.loc.file, gcls.isPrivate, gcls.name, c.loc)
                if (gcls.isInterface || gcls.isAbstract || gcls.isSealed) {
                    for (a in c.args) body.checkExpr(a)
                    checker.error(c.loc, instantiationError(gcls.isInterface, gcls.isSealed, gcls.name))
                    return tc.errorT
                }
                val pnodes = ArrayList<TypeNode>()
                for (p in gcls.params) pnodes.add(p.typeNode)
                val tr = body.genericCall.resolveOrInferTypeArgs(body, gcls.name, c.loc, gcls.typeParams, pnodes, null,
                    gcls, c.typeArgs, c.args, expected, null, null)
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
                        for (a in c.args) body.checkExpr(a)
                        checker.error(c.loc, instantiationError(target.isInterface, target.isSealed, target.name))
                        return tc.errorT
                    }
                    if (target.decl.isErrorObject) {
                        for (a in c.args) body.checkExpr(a)
                        checker.error(c.loc, "'${c.callee}' is an error object: use it without '()'")
                        return tc.errorT
                    }
                    fn = target.ctor
                }
            }
        }
        if (fn != null) {
            c.fn = fn
            if (fn.isCtor && fn.owner!!.isEnum) {
                for (a in c.args) body.checkExpr(a)
                checker.error(c.loc, "enum class '${fn.owner!!.name}' cannot be instantiated directly")
                return tc.errorT
            }
            if (fn.isCtor && fn.owner === prog.stringClass && !prog.isStdlib(c.loc.file)) {
                checker.error(c.loc, "String cannot be constructed directly; use 'stringFromBytes(bytes, len)'")
                return tc.errorT
            }
            if (c.implicitThis) body.names.checkMemberAccess(fn.owner!!, fn.isPrivate, fn.name, c.loc)
            else checker.checkTopAccess(fn.fileId, fn.isPrivate, fn.name, c.loc)
            val res = checkArgsList(c.loc, c.args, fn.params, fn.name, tc.unitT)
            for (a in c.args) if (a.mutates) c.mutates = true
            val ret = if (fn.isCtor) fn.ret!! else body.ensureReturnType(fn, c.loc)
            if (!c.typeArgs.isEmpty()) {
                checker.error(c.loc, "'${c.callee}' does not take type arguments")
                return tc.errorT
            }
            if (res.isError() || res.isNothing()) return res
            return ret
        }
        val bt = body.builtins.checkBuiltinCall(c, expected)
        if (bt != null) return bt
        val g = checker.topLevel.globals[checker.topKey(c.callee, c.loc)]
        if (g != null) {
            val gt = body.ensureType(g, c.loc)
            if (tc.nonNull(gt).isKind(SemTypeKind.Func)) {
                checker.checkTopAccess(g.loc.file, g.isPrivate, g.name, c.loc)
                body.names.checkInitialized(g, c.loc)
                c.mutates = true
                if (!c.typeArgs.isEmpty()) {
                    for (a in c.args) body.checkExpr(a)
                    checker.error(c.loc, "'${c.callee}' does not take type arguments")
                    return tc.errorT
                }
                if (gt.nullable) {
                    for (a in c.args) body.checkExpr(a)
                    checker.error(c.loc, "cannot directly invoke nullable function type ${gt.name()}; use " +
                        "'?.invoke(...)' or '!!'")
                    return tc.errorT
                }
                c.closureGlobal = g
                c.closureType = gt
                return checkFuncCallArgs(c.loc, c.args, gt, c.callee)
            }
        }
        for (a in c.args) body.checkExpr(a)
        if (locV != null || (cls != null && checker.findProp(cls, c.callee) != null) || g != null)
            checker.error(c.loc, "'${c.callee}' is not a function")
        else
            checker.error(c.loc, "unresolved reference '${c.callee}'")
        return tc.errorT
    }
}

private fun instantiationError(isInterface: Boolean, isSealed: Boolean, name: String): String =
    if (isInterface) "interface '$name' cannot be instantiated"
    else "${if (isSealed) "sealed" else "abstract"} class '$name' cannot be instantiated"
