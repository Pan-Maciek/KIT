// Calls by name and of function values, and the checking of their arguments.

import kit.collection.*
import kit.core.*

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
        if (!base.isKind(SemTypeKind.Func) && body.operators.has(base, "invoke")) {
            val call = body.operators.call(inv.loc, inv.target, "invoke", inv.args, null, "a call")
            inv.opCall = call
            return call.type
        }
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

    private fun finishGenericCall(c: CallExpr, fn: FunSym?, implicitThis: Boolean, argsChecked: Boolean): SemType {
        if (fn == null) return tc.errorT
        c.target = CallDirect(fn, implicitThis)
        val res = if (argsChecked) checkCheckedArgs(c.loc, c.args, fn.params, fn.name, tc.unitT)
                  else checkArgsList(c.loc, c.args, fn.params, fn.name, tc.unitT)
        for (a in c.args) if (a.mutates) c.mutates = true
        val ret = if (fn.isCtor) fn.ret!! else body.ensureReturnType(fn, c.loc)
        if (res.isError() || res.isNothing()) return res
        return ret
    }

    private fun invokeValue(c: CallExpr, target: Expr, expected: SemType?): SemType {
        val call = body.operators.call(c.loc, target, "invoke", c.args, expected, "a call")
        c.target = CallOperator(call)
        c.mutates = true
        return call.type
    }

    internal fun checkCall(c: CallExpr, expected: SemType?): SemType {
        val locV = scopes.peekLocal(c.callee)
        if (locV != null) {
            val vt = scopes.fnState().facts.find(locV) ?: locV.type
            if (c.typeArgs.isEmpty() && body.operators.has(vt, "invoke")) {
                val target = NameExpr(c.loc, c.callee)
                body.checkExpr(target)
                return invokeValue(c, target, expected)
            }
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
                c.target = CallLocalClosure(vt, locV)
                return checkFuncCallArgs(c.loc, c.args, vt, c.callee)
            }
        }
        // A `constructor fun` has no `this`: the members of its class are not in scope.
        val cls = if (body.ctors.inConstructorFun()) null else scopes.curClass()
        var fn: FunSym? = null
        var implicitThis = false
        if (cls != null) {
            val ms = checker.methodsNamed(cls, c.callee)
            if (ms.size() > 1) {
                val r = body.genericCall.chooseOverload(body, c.callee, c.loc, c.typeArgs, c.args, ms,
                    expected) ?: return tc.errorT
                body.names.checkFunAccess(r.fn, c.loc)
                scopes.captureThis()
                return finishGenericCall(c, r.fn, true, r.argsChecked)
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
                scopes.captureThis()
                val inst = checker.instantiateFun(tpl, gmOwner, targs, c.loc)
                return finishGenericCall(c, inst, true, tr.argsChecked)
            }
            val m = checker.findMethod(cls, c.callee)
            if (m != null) {
                fn = m
                implicitThis = true
                scopes.captureThis()
            } else {
                val prop = checker.findProp(cls, c.callee)
                if (prop != null) {
                    val pt = body.ensureType(prop, c.loc)
                    if (c.typeArgs.isEmpty() && body.operators.has(pt, "invoke")) {
                        val target = NameExpr(c.loc, c.callee)
                        body.checkExpr(target)
                        return invokeValue(c, target, expected)
                    }
                    if (tc.nonNull(pt).isKind(SemTypeKind.Func)) {
                        body.names.checkPropAccess(prop, c.loc)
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
                        c.target = CallPropClosure(pt, prop)
                        return checkFuncCallArgs(c.loc, c.args, pt, c.callee)
                    }
                }
            }
        }
        // Resolving a top-level name builds a key per star import (and may report an ambiguity),
        // so it is done once, and only when no member was found.
        val calleeKey = if (fn == null) checker.topKey(c.callee, c.loc) else c.callee
        if (fn == null) {
            val set = checker.topLevel.overloads[calleeKey]
            if (set != null && set.size() > 1) {
                val cands = ArrayList<Overload>()
                for (f in set) cands.add(Overload(f, checker.paramTypes(f), null))
                val r = body.genericCall.chooseOverload(body, c.callee, c.loc, c.typeArgs, c.args, cands,
                    expected) ?: return tc.errorT
                checker.checkTopAccess(r.fn.fileId, r.fn.isPrivate, r.fn.name, c.loc)
                return finishGenericCall(c, r.fn, false, r.argsChecked)
            }
            val gfn = checker.topLevel.genericFuns[calleeKey]
            if (gfn != null) {
                checker.checkTopAccess(gfn.loc.fileId, gfn.isPrivate, gfn.name, c.loc)
                val pnodes = ArrayList<TypeNode>()
                for (p in gfn.params) pnodes.add(p.typeNode)
                val tr = body.genericCall.resolveOrInferTypeArgs(body, gfn.name, c.loc, gfn.typeParams, pnodes,
                    gfn.retType, null, c.typeArgs, c.args, expected, null, null)
                val targs = tr.args ?: return tc.errorT
                return finishGenericCall(c, checker.instantiateFun(gfn, null, targs, c.loc), false, tr.argsChecked)
            }
            val gcls = checker.topLevel.genericClasses[calleeKey]
            if (gcls != null) {
                checker.checkTopAccess(gcls.loc.fileId, gcls.isPrivate, gcls.name, c.loc)
                if (gcls.isTrait) {
                    for (a in c.args) body.checkExpr(a)
                    checker.error(c.loc, "trait '${gcls.name}' cannot be instantiated")
                    return tc.errorT
                }
                if (gcls.hasConstructorFuns) return body.ctors.checkNewCall(c, (null, gcls, false), expected)
                val pnodes = ArrayList<TypeNode>()
                for (p in gcls.params) pnodes.add(p.typeNode)
                val tr = body.genericCall.resolveOrInferTypeArgs(body, gcls.name, c.loc, gcls.typeParams, pnodes, null,
                    gcls, c.typeArgs, c.args, expected, null, null)
                val targs = tr.args ?: return tc.errorT
                val inst = checker.instantiateClass(gcls, targs, c.loc) ?: return tc.errorT
                return finishGenericCall(c, inst.ctor, false, tr.argsChecked)
            }
            val topFn = checker.topLevel.funs[calleeKey]
            if (topFn != null) {
                fn = topFn
            } else {
                val target = checker.topLevel.classes[calleeKey]
                if (target != null) {
                    if (target.isInterface) {
                        for (a in c.args) body.checkExpr(a)
                        checker.error(c.loc, "trait '${target.name}' cannot be instantiated")
                        return tc.errorT
                    }
                    if (target.isObject()) {
                        for (a in c.args) body.checkExpr(a)
                        val what = if (target.decl.isErrorObject) "an error object" else "an object"
                        checker.error(c.loc, "'${c.callee}' is $what: use it without '()'")
                        return tc.errorT
                    }
                    if (target.ctor == null) return body.ctors.checkNewCall(c, (target, null, false), expected)
                    fn = target.ctor
                }
            }
        }
        if (fn != null) {
            c.target = CallDirect(fn, implicitThis)
            if (fn.isCtor && fn.owner!!.isEnum) {
                for (a in c.args) body.checkExpr(a)
                checker.error(c.loc, "enum class '${fn.owner!!.name}' cannot be instantiated directly")
                return tc.errorT
            }
            if (implicitThis) body.names.checkFunAccess(fn, c.loc)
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
        val g = checker.topLevel.globals[calleeKey]
        if (g != null) {
            val gt = body.ensureType(g, c.loc)
            if (c.typeArgs.isEmpty() && body.operators.has(gt, "invoke")) {
                val target = NameExpr(c.loc, c.callee)
                body.checkExpr(target)
                return invokeValue(c, target, expected)
            }
            if (tc.nonNull(gt).isKind(SemTypeKind.Func)) {
                checker.checkTopAccess(g.loc.fileId, g.isPrivate, g.name, c.loc)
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
                c.target = CallGlobalClosure(gt, g)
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
