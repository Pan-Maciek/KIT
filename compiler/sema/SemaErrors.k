// Error values (docs/design/errors.md §2): which types are errors, `try` and
// `catch`, returns on the error channel, the error sets of `!T`, and the checks
// that wait for those sets.

// An error, an error set or the root `Error`, nullable or not.

import kit.collection.*
import kit.core.*

fun isErrorType(t: SemType): Boolean = t is ClassType && t.cls.isErrorType()

// The classes of error type `t`: one error, a set's members, or the root alone,
// which stands for all of them.
fun errorMembers(t: SemType): ArrayList<ClassSym> {
    val c = t as ClassType
    val out = ArrayList<ClassSym>()
    val es = c.errors
    if (es != null) out.addAll(es) else out.add(c.cls)
    return out
}

// Whether error type `set` takes errors of class `c`.
fun errorCovers(set: SemType, c: ClassSym): Boolean {
    val s = set as ClassType
    val es = s.errors
    if (es == null) return s.cls.isErrorRoot || s.cls === c
    for (e in es) if (e === c) return true
    return false
}

// The error parameters in error type `t`.
fun errorParamsOf(t: SemType): ArrayList<TypeParamSym> = (t as ClassType).errorParams

// Whether error type `set` takes whatever error parameter `p` stands for.
fun errorCoversParam(set: SemType, p: TypeParamSym): Boolean {
    val s = set as ClassType
    if (s.errors == null) return s.cls.isErrorRoot
    for (q in s.errorParams) if (q === p) return true
    return false
}

// Whether every error of `from` is one of `to`.
fun errorsWithin(from: SemType, to: SemType): Boolean {
    if (!isErrorType(from) || !isErrorType(to)) return false
    for (m in errorMembers(from)) if (!errorCovers(to, m)) return false
    for (p in errorParamsOf(from)) if (!errorCoversParam(to, p)) return false
    return true
}

// The names of the classes and error parameters of `errors` that `set` (null:
// none) does not take.
private fun missingText(errors: SemType, set: SemType?): String {
    val sb = StringBuilder()
    for (m in errorMembers(errors)) {
        if (set != null && errorCovers(set, m)) continue
        if (sb.length > 0) sb.append(", ")
        sb.append(m.prettyName())
    }
    for (p in errorParamsOf(errors)) {
        if (set != null && errorCoversParam(set, p)) continue
        if (sb.length > 0) sb.append(", ")
        sb.append(p.name)
    }
    return sb.toString()
}

private fun addParam(into: ArrayList<TypeParamSym>, p: TypeParamSym) {
    for (q in into) if (q === p) return
    into.add(p)
}

private fun addMember(into: ArrayList<ClassSym>, c: ClassSym): Boolean {
    for (m in into) if (m === c) return false
    into.add(c)
    return true
}

private val kHandle = "'try', 'try?', 'try!' or 'try ... catch { ... }'"

// What a call can fail with: a declared function (whose `!T` set may not be
// known yet), or a function value's error type.
class Callee(val fn: FunSym?, val errors: SemType?)

// A check of an inferred error set, made once every set is final.
private sealed trait Deferred {
    val loc: SourceLoc
    val fn: FunSym
}

// `fn` is called without `try`, so it must not be fallible.
private class MustHandle(val loc: SourceLoc, val fn: FunSym) : Deferred

private class MustNotFail(val loc: SourceLoc, val fn: FunSym, val why: String) : Deferred

// `try` propagates the errors of `fn` out of `where`, which takes `set` (null:
// it is not fallible).
private class MustFitIn(val loc: SourceLoc, val fn: FunSym, val set: SemType?, val where: String) : Deferred

// `fn` overrides `base`, so it may fail only as `base` does.
private class MustFitOverride(val loc: SourceLoc, val fn: FunSym, val base: FunSym, val what: String) : Deferred

class ErrorChecker(val checker: Checker) {
    private val prog: Program = checker.prog
    private val tc: TypeContext = checker.prog.types
    // The `!T` functions.
    private val inferred: ArrayList<FunSym> = ArrayList<FunSym>()
    private val deferred: ArrayList<Deferred> = ArrayList<Deferred>()

    private fun rootType(): SemType = prog.errorClass!!.type

    private fun error(loc: SourceLoc, msg: String) {
        checker.error(loc, msg)
    }

    private fun defer(d: Deferred) {
        if (checker.suppress == 0) deferred.add(d)
    }

    // The error side of `fn`, whose return type `rt` is `E!T` or `!T`.
    fun declare(fn: FunSym, decl: FunDecl, rt: TypeNode) {
        if (decl.isExternal) {
            error(decl.loc, "'external' functions cannot be fallible")
            return
        }
        if (decl.isOperator) {
            error(decl.loc, "operator functions cannot be fallible")
            return
        }
        val en = rt.errors
        if (en != null) {
            val t = checker.resolveErrorType(en)
            fn.errors = FunErrors(if (t.isError()) rootType() else t)
            return
        }
        for (k in checker.typeEnv.keys()) {
            val v = checker.typeEnv[k]
            if (v is ClassType && !v.errorParams.isEmpty()) {
                error(decl.loc, "a function with error parameters in scope cannot infer its errors ('!T'); " +
                    "declare the error set")
                fn.errors = FunErrors(rootType())
                return
            }
        }
        val own = fn.owner
        if (own != null && (own.isInterface || decl.isAbstract)) {
            // Overrides may add errors, so the slot's set cannot come from a body.
            error(decl.loc, "a trait method cannot infer its errors ('!T'); declare the error set")
            fn.errors = FunErrors(rootType())
            return
        }
        fn.errors = FunErrors(null)
        inferred.add(fn)
    }

    // --- Calls ---

    // What the call `e` can fail with; null if it cannot, or is not a call.
    fun calleeOf(e: Expr): Callee? = when (e) {
        is CallExpr -> calleeOfCall(e)
        is MemberCallExpr -> {
            val q = e.qualified
            if (q != null) calleeOf(q) else calleeFrom(e.fn, e.closureType)
        }
        is InvokeExpr -> calleeFrom(null, e.target.type)
        else -> null
    }

    private fun calleeOfCall(c: CallExpr): Callee? {
        val t = c.target ?: return null
        return when (t) {
            is CallDirect -> calleeFrom(t.fn, null)
            is CallBuiltin -> calleeFrom(t.hashFn, null)
            is CallLocalClosure -> calleeFrom(null, t.type)
            is CallPropClosure -> calleeFrom(null, t.type)
            is CallGlobalClosure -> calleeFrom(null, t.type)
            is CallOperator -> null  // `invoke` is a separate MemberCallExpr, `opCall`
        }
    }

    private fun calleeFrom(fn: FunSym?, closureType: SemType?): Callee? {
        if (closureType != null) {
            val t = tc.nonNull(closureType)
            if (t !is FuncType) return null
            val es = t.errors
            return if (es != null && !isEmptyErrorSet(es)) Callee(null, es) else null
        }
        if (fn == null || !canFail(fn)) return null
        return Callee(fn, null)
    }

    // Whether a call of `fn` can fail, as far as its signature tells: a set made
    // of error parameters that are all `{}` here cannot.
    private fun canFail(fn: FunSym): Boolean {
        val s = fn.errorSig() ?: return false
        return s.declared == null || !isEmptyErrorSet(errorsAt(tc, fn))
    }

    // The set of `errors` with one error written as its class, to match on.
    private fun collapsed(errors: SemType): SemType =
        tc.errorUnion(prog.errorClass!!, errorMembers(errors), errorParamsOf(errors))

    // A call whose result no `try` consumes.
    fun checkHandled(e: Expr) {
        val c = calleeOf(e) ?: return
        val fn = c.fn
        if (fn == null) error(startOf(e), "this function value can fail; handle the error with $kHandle")
        else if (fn.errorSig()!!.declared != null) error(startOf(e), "'${fn.name}' can fail; handle the error with " +
            kHandle)
        else defer(MustHandle(startOf(e), fn))
    }

    // `fn` is called implicitly (indexing, iteration), where no `try` can be written.
    fun requireInfallible(fn: FunSym, loc: SourceLoc, use: String) {
        if (!canFail(fn)) return
        val s = fn.errorSig()!!
        val msg = "'${fn.name}' can fail, so it cannot be used for $use"
        if (s.declared != null) error(loc, msg)
        else defer(MustNotFail(loc, fn, msg))
    }

    // --- `try` ---

    fun checkTry(body: BodyChecker, e: TryExpr, expected: SemType?, used: Boolean): SemType {
        val op = e.operand
        val isCall = op is CallExpr || op is MemberCallExpr || op is InvokeExpr
        val hint = if (expected != null && e.kind == TryKind.OrNull) tc.nonNull(expected) else expected
        val saved = body.consumed
        body.consumed = if (isCall) op else null
        val t = body.checkExpr(op, hint)
        body.consumed = saved
        e.mutates = op.mutates
        val callee = if (isCall) calleeOf(op) else null
        val handler = e.handler
        if (callee == null) {
            if (!isCall) error(startOf(op), "'try' must be applied to a call, as in '(try f()).x'")
            else if (!t.isError()) error(e.loc, "'try' needs a call that can fail")
            if (handler != null) checkHandler(body, e, handler, null, tc.errorT, used)
            return tc.errorT
        }
        when (e.kind) {
            TryKind.Propagate -> propagate(body, callee, e.loc)
            TryKind.Catch -> checkHandler(body, e, handler!!, catchSet(body, callee, e.loc), t, used)
            else -> {}
        }
        if (t.isError()) return t
        if (e.kind != TryKind.OrNull) return t
        if (t.isUnit()) return t
        return if (t.isNothing()) tc.nullT else tc.nullable(t)
    }

    private fun whereText(st: FnState): String {
        if (st.lambda != null) return "this lambda"
        val fn = st.fn ?: return "this initializer"
        return if (fn.isCtor) "this constructor" else "'${fn.name}'"
    }

    private fun propagateOutError(loc: SourceLoc, where: String) {
        error(loc, "'try' cannot propagate an error out of $where, which is not fallible; declare the result as " +
            "'E!T', or handle the error with 'try?', 'try!' or 'catch'")
    }

    private fun propagate(body: BodyChecker, c: Callee, loc: SourceLoc) {
        val st = body.scopes.fnState()
        val into = st.errs
        val fn = c.fn
        if (fn != null && fn.errorSig()!!.declared == null) {
            if (into == null || into.declared != null) {
                defer(MustFitIn(loc, fn, if (into != null) into.declared else null, whereText(st)))
            } else if (st.lambda == null) {
                into.from.add(fn)
            } else {  // a lambda whose errors an error parameter takes: they are needed now
                val members = finalMembers(body, fn)
                if (members == null) {
                    error(loc, "cannot infer the errors of this lambda: '${fn.name}' is in the recursion that " +
                        "infers its own; declare its error set")
                    addMember(into.own, prog.errorClass!!)  // so that the calls around it still need 'try'
                } else {
                    for (m in members) addMember(into.own, m)
                }
            }
            return
        }
        val set = if (fn != null) errorsAt(tc, fn) else c.errors!!
        if (into == null) {
            propagateOutError(loc, whereText(st))
            return
        }
        val d = into.declared
        if (d == null) {
            for (m in errorMembers(set)) addMember(into.own, m)
            for (p in errorParamsOf(set)) addParam(into.ownParams, p)
        } else if (!errorsWithin(set, d)) {
            error(loc, "'try' can propagate ${missingText(set, d)}, which the error set of " +
                "${whereText(st)} (${d.name()}) does not include")
        }
    }

    // --- `catch` ---

    // The errors `catch` matches on; null after an error.
    private fun catchSet(body: BodyChecker, c: Callee, loc: SourceLoc): SemType? {
        val fn = c.fn ?: return collapsed(c.errors!!)
        val s = fn.errorSig()!!
        if (s.declared != null) return collapsed(errorsAt(tc, fn))
        val members = finalMembers(body, fn)
        if (members == null) {
            error(loc, "cannot match on the inferred errors of '${fn.name}' inside the recursion that infers them; " +
                "declare its error set")
            return null
        }
        if (members.isEmpty()) {
            if (!s.forced) error(loc, "'catch' needs a call that can fail, and '${fn.name}' cannot")
            return null
        }
        return tc.errorSet(prog.errorClass!!, members)
    }

    // The whole inferred set of `fn`, checking the bodies it comes from; null if
    // one of them is being checked.
    private fun finalMembers(body: BodyChecker, fn: FunSym): ArrayList<ClassSym>? {
        val queue = ArrayList<FunSym>()
        queue.add(fn)
        val out = ArrayList<ClassSym>()
        var i = 0
        while (i < queue.size()) {
            val f = queue[i]
            i++
            val s = f.errorSig() ?: continue
            if (s.declared != null) {
                for (m in errorMembers(errorsAt(tc, f))) addMember(out, m)
                continue
            }
            val def = f.definition()
            if (!body.ensureChecked(def)) return null
            for (m in s.own) addMember(out, m)
            for (g in s.from) {
                // An inferred set is the definition's; a declared one depends on the instance.
                val next = if (g.errorSig()?.declared == null) g.definition() else g
                var seen = false
                for (q in queue) if (q === next) seen = true
                if (!seen) queue.add(next)
            }
        }
        return out
    }

    // The `catch` block of `e`, a `when` on `ex`, whose branches give an `ok`.
    private fun checkHandler(
        body: BodyChecker, e: TryExpr, handler: WhenExpr, set: SemType?, ok: SemType, used: Boolean
    ) {
        val scopes = body.scopes
        scopes.pushScope()
        val ex = checker.newVar("ex", set ?: rootType(), true, handler.subject!!.loc)
        scopes.declareLocal(ex)
        e.exSym = ex
        val before = scopes.fnState().facts.copy()
        val t = body.branches.checkCatch(handler, ok, used, set != null)
        scopes.popScope()
        // What holds afterwards holds on success and after every branch that goes on.
        scopes.fnState().facts = if (t.isNothing()) before
                                 else checker.intersectFacts(before, scopes.fnState().facts)
        e.mutates = e.mutates || handler.mutates
    }

    // --- Returns ---

    // Whether a value of type `t`, returned where the success type is `ok` (null:
    // not yet known), goes out on the error channel.
    private fun isErrorValue(t: SemType, ok: SemType?): Boolean {
        if (!isErrorType(t) || t.nullable) return false
        if (ok == null) return true
        return !isErrorType(ok) || (!checker.assignable(t, ok) && !checker.adapts(t, ok))
    }

    // `v`, already checked, is returned: if it is an error of a fallible body,
    // records that and returns true; else it has to fit `ok`.
    fun checkErrorReturn(body: BodyChecker, v: Expr, ok: SemType?): Boolean {
        val st = body.scopes.fnState()
        val into = st.errs ?: return false
        if (!isErrorValue(v.type, ok)) return false
        v.isErrorReturn = true
        val d = into.declared
        if (d == null) {
            for (m in errorMembers(v.type)) addMember(into.own, m)
            for (p in errorParamsOf(v.type)) addParam(into.ownParams, p)
        } else if (!errorsWithin(v.type, d)) {
            error(startOf(v), "cannot return ${missingText(v.type, d)}: the error set of " +
                "${whereText(st)} (${d.name()}) does not include it")
        }
        return true
    }

    // --- Overrides ---

    // `sub` overrides or implements `base` of `baseName`: a fallible slot takes
    // fallible methods only, and only errors of its set. `inherited`: `sub` is a
    // superclass's method, already in the slots it was declared for.
    fun checkOverride(sub: FunSym, base: FunSym, baseName: String, loc: SourceLoc, inherited: Boolean) {
        val b = base.errorSig()
        var s = sub.errorSig()
        val what = "'${sub.name}' overrides '$baseName.${base.name}'"
        // The base's set, in `sub`'s own error parameters.
        val bd: SemType? = if (b == null || b.declared == null) null
            else tc.substErrors(errorsAt(tc, base), base.ownTypeParams, sub.ownTypeArgs)
        if (s == null) {
            if (b == null) {
                sub.matchedInfallible = true
                return
            }
            val msg = "$what, which can fail, so it must be fallible too ('E!T' or '!T')"
            if (bd != null && isEmptyErrorSet(bd) && !sub.isInstance) {
                // The set is `{}` here, but the slot still returns on the error channel.
                if (inherited || sub.matchedInfallible) error(loc, "$what, whose error set is '{}' here, and also " +
                    "a method that cannot fail; declare both with the error parameter")
                else sub.errors = FunErrors(bd)
                return
            }
            if (b.declared != null || b.forced) error(loc, msg)
            else defer(MustNotFail(loc, base, msg))
            return
        }
        if (b == null) {
            val msg = "$what, which cannot fail, so it cannot fail either"
            if (s.declared != null) error(loc, msg)
            else defer(MustNotFail(loc, sub, msg))
            return
        }
        val sd: SemType? = if (s.declared == null) null else errorsAt(tc, sub)
        if (sd == null && (bd != null || b.forced)) s.forced = true
        if (sd != null && bd != null) {
            if (!errorsWithin(sd, bd)) error(loc, "$what, but can fail with ${missingText(sd, bd)}, " +
                "which ${bd.name()} does not include")
            return
        }
        defer(MustFitOverride(loc, sub, base, what))
    }

    // --- The fixed point ---

    // The errors of `fn` gathered so far.
    private fun membersOf(fn: FunSym): ArrayList<ClassSym> {
        val s = fn.errorSig() ?: return ArrayList<ClassSym>()
        return if (s.declared != null) errorMembers(errorsAt(tc, fn)) else s.members
    }

    // After every body: the inferred sets, then the checks that need them.
    fun finish() {
        for (f in inferred) {
            val s = f.errors!!
            for (m in s.own) addMember(s.members, m)
        }
        var changed = true
        while (changed) {
            changed = false
            for (f in inferred) {
                val s = f.errors!!
                for (g in s.from) {
                    for (m in membersOf(g)) if (addMember(s.members, m)) changed = true
                }
            }
        }
        for (d in deferred) check(d)
    }

    private fun check(d: Deferred) {
        val fn = d.fn
        when (d) {
            is MustHandle -> if (fn.isFallible()) error(d.loc, "'${fn.name}' can fail; handle the error with $kHandle")
            is MustNotFail -> if (fn.isFallible()) error(d.loc, d.why)
            is MustFitIn -> {
                val members = membersOf(fn)
                if (members.isEmpty()) return
                val set = d.set
                if (set == null) {
                    propagateOutError(d.loc, d.where)
                    return
                }
                val missing = missingText(tc.errorSet(prog.errorClass!!, members), set)
                if (!missing.isEmpty()) error(d.loc, "'try' can propagate $missing, which the error set of " +
                    "${d.where} (${set.name()}) does not include")
            }
            is MustFitOverride -> {
                if (!fn.isFallible()) return
                if (!d.base.isFallible()) {
                    error(d.loc, "${d.what}, which cannot fail, so it cannot fail either")
                    return
                }
                val allowed = membersOf(d.base)
                val set = if (allowed.isEmpty()) null else tc.errorSet(prog.errorClass!!, allowed)
                val own = membersOf(fn)
                if (own.isEmpty()) return
                val missing = missingText(tc.errorSet(prog.errorClass!!, own), set)
                if (!missing.isEmpty()) error(d.loc, "${d.what}, but can fail with $missing, which the errors of " +
                    "the overridden method do not include")
            }
        }
    }
}
