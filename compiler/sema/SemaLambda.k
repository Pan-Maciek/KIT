// Lambda expressions.

import kit.collection.*
import kit.core.*

class LambdaChecker(val body: BodyChecker) {
    private val checker: Checker = body.checker
    private val tc: TypeContext = body.checker.prog.types
    private val scopes: BodyScopes = body.scopes

    internal fun checkLambda(lam: LambdaExpr, expected: SemType?): SemType {
        var expFunc: FuncType? = null
        if (expected != null && !expected.isError() && !expected.isNothing()) {
            val eb = tc.nonNull(expected)
            if (eb is FuncType) expFunc = eb
        }
        val expParams = if (expFunc != null) expFunc.params else null
        val expRet = if (expFunc != null) expFunc.ret else null
        val expErrors = if (expFunc != null) expFunc.errors else null
        return checkLambdaRaw(lam, expParams, expRet, expErrors, false)
    }

    // `expErrors`: the error type of the expected function type, if it is fallible.
    // `inferErrors`: it is fallible with an error parameter to infer, so the
    // errors are those of the body (possibly none).
    internal fun checkLambdaRaw(
        lam: LambdaExpr, expParams: ArrayList<SemType>?, expRet: SemType?, expErrors: SemType?,
        inferErrors: Boolean
    ): SemType {
        val saved = scopes.fnState()
        val st = FnState(saved.fn)
        st.parent = saved
        st.lambda = lam
        st.expectedRet = expRet
        if (expErrors != null || inferErrors) st.errs = FunErrors(expErrors)
        st.ctorInitialized = saved.ctorInitialized
        st.globalInitialized = saved.globalInitialized
        for (fi in 0 until saved.facts.entries.size()) {
            val fe = saved.facts.entries[fi]
            if (fe.v.isVal) st.facts.entries.add(fe)
        }
        scopes.enter(st)
        scopes.pushScope()

        val paramTypes = ArrayList<SemType>()
        if (!lam.hasArrow) {
            if (expParams != null) {
                if (expParams.size() > 1) {
                    checker.error(lam.loc, "expected ${expParams.size()} parameters for lambda; add a parameter list")
                    scopes.popScope()
                    scopes.leave(saved)
                    return tc.errorT
                }
                if (expParams.size() == 1) {
                    val sym = checker.newVar("it", expParams[0], true, lam.loc)
                    lam.paramSyms.add(sym)
                    paramTypes.add(expParams[0])
                    scopes.declareLocal(sym)
                }
            }
        } else {
            if (expParams != null && lam.params.size() != expParams.size()) {
                checker.error(lam.loc, "lambda has ${lam.params.size()} " +
                    "parameter${if (lam.params.size() == 1) "" else "s"}, expected ${expParams.size()}")
                scopes.popScope()
                scopes.leave(saved)
                return tc.errorT
            }
            for (i in 0 until lam.params.size()) {
                val lp = lam.params[i]
                var pt = tc.errorT
                val tn = lp.typeNode
                if (tn != null) {
                    pt = checker.resolveType(tn)
                    if (pt.isUnit() || pt.isNothing()) {
                        checker.error(tn.loc, "parameters of type ${pt.name()} are not supported")
                        pt = tc.errorT
                    } else if (expParams != null && i < expParams.size() && !pt.isError() &&
                               !expParams[i].isError() && pt !== expParams[i]) {
                        checker.error(lp.loc, "expected parameter of type ${expParams[i].name()}, found ${pt.name()}")
                    }
                    if (pt.isError() && expParams != null && i < expParams.size()) pt = expParams[i]
                } else if (expParams != null && i < expParams.size()) {
                    pt = expParams[i]
                } else {
                    checker.error(lp.loc, "cannot infer type for lambda parameter '${lp.name}'; add a type annotation")
                }
                val sym = checker.newVar(lp.name, pt, true, lp.loc)
                lam.paramSyms.add(sym)
                paramTypes.add(pt)
                if (lp.name != "_") scopes.declareLocal(sym)
            }
        }

        val bodyRet = if (expRet != null && expRet.isUnit()) {
            body.stmts.checkBlock(lam.body, null, false, false)
        } else {
            body.stmts.checkBlock(lam.body, expRet, true, false)
        }
        lam.body.type = bodyRet
        lam.mutates = true

        var finalRet = tc.errorT
        if (expRet != null) {
            if (!expRet.isError() && !expRet.isUnit() && !bodyRet.isNothing() && !bodyRet.isError()) {
                val last = if (!lam.body.stmts.isEmpty() && lam.body.stmts.last() is ExprStmt)
                    (lam.body.stmts.last() as ExprStmt).expr else null
                if (last != null && checker.errorChecks.checkErrorReturn(body, last, expRet)) {
                    // goes out on the error channel
                } else if ((checker.boxes(bodyRet, expRet) || checker.adapts(bodyRet, expRet)) && last != null) {
                    body.require(last, expRet)
                    lam.body.type = last.type  // computed from the value before the conversion
                } else if (!checker.assignable(bodyRet, expRet)) {
                    val errLoc = if (!lam.body.stmts.isEmpty() && lam.body.stmts.last() is ExprStmt)
                                     startOf((lam.body.stmts.last() as ExprStmt).expr)
                                 else lam.body.rbrace
                    if (bodyRet.isKind(SemTypeKind.Null))
                        checker.error(errLoc, "null cannot be a value of the non-null type ${expRet.name()}")
                    else
                        checker.error(errLoc, "type mismatch: expected ${expRet.name()}, found ${bodyRet.name()}")
                }
            }
            finalRet = expRet
        } else if (bodyRet.isNothing()) {
            val ir = st.inferredRet
            finalRet = if (ir != null) {
                if (ir.isKind(SemTypeKind.Null)) body.inferDeclType(ir, lam.loc, "the return type of", "lambda")
                else ir
            } else {
                tc.nothingT
            }
        } else {
            val ir = st.inferredRet
            if (ir != null) {
                finalRet = body.unify(ir, bodyRet, lam.body.rbrace, "lambda return")
            } else {
                finalRet = body.inferDeclType(bodyRet, lam.loc, "the return type of", "lambda")
            }
        }

        scopes.popScope()
        scopes.leave(saved)
        if (finalRet.isError()) return tc.errorT
        for (pt in paramTypes) if (pt.isError()) return tc.errorT
        var errors = expErrors
        val inferred = st.errs
        if (inferErrors && inferred != null) {
            errors = tc.erasedUnion(checker.prog.errorClass!!, inferred.own, inferred.ownParams)
        }
        return tc.funcType(paramTypes, finalRet, errors)
    }
}
