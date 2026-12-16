// Blocks, statements, loops and `return`.

import kit.collection.*
import kit.core.*

class StmtChecker(val body: BodyChecker) {
    private val checker: Checker = body.checker
    private val tc: TypeContext = body.checker.prog.types
    private val scopes: BodyScopes = body.scopes

    internal fun checkBlock(b: BlockExpr, expected: SemType?, used: Boolean, newScope: Boolean): SemType {
        if (newScope) scopes.pushScope()
        var terminates = false
        var value = tc.unitT
        for (i in 0 until b.stmts.size()) {
            val s = b.stmts[i]
            val last = i + 1 == b.stmts.size()
            if (last && used && s is ExprStmt) {
                value = body.checkExpr(s.expr, expected)
                b.mutates = b.mutates || s.expr.mutates
                if (value.isNothing()) terminates = true
                if (value.isKind(SemTypeKind.Range)) value = tc.errorT
                continue
            }
            if (checkStmt(s)) terminates = true
            b.mutates = b.mutates || stmtMutates(s)
        }
        if (newScope) scopes.popScope()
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

    internal fun checkReturn(r: ReturnExpr): SemType {
        val st = scopes.fnState()
        val retLam = st.lambda
        if (retLam != null) {
            st.hadExplicitReturn = true
            retLam.hasReturn = true
            val rv = r.value
            val exp = st.expectedRet
            if (exp != null) {
                if (rv != null) {
                    body.checkExpr(rv, exp)
                    r.mutates = rv.mutates
                    if (!checker.errorChecks.checkErrorReturn(body, rv, exp)) body.require(rv, exp)
                } else if (!exp.isUnit() && !exp.isError()) {
                    checker.error(r.loc, "this lambda must return a value of type ${exp.name()}")
                }
            } else if (rv != null) {
                val t = body.checkExpr(rv, st.inferredRet)
                r.mutates = rv.mutates
                if (!t.isNothing() && !t.isError() && !checker.errorChecks.checkErrorReturn(body, rv, null)) {
                    val ir = st.inferredRet
                    st.inferredRet = if (ir != null) body.unify(ir, t, r.loc, "'return'") else t
                }
            } else {
                val ir = st.inferredRet
                if (ir == null) st.inferredRet = tc.unitT
                else if (!ir.isUnit() && !ir.isError())
                    checker.error(r.loc, "this lambda must return a value of type ${ir.name()}")
            }
            return tc.nothingT
        }
        val fn = st.fn
        if (fn == null) {
            val rv = r.value
            if (rv != null) body.checkExpr(rv)
            checker.error(r.loc, "'return' is not allowed in a top-level initializer")
            return tc.nothingT
        }
        if (fn.isCtor) {
            val rv = r.value
            if (rv != null) body.checkExpr(rv)
            checker.error(r.loc, "'return' is not allowed in a class initializer")
            return tc.nothingT
        }
        val ret = fn.ret
        if (ret == null) {
            val rv = r.value
            if (rv != null) body.checkExpr(rv)
            checker.error(r.loc,
                "'return' is not allowed in '${fn.name}' because its return type is inferred from the " +
                "expression body; declare the return type")
            return tc.nothingT
        }
        val rv = r.value
        if (rv != null) {
            body.checkExpr(rv, ret)
            r.mutates = rv.mutates
            if (!checker.errorChecks.checkErrorReturn(body, rv, ret)) body.require(rv, ret)
        } else if (!ret.isUnit() && !ret.isError()) {
            checker.error(r.loc, "this function must return a value of type ${ret.name()}")
        }
        return tc.nothingT
    }

    private fun loopEntryFacts(loop: Stmt): Facts {
        val assigned = HashSet<String>()
        collectAssigned(loop, assigned)
        val out = Facts()
        val f = scopes.fnState().facts
        for (i in 0 until f.entries.size()) {
            val e = f.entries[i]
            if (e.v.name !in assigned) out.entries.add(e)
        }
        return out
    }

    private fun checkStmt(s: Stmt): Boolean = when (s) {
        is ExprStmt -> body.checkExpr(s.expr, null, false).isNothing()
        is VarDeclStmt -> {
            checkVarDecl(s)
            s.init.type.isNothing()
        }
        is DestructureStmt -> {
            body.tuples.checkDestructure(s)
            s.init.type.isNothing()
        }
        is AssignStmt -> body.assign.checkAssign(s)
        is WhileStmt -> {
            val entry = loopEntryFacts(s)
            scopes.fnState().facts = entry.copy()
            val fl = body.branches.checkCondFlow(s.cond)
            scopes.fnState().facts = fl.t
            scopes.fnState().loops.add(LoopInfo())
            body.branches.checkBody(s.body, null, false)
            val loop = scopes.fnState().loops.pop()
            scopes.fnState().facts = if (loop.hasBreak) entry else fl.f
            val cond = s.cond
            cond.type.isNothing() || (cond is BoolLitExpr && cond.value && !loop.hasBreak)
        }
        is DoWhileStmt -> {
            val entry = loopEntryFacts(s)
            scopes.fnState().facts = entry.copy()
            scopes.fnState().loops.add(LoopInfo())
            scopes.pushScope()
            val b = s.body
            val bt = if (b is BlockExpr) {
                val r = checkBlock(b, null, false, false)
                b.type = r
                r
            } else {
                body.checkExpr(b, null, false)
            }
            if (scopes.fnState().loops[scopes.fnState().loops.size() - 1].hasContinue) scopes.fnState().facts = entry.copy()
            val fl = body.branches.checkCondFlow(s.cond)
            scopes.popScope()
            val loop = scopes.fnState().loops.pop()
            scopes.fnState().facts = if (loop.hasBreak) entry else fl.f
            val cond = s.cond
            val bodyExits = bt.isNothing() && !loop.hasContinue
            !loop.hasBreak && (bodyExits || cond.type.isNothing() || (cond is BoolLitExpr && cond.value))
        }
        is ForStmt -> checkFor(s)
    }

    internal fun checkVarDecl(v: VarDeclStmt) {
        val tn = v.typeNode
        val declared = if (tn != null) checker.resolveType(tn) else null
        val t = body.checkExpr(v.init, declared)
        val varType = if (declared != null) {
            body.require(v.init, declared)
            declared
        } else {
            body.inferDeclType(t, v.loc, "the type of", v.name)
        }
        val sym = checker.newVar(v.name, varType, v.isVal, v.loc)
        if (v.isRef && !varType.isError()) {
            if (!varType.isStruct()) checker.error(v.loc, "'ref var' needs a struct, not ${varType.name()}")
            else if (!body.assign.isMutablePlace(v.init) ||
                body.assign.isOptionalPayload(v.init)) checker.error(startOf(v.init),
                "'ref var' needs a struct that is stored in " +
                "a 'var', a 'var' property, an Array element or a byte view")
            else sym.isRef = true
        }
        v.sym = sym
        scopes.declareLocal(sym)
        if (!sym.boxed && varType.nullable && !t.nullable && (t.isRef() || t.isPrimitiveKind() || t.isParam() ||
            t.isStruct())) scopes.fnState().facts[sym] = tc.nonNull(varType)
    }

    private fun checkFor(f: ForStmt): Boolean {
        var elem = tc.errorT
        val iter = f.iterable
        if (iter is RangeExpr) {
            elem = body.exprs.checkRange(iter, true)
        } else if (iter is MemberExpr && iter.name == "indices" && !iter.safe) {
            val rt = body.checkExpr(iter.receiver)
            iter.mutates = iter.receiver.mutates
            if (rt.isError()) elem = tc.errorT
            else if (rt.isNothing()) elem = tc.nothingT
            else if (rt.nullable) {
                body.nullableReceiverError(iter.nameLoc, rt)
                elem = tc.errorT
            } else if (!rt.isKind(SemTypeKind.Array)) {
                checker.error(iter.nameLoc, "unresolved reference 'indices' on ${rt.name()}")
                elem = tc.errorT
            } else {
                iter.builtin = Builtin.ArrayIndices
                body.allowInlineRef(iter.receiver)
                elem = tc.intT
            }
            iter.type = if (elem.isIntegral()) tc.rangeOf(elem) else elem
        } else {
            val t = body.checkExpr(iter)
            if (t.isError()) elem = tc.errorT
            else if (t.isNothing()) elem = tc.nothingT
            else if (t is ArrayType && !t.nullable) {
                elem = t.elem
                body.allowInlineRef(iter)
            }
            else if (t.isKind(SemTypeKind.Array)) {
                body.nullableReceiverError(startOf(iter), t)
                elem = tc.errorT
            } else if (t.isKind(SemTypeKind.String)) {
                checker.error(startOf(iter), "iterating over a String is not supported yet (there is no Char type)")
                elem = tc.errorT
            } else if (t.isKind(SemTypeKind.Class) && !t.nullable) {
                val c = checker.classOf(t)!!
                val sz = checker.findByArity(c, "size", 0)
                val gt = checker.findByArity(c, "get", 1)
                if (sz != null && sz.params.isEmpty() && body.ensureReturnType(sz,
                    startOf(iter)).isKind(SemTypeKind.Int) &&
                    gt != null && gt.params.size() == 1 && gt.params[0].type.isKind(SemTypeKind.Int)) {
                    body.names.checkFunAccess(sz, startOf(iter))
                    body.names.checkFunAccess(gt, startOf(iter))
                    body.operators.requireOperator(gt, startOf(iter), "iteration")
                    checker.errorChecks.requireInfallible(sz, startOf(iter), "iteration")
                    checker.errorChecks.requireInfallible(gt, startOf(iter), "iteration")
                    val ge = body.ensureReturnType(gt, startOf(iter))
                    if (ge.hasValue()) {
                        f.iterSizeFn = sz
                        f.iterGetFn = gt
                        f.iterOwner = c
                        elem = ge
                    } else {
                        checker.error(startOf(iter), "for loops can only iterate over ranges, arrays, and lists")
                        elem = tc.errorT
                    }
                } else {
                    checker.error(startOf(iter), "for loops can only iterate over ranges and arrays (for now)")
                    elem = tc.errorT
                }
            } else {
                checker.error(startOf(iter), "for loops can only iterate over ranges and arrays (for now)")
                elem = tc.errorT
            }
        }
        val vt = f.varType
        if (vt != null) {
            val declared = checker.resolveType(vt)
            if (body.binaryRules.poisonedPair(declared, elem) == null && declared !== elem) {
                checker.error(vt.loc, "loop variable type ${declared.name()} does not match ${elem.name()}")
            }
        }
        val entry = loopEntryFacts(f)
        scopes.fnState().facts = entry.copy()
        scopes.pushScope()
        val sym = checker.newVar(f.varName, elem, true, f.varLoc)
        f.sym = sym
        scopes.declareLocal(sym)
        scopes.fnState().loops.add(LoopInfo())
        body.branches.checkBody(f.body, null, false)
        scopes.fnState().loops.pop()
        scopes.popScope()
        scopes.fnState().facts = entry
        return elem.isNothing()
    }
}
