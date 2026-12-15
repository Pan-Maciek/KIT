// Exceptions: `throw` and `try`/`catch` blocks.

internal class ExceptionChecker(private val body: BodyChecker) {
    private val checker: Checker = body.checker
    private val prog: Program = body.checker.prog
    private val tc: TypeContext = body.checker.prog.types
    private val scopes: BodyScopes = body.scopes

    fun checkThrow(e: ThrowExpr): SemType {
        val t = body.checkExpr(e.value)
        e.mutates = e.value.mutates
        // What throws while it is evaluated needs no value to throw.
        if (t.isError() || t.isNothing()) return tc.nothingT
        if (isErrorType(t)) {
            checker.error(startOf(e.value), "'throw' needs an Exception, not the error value ${t.name()}: return " +
                "it, or wrap it in an 'UnhandledErrorException'")
        } else if (t is ClassType && t.cls.isInterface && t.errors == null && !t.nullable && !isException(t)) {
            // A trait that only some exceptions implement: the value is checked to be one where it is thrown.
            e.castToException = true
        } else if (!isException(t)) {
            checker.error(startOf(e.value), "'throw' needs an Exception, not ${t.name()}")
        } else if (t.nullable) {
            checker.error(startOf(e.value), "'throw' needs a non-null Exception, not ${t.name()}")
        }
        return tc.nothingT
    }

    private fun isException(t: SemType): Boolean {
        if (t !is ClassType) return false
        var c: ClassSym? = t.cls
        while (c != null) {
            if (c === prog.exceptionClass) return true
            c = c.parent
        }
        // `Exception` is a trait: a class is one if it implements it.
        val ex = prog.exceptionClass
        return ex != null && ex.isInterface && t.cls.allInterfaces.contains(ex)
    }

    fun checkTryBlock(e: TryBlockExpr, expected: SemType?, used: Boolean): SemType {
        e.usedAsValue = used
        val st = scopes.fnState()
        val entry = st.facts.copy()
        var result = body.branches.checkBody(e.body, expected, used)
        var resultFrom: Expr = e.body
        e.mutates = e.body.mutates
        var joined: Facts? = if (result.isNothing()) null else st.facts
        var allNothing = result.isNothing()
        if (!allNothing && used) result = body.boxBranch(e.body, result, expected)

        // A handler may be entered from anywhere in the body: what the body assigns is not known there.
        val assigned = HashSet<String>()
        collectAssigned(e.body, assigned)
        val handlerFacts = entry.without(assigned)

        val earlier = ArrayList<ClassSym>()
        for (clause in e.catches) {
            val caught = clauseType(clause, earlier)
            st.facts = handlerFacts.copy()
            scopes.pushScope()
            val sym = checker.newVar(clause.name, caught, true, clause.nameLoc)
            clause.sym = sym
            if (clause.name != "_") scopes.declareLocal(sym)
            val t = body.branches.checkBody(clause.body, expected, used)
            scopes.popScope()
            e.mutates = e.mutates || clause.body.mutates
            if (t.isNothing()) continue
            val end = st.facts
            joined = if (joined == null) end else checker.intersectFacts(joined!!, end)
            if (used) {
                val boxed = body.boxBranch(clause.body, t, expected)
                result = if (allNothing) boxed else body.unify(result, boxed, clause.loc, "'try'")
            }
            allNothing = false
        }
        st.facts = joined ?: entry
        if (allNothing) return tc.nothingT
        return if (used) result else tc.unitT
    }

    // The type a `catch` clause binds: a non-generic subclass of Exception that no earlier one takes.
    private fun clauseType(clause: CatchClause, earlier: ArrayList<ClassSym>): SemType {
        val t = checker.resolveType(clause.typeNode)
        if (t.isError()) return t
        if (isErrorType(t)) {
            checker.error(clause.typeNode.loc, "'catch (...)' takes exceptions, not the error type ${t.name()}: " +
                "use 'try f() catch { ... }' for errors")
            return tc.errorT
        }
        if (t !is ClassType || t.nullable || !(isException(t) || (t.cls.isInterface && t.errors == null))) {
            checker.error(clause.typeNode.loc, "'catch' needs a subclass of Exception or a trait, not ${t.name()}")
            return tc.errorT
        }
        val cls = t.cls
        if (cls.genericDef != null) {
            checker.error(clause.typeNode.loc, "a generic class cannot be caught: ${t.name()}")
            return tc.errorT
        }
        for (before in earlier) {
            var c: ClassSym? = cls
            while (c != null && c !== before) c = c.parent
            // A trait that an earlier clause names takes every class (and trait) that implements it.
            if (c == null && before.isInterface && cls.allInterfaces.contains(before)) c = before
            if (c == null) continue
            checker.error(clause.loc, "this 'catch' is unreachable: the clause for '${before.name}' takes " +
                "every ${cls.name}")
            break
        }
        earlier.add(cls)
        return t
    }
}
