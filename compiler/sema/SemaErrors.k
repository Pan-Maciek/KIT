// Error values (docs/design/errors.md §2): which types are errors, `try` and
// `catch`, returns on the error channel, the error sets of `!T`, and the checks
// that wait for those sets.

// An error, an error set or the root `Error`, nullable or not.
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

// Whether every error of `from` is one of `to`.
fun errorsWithin(from: SemType, to: SemType): Boolean {
    if (!isErrorType(from) || !isErrorType(to)) return false
    for (m in errorMembers(from)) if (!errorCovers(to, m)) return false
    return true
}

// The names of the classes in `members` that `set` (null: none) does not take.
private fun missingText(members: ArrayList<ClassSym>, set: SemType?): String {
    val sb = StringBuilder()
    for (m in members) {
        if (set != null && errorCovers(set, m)) continue
        if (sb.length > 0) sb.append(", ")
        sb.append(m.prettyName())
    }
    return sb.toString()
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
private sealed class Deferred(val loc: SourceLoc, val fn: FunSym)

// `fn` is called without `try`, so it must not be fallible.
private class MustHandle(loc: SourceLoc, fn: FunSym) : Deferred(loc, fn)

private class MustNotFail(loc: SourceLoc, fn: FunSym, val why: String) : Deferred(loc, fn)

// `try` propagates the errors of `fn` out of `where`, which takes `set` (null:
// it is not fallible).
private class MustFitIn(loc: SourceLoc, fn: FunSym, val set: SemType?, val where: String) : Deferred(loc, fn)

// `fn` overrides `base`, so it may fail only as `base` does.
private class MustFitOverride(loc: SourceLoc, fn: FunSym, val base: FunSym, val what: String) : Deferred(loc, fn)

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
        val own = fn.owner
        if (own != null && (own.isInterface || decl.isAbstract || (decl.isOpen && !decl.isOverride))) {
            // Overrides may add errors, so the slot's set cannot come from a body.
            error(decl.loc, "an open, abstract or interface method cannot infer its errors ('!T'); " +
                "declare the error set")
            fn.errors = FunErrors(rootType())
            return
        }
        fn.errors = FunErrors(null)
        inferred.add(fn)
    }

    // --- Calls ---

    // What the call `e` can fail with; null if it cannot, or is not a call.
    fun calleeOf(e: Expr): Callee? = when (e) {
        is CallExpr -> calleeFrom(e.fn, e.closureType)
        is MemberCallExpr -> {
            val q = e.qualified
            if (q != null) calleeOf(q) else calleeFrom(e.fn, e.closureType)
        }
        is InvokeExpr -> calleeFrom(null, e.target.type)
        else -> null
    }

    private fun calleeFrom(fn: FunSym?, closureType: SemType?): Callee? {
        if (closureType != null) {
            val t = tc.nonNull(closureType)
            if (t !is FuncType) return null
            val es = t.errors
            return if (es != null) Callee(null, es) else null
        }
        if (fn == null || fn.errorSig() == null) return null
        return Callee(fn, null)
    }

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
        val s = fn.errorSig() ?: return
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
        return if (fn.isCtor || fn.isInitBody) "this constructor" else "'${fn.name}'"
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
            if (into != null && into.declared == null) into.from.add(fn)
            else defer(MustFitIn(loc, fn, if (into != null) into.declared else null, whereText(st)))
            return
        }
        val set = if (fn != null) fn.errorSig()!!.declared!! else c.errors!!
        if (into == null) {
            propagateOutError(loc, whereText(st))
            return
        }
        val d = into.declared
        if (d == null) {
            for (m in errorMembers(set)) addMember(into.own, m)
        } else if (!errorsWithin(set, d)) {
            error(loc, "'try' can propagate ${missingText(errorMembers(set), d)}, which the error set of " +
                "${whereText(st)} (${d.name()}) does not include")
        }
    }

    // --- `catch` ---

    // The errors `catch` matches on; null after an error.
    private fun catchSet(body: BodyChecker, c: Callee, loc: SourceLoc): SemType? {
        val fn = c.fn ?: return c.errors
        val s = fn.errorSig()!!
        if (s.declared != null) return s.declared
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
        queue.add(fn.definition())
        val out = ArrayList<ClassSym>()
        var i = 0
        while (i < queue.size()) {
            val f = queue[i]
            i++
            val s = f.errorSig() ?: continue
            val d = s.declared
            if (d != null) {
                for (m in errorMembers(d)) addMember(out, m)
                continue
            }
            if (!body.ensureChecked(f)) return null
            for (m in s.own) addMember(out, m)
            for (g in s.from) {
                val def = g.definition()
                var seen = false
                for (q in queue) if (q === def) seen = true
                if (!seen) queue.add(def)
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
        return !isErrorType(ok) || !checker.assignable(t, ok)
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
        } else if (!errorsWithin(v.type, d)) {
            error(startOf(v), "cannot return ${missingText(errorMembers(v.type), d)}: the error set of " +
                "${whereText(st)} (${d.name()}) does not include it")
        }
        return true
    }

    // --- Overrides ---

    // `sub` overrides or implements `base` of `baseName`: a fallible slot takes
    // fallible methods only, and only errors of its set.
    fun checkOverride(sub: FunSym, base: FunSym, baseName: String, loc: SourceLoc) {
        val b = base.errorSig()
        val s = sub.errorSig()
        val what = "'${sub.name}' overrides '$baseName.${base.name}'"
        if (s == null) {
            if (b == null) return
            val msg = "$what, which can fail, so it must be fallible too ('E!T' or '!T')"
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
        val bd = b.declared
        val sd = s.declared
        if (sd == null && (bd != null || b.forced)) s.forced = true
        if (sd != null && bd != null) {
            if (!errorsWithin(sd, bd)) error(loc, "$what, but can fail with ${missingText(errorMembers(sd), bd)}, " +
                "which ${bd.name()} does not include")
            return
        }
        defer(MustFitOverride(loc, sub, base, what))
    }

    // --- The fixed point ---

    // The errors of `fn` gathered so far.
    private fun membersOf(fn: FunSym): ArrayList<ClassSym> {
        val s = fn.errorSig() ?: return ArrayList<ClassSym>()
        val d = s.declared
        return if (d != null) errorMembers(d) else s.members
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
                val missing = missingText(members, set)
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
                val missing = missingText(membersOf(fn), set)
                if (!missing.isEmpty()) error(d.loc, "${d.what}, but can fail with $missing, which the errors of " +
                    "the overridden method do not include")
            }
        }
    }
}
