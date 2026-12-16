// Conditions, `if` and `when`: the facts that flow into each branch and the
// exhaustiveness of `when`.

import kit.collection.*
import kit.core.*

class BranchChecker(val body: BodyChecker) {
    private val checker: Checker = body.checker
    private val tc: TypeContext = body.checker.prog.types
    private val scopes: BodyScopes = body.scopes

    // The operand of the innermost `!` being checked: it may be an object with `operator fun not`.
    private var negated: Expr? = null

    private fun checkCond(e: Expr) {
        val t = body.checkExpr(e, tc.boolT)
        if (e === negated && body.operators.has(t, "not")) return
        body.require(e, tc.boolT)
    }

    internal fun checkCondFlow(e: Expr): Flow {
        if (e is UnaryExpr && e.op == UnaryOp.Not) {
            negated = e.operand
            val fl = checkCondFlow(e.operand)
            e.mutates = e.operand.mutates
            e.type = body.exprs.checkNotType(e)
            return (fl.f, fl.t)
        }
        if (e is BinaryExpr && (e.op == BinaryOp.AndAnd || e.op == BinaryOp.OrOr)) {
            val isAnd = e.op == BinaryOp.AndAnd
            val l = checkCondFlow(e.lhs)
            body.require(e.lhs, tc.boolT)
            scopes.fnState().facts = if (isAnd) l.t.copy() else l.f.copy()
            val r = checkCondFlow(e.rhs)
            body.require(e.rhs, tc.boolT)
            e.mutates = e.lhs.mutates || e.rhs.mutates
            e.type = logicType(e)
            return if (isAnd) (r.t, checker.intersectFacts(l.f, r.f))
                   else (checker.intersectFacts(l.t, r.t), r.f)
        }
        if (e is ChainExpr) return body.exprs.checkChainFlow(e)
        checkCond(e)
        val ft = scopes.fnState().facts.copy()
        val ff = scopes.fnState().facts.copy()
        if (e is BinaryExpr && isEquality(e.op)) {
            var other: Expr? = null
            if (e.rhs is NullLitExpr) other = e.lhs
            else if (e.lhs is NullLitExpr) other = e.rhs
            val v = if (other != null) body.exprs.localOf(other) else null
            if (v != null) {
                val eq = e.op == BinaryOp.Eq || e.op == BinaryOp.Identical
                checker.narrowNonNull(if (eq) ff else ft, v)
            }
        } else if (e is IsExpr) {
            val v = body.exprs.localOf(e.operand)
            val tt = e.targetType
            if (v != null && tt != null && !tt.isError() && !tt.nullable) {
                checker.narrowFact(if (e.negated) ff else ft, v, tt)
            }
        }
        return (ft, ff)
    }

    private fun logicType(b: BinaryExpr): SemType {
        val lt = b.lhs.type
        val rt = b.rhs.type
        if (lt.isError()) return tc.errorT
        if (lt.isNothing()) return tc.nothingT
        if (rt.isError()) return tc.errorT
        return tc.boolT
    }

    internal fun checkBody(branch: Expr, expected: SemType?, used: Boolean): SemType {
        if (branch is BlockExpr) return body.checkExpr(branch, expected, used)
        scopes.pushScope()
        val t = body.checkExpr(branch, expected, used)
        scopes.popScope()
        return t
    }

    // A `catch` branch `is tt` (written `tn`) on the errors `set`.
    private fun checkCaught(tn: TypeNode, set: SemType, tt: SemType) {
        if (tt.isError()) return
        if (isErrorType(tt) && !errorParamsOf(tt).isEmpty()) return  // rejected by the type test
        if (!isErrorType(tt) || tt.nullable) {
            checker.error(tn.loc, "'catch' branches test error types, not ${tt.name()}")
            return
        }
        // An error parameter may stand for anything.
        for (m in errorMembers(tt)) if (m.isErrorRoot || errorCovers(set, m) || !errorParamsOf(set).isEmpty()) return
        checker.error(tn.loc, "${tt.name()} is not in the error set of this call (${set.name()})")
    }

    internal fun checkIf(e: IfExpr, expected: SemType?, used: Boolean): SemType {
        e.usedAsValue = used
        val fl = checkCondFlow(e.cond)
        scopes.fnState().facts = fl.t
        val tt = checkBody(e.thenBranch, expected, used)
        val thenEnd = scopes.fnState().facts
        scopes.fnState().facts = fl.f
        val eb = e.elseBranch
        val et = if (eb != null) checkBody(eb, expected, used) else null
        val elseEnd = scopes.fnState().facts
        if (tt.isNothing()) scopes.fnState().facts = elseEnd
        else if (et != null && et.isNothing()) scopes.fnState().facts = thenEnd
        else scopes.fnState().facts = checker.intersectFacts(thenEnd, elseEnd)
        e.mutates = e.cond.mutates || e.thenBranch.mutates || (eb != null && eb.mutates)
        if (e.cond.type.isNothing()) return tc.nothingT
        if (!used) return if (et != null && tt.isNothing() && et.isNothing()) tc.nothingT else tc.unitT
        if (et == null) {
            checker.error(e.loc, "'if' must have both main and 'else' branches if used as an expression")
            return tc.errorT
        }
        return body.unify(body.boxBranch(e.thenBranch, tt, expected), body.boxBranch(eb!!, et, expected), e.loc, "'if'")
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
        if (s in covered) return true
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

    internal fun checkWhen(e: WhenExpr, expected: SemType?, used: Boolean): SemType =
        checkWhen(e, expected, used, null)

    // The `catch` block `e` of a call giving `ok`: a `when` on `ex` that must be
    // exhaustive, whose branches give an `ok` or diverge. Nothing if they all do.
    private var catchAll = false

    // `knownErrors` is false if the errors to catch could not be told.
    internal fun checkCatch(e: WhenExpr, ok: SemType, used: Boolean, knownErrors: Boolean): SemType {
        catchAll = !knownErrors
        e.type = checkWhen(e, ok, used && ok.hasValue(), ok)  // not through `checkExpr`
        return e.type
    }

    private fun checkWhen(e: WhenExpr, expected: SemType?, used: Boolean, catchOk: SemType?): SemType {
        val lenient = catchOk != null && catchAll  // already reported
        catchAll = false
        e.usedAsValue = used
        scopes.pushScope()
        var subject: SemType? = null
        var subjectLocal: VarSym? = null
        val sv = e.subjectVar
        val se = e.subject
        if (sv != null) {
            body.stmts.checkVarDecl(sv)
            subject = if (sv.sym != null) sv.sym!!.type else tc.errorT
            subjectLocal = sv.sym
            e.mutates = sv.init.mutates
        } else if (se != null) {
            subject = body.checkExpr(se)
            subjectLocal = body.exprs.localOf(se)
            e.mutates = se.mutates
        }
        // As for `is`: a local narrowed from a box to its value is tested through the box.
        var testSubject = subject
        if (subject != null && subjectLocal != null && !subject.nullable && checker.boxes(subject, subjectLocal.type)) {
            testSubject = subjectLocal.type
            e.testBox = subjectLocal
        }
        var hasElse = false
        var hasTrue = false
        var hasFalse = false
        var coveredNull = false
        val coveredEnums = HashSet<Int>()
        val coveredSealed = HashSet<ClassSym>()
        // Error subjects: the errors the branches so far take.
        val errorSubject: SemType? = if (subject != null && isErrorType(subject)) tc.nonNull(subject) else null
        val coveredErrors = ArrayList<ClassSym>()
        var subjectCls: ClassSym? = null
        if (subject != null && subject is ClassType) subjectCls = subject.cls
        val isEnumSub = subjectCls != null && subjectCls.isEnum
        val isSealedSub = subjectCls != null && subjectCls.isSealed
        val isObjectSub = subjectCls != null && subjectCls.isObject()
        val isClosedSub = isSealedSub || isObjectSub
        var result: SemType? = null
        var allNothing = true
        var next = scopes.fnState().facts.copy()
        var joined: Facts? = null

        for (i in 0 until e.branches.size()) {
            val br = e.branches[i]
            scopes.fnState().facts = next.copy()
            if (br.isElse) {
                if (hasElse) checker.error(br.loc, "'when' can have only one 'else' branch")
                else if (i + 1 != e.branches.size()) checker.error(br.loc, "'else' must be the last branch of 'when'")
                hasElse = true
            }
            var bodyFacts: Facts? = null
            for (c in br.conds) {
                if (c.kind == WhenCondKind.Is || c.kind == WhenCondKind.NotIs) {
                    val tt = checker.resolveTestType(c.typeTarget!!, testSubject)
                    c.resolvedType = tt
                    if (testSubject != null && (catchOk == null || isErrorType(tt))) {  // else: `checkCaught`
                        body.exprs.checkTypeTest("is", c.typeTarget!!.loc, c.typeTarget!!.loc, testSubject, tt)
                    }
                    val condTrue = scopes.fnState().facts.copy()
                    if (subjectLocal != null && !tt.isError() && !tt.nullable) {
                        if (c.kind == WhenCondKind.Is) checker.narrowFact(condTrue, subjectLocal, tt)
                        else checker.narrowFact(scopes.fnState().facts, subjectLocal, tt)
                    }
                    if (c.kind == WhenCondKind.Is && isClosedSub && tt.isKind(SemTypeKind.Class) && !tt.nullable) {
                        coveredSealed.add((tt as ClassType).cls)
                    }
                    if (catchOk != null) checkCaught(c.typeTarget!!, errorSubject!!, tt)
                    if (c.kind == WhenCondKind.Is && errorSubject != null && isErrorType(tt))
                        coveredErrors.addAll(errorMembers(tt))
                    bodyFacts = if (bodyFacts != null) checker.intersectFacts(bodyFacts, condTrue) else condTrue
                } else if (c.kind != WhenCondKind.Value) {
                    val ce = c.expr!!
                    if (subject == null) {
                        body.checkExpr(ce)
                        checker.error(br.loc, "'in' conditions require a 'when' subject")
                    } else if (ce !is RangeExpr) {
                        body.operators.whenContains(c, subject)
                    } else {
                        val elem = body.exprs.checkRange(ce, false)
                        if (body.binaryRules.poisonedPair(elem, subject) == null && elem !== subject)
                            checker.error(startOf(ce), "incompatible types: ${subject.name()} subject and " +
                                "${ce.type.name()} condition")
                    }
                    bodyFacts = if (bodyFacts != null) checker.intersectFacts(bodyFacts,
                        scopes.fnState().facts.copy()) else scopes.fnState().facts.copy()
                    e.mutates = e.mutates || ce.mutates
                } else if (subject != null) {
                    val ce = c.expr!!
                    val t = body.exprs.checkLiteralOperand(ce, subject)
                    val compat = t === subject ||
                        (subject.isValueOptional() && (t.isKind(SemTypeKind.Null) || t === tc.nonNull(subject))) ||
                        (subject.isKind(SemTypeKind.String) &&
                         (t.isKind(SemTypeKind.String) || (subject.nullable && t.isKind(SemTypeKind.Null)))) ||
                        (subject.isKind(SemTypeKind.Class) && (checker.assignable(t, subject) ||
                            checker.assignable(subject, t))) ||
                        (subject.isKind(SemTypeKind.Any) && subject.nullable && t.isKind(SemTypeKind.Null))
                    val anyRefs = subject.isRef() && t.isRef()  // unrelated: unequal
                    // `Obj ->` is an identity test, like `is Obj`, whatever `equals` says.
                    val obj = if (anyRefs) objectOf(ce) else null
                    if (anyRefs && obj == null && !t.isKind(SemTypeKind.Null)) {
                        c.equality = checker.equalityOf(tc.nonNull(subject), tc.nonNull(t))
                    }
                    if (body.binaryRules.poisonedPair(t, subject) == null && !compat && !anyRefs)
                        checker.error(startOf(ce), "incompatible types: ${subject.name()} subject and ${t.name()} " +
                            "condition")
                    if (ce is BoolLitExpr && subject.isKind(SemTypeKind.Boolean)) {
                        if (ce.value) hasTrue = true else hasFalse = true
                    }
                    val condTrue = scopes.fnState().facts.copy()
                    if (obj != null) {
                        if (errorSubject != null && obj.isErrorType()) coveredErrors.add(obj)
                        if (isClosedSub) coveredSealed.add(obj)
                        if (subjectLocal != null && checker.assignable(obj.type, tc.nonNull(subject)))
                            checker.narrowFact(condTrue, subjectLocal, obj.type)
                    }
                    if (ce is NullLitExpr) {
                        coveredNull = true
                        if (subjectLocal != null) {
                            checker.narrowNonNull(scopes.fnState().facts, subjectLocal)
                            checker.narrowNonNull(condTrue, subjectLocal)
                        }
                    } else if (isEnumSub && ce is MemberExpr) {
                        val eg = ce.enumRef
                        if (eg != null && eg.owner === subjectCls && !eg.isEntries()) {
                            coveredEnums.add(eg.ordinal)
                        }
                    }
                    bodyFacts = if (bodyFacts != null) checker.intersectFacts(bodyFacts, condTrue) else condTrue
                    e.mutates = e.mutates || ce.mutates
                } else {
                    val ce = c.expr!!
                    val fl = checkCondFlow(ce)
                    bodyFacts = if (bodyFacts != null) checker.intersectFacts(bodyFacts, fl.t) else fl.t
                    scopes.fnState().facts = fl.f
                    e.mutates = e.mutates || ce.mutates
                }
            }
            next = scopes.fnState().facts.copy()
            if (bodyFacts != null) scopes.fnState().facts = bodyFacts
            var bt = checkBody(br.body, expected, used)
            if (used) bt = body.boxBranch(br.body, bt, expected)
            if (used && catchOk != null && !bt.isNothing()) body.require(br.body, catchOk)
            if (!bt.isNothing()) {
                val jf = joined
                joined = if (jf != null) checker.intersectFacts(jf,
                    scopes.fnState().facts) else scopes.fnState().facts.copy()
                allNothing = false
            }
            e.mutates = e.mutates || br.body.mutates
            if (used && catchOk == null) {
                val r = result
                result = if (r != null) body.unify(r, bt, br.loc, "'when'") else bt
            }
        }
        scopes.popScope()

        val enumExh = isEnumSub && coveredEnums.size() == subjectCls!!.enumEntries.size() && (!subject!!.nullable ||
            coveredNull)
        val sealedExh = isClosedSub && isSealedCovered(subjectCls!!, coveredSealed) && (!subject!!.nullable ||
            coveredNull)
        var uncaught = ""
        var errorExh = errorSubject != null && (!subject!!.nullable || coveredNull)
        if (errorSubject != null) {
            val sb = StringBuilder()
            for (m in errorMembers(errorSubject)) {
                var covered = false
                for (cov in coveredErrors) if (cov === m || cov.isErrorRoot) covered = true
                if (covered) continue
                if (sb.length > 0) sb.append(", ")
                sb.append(m.prettyName())
                errorExh = false
            }
            // Only 'is Error' takes whatever an error parameter stands for.
            var any = false
            for (cov in coveredErrors) if (cov.isErrorRoot) any = true
            for (p in errorParamsOf(errorSubject)) {
                if (any) continue
                if (sb.length > 0) sb.append(", ")
                sb.append(p.name)
                errorExh = false
            }
            uncaught = sb.toString()
        }
        val exhaustive = hasElse || (hasTrue && hasFalse) || enumExh || sealedExh || errorExh || lenient
        if (!exhaustive) {
            val jf = joined
            joined = if (jf != null) checker.intersectFacts(jf, next) else next
        }
        scopes.fnState().facts = joined ?: next
        if (catchOk != null) {
            if (!exhaustive) checker.error(e.loc, "'catch' does not handle $uncaught; add 'is' branches or 'else'")
            return if (allNothing && !e.branches.isEmpty()) tc.nothingT else catchOk
        }
        if (!used) return if (exhaustive && allNothing && !e.branches.isEmpty()) tc.nothingT else tc.unitT
        if (!exhaustive) {
            checker.error(e.loc, "'when' expression must be exhaustive; add an 'else' branch")
            return tc.errorT
        }
        return result ?: tc.unitT
    }
}

// The object `e` names (`Obj`, `pkg.Obj`), or null.
internal fun objectOf(e: Expr): ClassSym? = when (e) {
    is NameExpr -> e.objectRef
    is MemberExpr -> e.qualified?.objectRef
    else -> null
}
