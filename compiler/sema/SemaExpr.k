import kit.core.*

internal fun isPlainIntLit(e: Expr): Boolean = e is IntLitExpr && !e.longSuffix

// Expressions: literals, operators, indexing, null handling, type tests and
// ranges.

class ExprChecker(val body: BodyChecker) {
    private val checker: Checker = body.checker
    private val tc: TypeContext = body.checker.prog.types
    private val scopes: BodyScopes = body.scopes
    // Set while a plain integer literal is checked against a Double operand.
    private var allowIntToDouble: Boolean = false

    internal fun localOf(e: Expr): VarSym? = if (e is NameExpr) e.sym else null

    internal fun checkNotType(u: UnaryExpr): SemType {
        val operand = u.operand.type
        if (!operand.isError() && !operand.isNothing() && body.operators.has(operand, "not"))
            return body.operators.unary(u, "not")
        val t = u.operand.type
        if (t.isError()) return tc.errorT
        if (t.isNothing()) return tc.nothingT
        if (!t.isKind(SemTypeKind.Boolean)) {
            checker.error(u.loc, "operator '!' cannot be applied to ${t.name()}")
            return tc.errorT
        }
        return t
    }

    internal fun checkLiteralOperand(e: Expr, other: SemType?): SemType {
        if (isPlainIntLit(e) && other != null && other.isKind(SemTypeKind.Double)) {
            allowIntToDouble = true
            val t = body.checkExpr(e, other)
            allowIntToDouble = false
            return t
        }
        val hint = if (other != null && (other.isNumeric() || other.isNarrowInt() ||
            (e is TupleExpr && tupleClass(other) != null))) other else null
        return body.checkExpr(e, hint)
    }

    private fun checkOperands(lhs: Expr, rhs: Expr): (lhs: SemType, rhs: SemType) {
        if (isPlainIntLit(lhs) && !isPlainIntLit(rhs)) {
            val rt = body.checkExpr(rhs)
            val lt = checkLiteralOperand(lhs, rt)
            return (lt, rt)
        }
        if (lhs is TupleExpr && rhs !is TupleExpr) {
            val rt = body.checkExpr(rhs)
            return (checkLiteralOperand(lhs, rt), rt)
        }
        val lt = body.checkExpr(lhs)
        val rt = checkLiteralOperand(rhs, lt)
        return (lt, rt)
    }

    internal fun checkIntLit(lit: IntLitExpr, nullableExpected: SemType?): SemType {
        val mag = lit.magnitude
        val expected = if (nullableExpected != null) tc.nonNull(nullableExpected) else null
        val limit32 = if (lit.negative) 2147483648L else 2147483647L
        val limit64 = if (lit.negative) -9223372036854775807L - 1L else 9223372036854775807L
        if (lit.unsignedSuffix) {
            if (lit.negative) {
                checker.error(lit.loc, "unary operator cannot be applied to an unsigned literal")
                return tc.errorT
            }
            if (lit.longSuffix) return tc.ulongT
            if (expected != null && !expected.nullable && expected.isUnsigned()) return sizedIntLit(lit, expected)
            return if (mag.toULong() > 4294967295uL) tc.ulongT else tc.uintT
        }
        if (lit.longSuffix) {
            if (mag.toULong() > limit64.toULong()) {
                checker.error(lit.loc, "integer literal ${intLitText(lit)} is out of range for Long")
                return tc.errorT
            }
            return tc.longT
        }
        if (expected != null && expected.isKind(SemTypeKind.Double) && allowIntToDouble) return tc.doubleT
        if (expected != null && !expected.nullable && (expected.isNarrowInt() || expected.isUnsigned()))
            return sizedIntLit(lit, expected)
        val wantLong = expected != null && expected.isKind(SemTypeKind.Long)
        val wantInt = expected != null && expected.isKind(SemTypeKind.Int)
        if (!wantLong && mag.toULong() <= limit32.toULong()) return tc.intT
        if (wantInt) {
            checker.error(lit.loc, "integer literal ${intLitText(lit)} is out of range for Int")
            return tc.errorT
        }
        if (mag.toULong() > limit64.toULong()) {
            checker.error(lit.loc, "integer literal ${intLitText(lit)} is out of range for Long")
            return tc.errorT
        }
        return tc.longT
    }

    // A literal where a narrow or unsigned integer type is expected.
    private fun sizedIntLit(lit: IntLitExpr, expected: SemType): SemType {
        // The largest magnitude, as an unsigned value, of each sign.
        val max = when (expected.kind) {
            SemTypeKind.Byte -> if (lit.negative) 128L else 127L
            SemTypeKind.Short -> if (lit.negative) 32768L else 32767L
            SemTypeKind.UByte -> if (lit.negative) 0L else 255L
            SemTypeKind.UShort -> if (lit.negative) 0L else 65535L
            SemTypeKind.UInt -> if (lit.negative) 0L else 4294967295L
            else -> if (lit.negative) 0L else -1L
        }
        if (lit.magnitude.toULong() > max.toULong()) {
            checker.error(lit.loc, "integer literal ${intLitText(lit)} is out of range for ${expected.name()}")
            return tc.errorT
        }
        return expected
    }

    internal fun checkUnary(u: UnaryExpr, expected: SemType?): SemType {
        if (u.op == UnaryOp.Not) {
            body.checkExpr(u.operand, tc.boolT)
            u.mutates = u.operand.mutates
            return checkNotType(u)
        }
        val t = body.checkExpr(u.operand, expected)
        u.mutates = u.operand.mutates
        if (t.isError()) return tc.errorT
        if (t.isNothing()) return tc.nothingT
        val name = if (u.op == UnaryOp.Neg) "unaryMinus" else "unaryPlus"
        if (body.operators.has(t, name)) return body.operators.unary(u, name)
        if (!t.isNumeric() || (u.op == UnaryOp.Neg && t.isUnsigned())) {
            checker.error(u.loc, "unary operator cannot be applied to ${t.name()}")
            return tc.errorT
        }
        return t
    }

    internal fun checkBinary(b: BinaryExpr): SemType {
        if (b.op == BinaryOp.AndAnd || b.op == BinaryOp.OrOr) {
            val fl = body.branches.checkCondFlow(b)
            scopes.fnState().facts = checker.intersectFacts(fl.t, fl.f)
            return b.type
        }
        if (b.op == BinaryOp.In || b.op == BinaryOp.NotIn) {
            val r = b.rhs
            if (r !is RangeExpr) return body.operators.contains(b)
            val lt = body.checkExpr(b.lhs)
            val elem = checkRange(r, false)
            b.mutates = b.lhs.mutates || b.rhs.mutates
            val p = body.binaryRules.poisonedPair(lt, elem)
            if (p != null) return p
            if (lt !== elem) {
                checker.error(b.loc, "operator '${binOpText(b.op)}' cannot be applied to ${lt.name()} and " +
                    "${r.type.name()}")
                return tc.errorT
            }
            return tc.boolT
        }

        val name = binaryOperatorName(b.op)
        if (name != null && !isPlainIntLit(b.lhs) && b.lhs !is TupleExpr) {
            val lt = body.checkExpr(b.lhs)
            if (body.operators.overloads(b.op, lt)) return body.operators.binary(b, name)
            val rt = checkLiteralOperand(b.rhs, lt)
            b.mutates = b.lhs.mutates || b.rhs.mutates
            return body.binaryRules.resultType(b, lt, rt)
        }
        val (lt, rt) = checkOperands(b.lhs, b.rhs)
        b.mutates = b.lhs.mutates || b.rhs.mutates
        return body.binaryRules.resultType(b, lt, rt)
    }

    internal fun checkChain(e: ChainExpr): SemType {
        val fl = body.branches.checkCondFlow(e)
        scopes.fnState().facts = checker.intersectFacts(fl.t, fl.f)
        return e.type
    }

    // As `a < b && b < c`, with `b` checked once. Only the first two operands are
    // sure to run, so what later ones prove holds only when the chain is true.
    internal fun checkChainFlow(e: ChainExpr): Flow {
        val n = e.operands.size()
        // Plain literals take their type from the first other operand.
        var anchor = 0
        while (anchor < n && isPlainIntLit(e.operands[anchor])) anchor++
        if (anchor == n) anchor = 0
        var anchorType: SemType? = null
        var sure = scopes.fnState().facts.copy()
        for (i in 0 until n) {
            val x = e.operands[i]
            if (i == anchor) anchorType = body.checkExpr(x)
            else if (i > anchor || !isPlainIntLit(x)) checkLiteralOperand(x, anchorType)
            if (i == 1) sure = scopes.fnState().facts.copy()
        }
        for (i in 0 until anchor) {
            if (isPlainIntLit(e.operands[i])) checkLiteralOperand(e.operands[i], anchorType)
        }

        var mutates = false
        for (x in e.operands) mutates = mutates || x.mutates
        e.mutates = mutates

        val upward = isUpward(e.ops[0])
        var failed = false
        for (i in 0 until e.ops.size()) {
            val op = e.ops[i]
            val a = e.operands[i]
            val b = e.operands[i + 1]
            if (isUpward(op) != upward) {
                checker.error(e.opLocs[i], "cannot mix '${binOpText(e.ops[0])}' and '${binOpText(op)}' " +
                    "in a comparison chain; join two comparisons with '&&'")
                failed = true
                break
            }
            if (body.operators.overloads(op, a.type)) {
                if (!body.operators.chainLink(e, i)) failed = true
                continue
            }
            val link = BinaryExpr(e.opLocs[i], op, a, b)
            if (body.binaryRules.resultType(link, a.type, b.type).isError()) failed = true
            e.calls.add(null)
        }
        if (failed) e.type = tc.errorT
        else if (e.operands[0].type.isNothing() || e.operands[1].type.isNothing()) e.type = tc.nothingT
        else e.type = tc.boolT

        val all = scopes.fnState().facts.copy()
        return (all, checker.intersectFacts(sure, all))
    }

    private fun isUpward(op: BinaryOp): Boolean = op == BinaryOp.Lt || op == BinaryOp.Le

    internal fun checkIndex(x: IndexExpr, expected: SemType?): SemType {
        val tt = body.checkExpr(x.target)
        if (tt.isError() || tt.isNothing() || tt.nullable) {
            skipIndices(x)
            if (tt.isError()) return tc.errorT
            if (tt.isNothing()) return tc.nothingT
            body.nullableReceiverError(x.loc, tt)
            return tc.errorT
        }
        if (tt.isKind(SemTypeKind.String)) {
            skipIndices(x)
            checker.error(x.loc, "indexing a String is not supported yet (there is no Char type)")
            return tc.errorT
        }
        if (tt is ArrayType) {
            body.allowInlineRef(x.target)
            if (!body.operators.oneIndex(x, tt)) return tc.errorT
            val index = x.args[0]
            val it = body.checkExpr(index, tc.intT)
            x.mutates = x.target.mutates || index.mutates
            val p = body.binaryRules.poisonedPair(tt, it)
            if (p != null) return p
            if (!body.require(index, tc.intT)) return tc.errorT
            return tt.elem
        }
        if (body.operators.has(tt, "get")) {
            val call = body.operators.call(x.loc, x.target, "get", x.args, expected, "indexing")
            x.getCall = call
            x.mutates = call.mutates
            return call.type
        }
        skipIndices(x)
        checker.error(x.loc, "a value of type ${tt.name()} cannot be indexed")
        return tc.errorT
    }

    private fun skipIndices(x: IndexExpr) {
        x.mutates = x.target.mutates
        for (i in x.args) {
            body.checkExpr(i)
            x.mutates = x.mutates || i.mutates
        }
    }

    internal fun checkNotNull(e: NotNullExpr, expected: SemType?): SemType {
        val t = body.checkExpr(e.operand, if (expected != null) tc.nullable(expected) else null)
        e.mutates = e.operand.mutates
        if (t.isError()) return tc.errorT
        if (t.isNothing()) return tc.nothingT
        if (t.isKind(SemTypeKind.Null)) return tc.nothingT
        val v = localOf(e.operand)
        if (v != null) checker.narrowNonNull(scopes.fnState().facts, v)
        return tc.nonNull(t)
    }

    internal fun checkElvis(e: ElvisExpr, expected: SemType?): SemType {
        var lt = body.checkExpr(e.lhs, if (expected != null) tc.nullable(expected) else null)
        // An `Int?` or `P?` where `Any` is wanted is boxed first, keeping null.
        // (Also when a smart cast has made it non-null.)
        if (expected != null && !lt.isKind(SemTypeKind.Null) && checker.boxes(tc.nonNull(lt), expected)) {
            body.require(e.lhs, if (lt.nullable) tc.nullable(expected) else expected)
            lt = e.lhs.type
        }
        val afterLhs = scopes.fnState().facts.copy()
        val hint = if (expected != null) expected
            else if (lt.isRef() || lt.isPrimitiveKind() || lt.kind == SemTypeKind.Struct) tc.nonNull(lt) else null
        val rt = body.checkExpr(e.rhs, hint)
        e.mutates = e.lhs.mutates || e.rhs.mutates
        if (rt.isNothing()) {
            scopes.fnState().facts = afterLhs
            val v = localOf(e.lhs)
            if (v != null) checker.narrowNonNull(scopes.fnState().facts, v)
        } else {
            scopes.fnState().facts = checker.intersectFacts(afterLhs, scopes.fnState().facts)
        }
        if (lt.isError() || rt.isError()) return tc.errorT
        if (lt.isNothing()) return lt
        if (lt.isKind(SemTypeKind.Null)) return rt
        return body.unify(tc.nonNull(lt), body.boxBranch(e.rhs, rt, hint), e.loc, "'?:'")
    }

    // `is` and `as` test the box, so a struct smart cast is taken back.
    private fun checkBoxOperand(operand: Expr): SemType {
        val t = body.checkExpr(operand)
        val v = localOf(operand)
        if (t.nullable || v == null || !checker.boxes(t, v.type)) return t
        operand.type = v.type
        return v.type
    }

    // Rejects a type test `kw` (`is` or `as`) of a value of type `ot` against `tt`,
    // returning the poisoned result type; null when the test is valid.
    // `is`, `as` and `when` branches share it.
    internal fun checkTypeTest(kw: String, loc: SourceLoc, targetLoc: SourceLoc, ot: SemType, tt: SemType): SemType? {
        val p = body.binaryRules.poisonedPair(ot, tt)
        if (p != null) return p
        if (!ot.isRef()) {
            checker.error(loc, "'${kw}' requires a reference operand, found ${ot.name()}")
            return tc.errorT
        }
        if (!tt.nullable && (tt.kind == SemTypeKind.Struct || tt.isPrimitiveKind())) {  // the box is tested
            if (!checker.boxes(tt, ot)) {
                checker.error(loc, "incompatible types: ${ot.name()} is never ${tt.name()}")
                return tc.errorT
            }
        } else if (!tt.isRef() || tt.isKind(SemTypeKind.Null)) {
            checker.error(targetLoc, "'${kw}' target must be a reference type, found ${tt.name()}")
            return tc.errorT
        }
        if (tt is ClassType) {
            val es = tt.errors
            if (es != null && (es.isEmpty() || !tt.errorParams.isEmpty())) {
                checker.error(targetLoc, "'${kw}' cannot test for '${tt.name()}': error parameters are not known " +
                    "at run time")
                return tc.errorT
            }
        }
        val unknown = checker.typeRes.undeterminedErrorArg(ot, tt)
        if (unknown != null) {
            checker.error(targetLoc, "'${kw}' cannot test the type argument for error parameter '$unknown', which " +
                "'${ot.name()}' does not determine; write 'Error' for it")
            return tc.errorT
        }
        return null
    }

    internal fun checkIs(e: IsExpr): SemType {
        val ot = checkBoxOperand(e.operand)
        e.mutates = e.operand.mutates
        val tt = checker.resolveTestType(e.target, ot)
        e.targetType = tt
        val p = checkTypeTest("is", e.loc, e.target.loc, ot, tt)
        if (p != null) return p
        return tc.boolT
    }

    internal fun checkCast(e: CastExpr): SemType {
        val ot = checkBoxOperand(e.operand)
        e.mutates = e.operand.mutates
        val tt = checker.resolveTestType(e.target, ot)
        e.targetType = tt
        val p = checkTypeTest("as", e.loc, e.target.loc, ot, tt)
        if (p != null) return p
        if (tt is ClassType && tt.errors != null) {
            checker.error(e.target.loc, "cannot cast to an error set; test it with 'is'")
            return tc.errorT
        }
        if (!e.safe && !tt.nullable) {
            val v = localOf(e.operand)
            if (v != null) checker.narrowFact(scopes.fnState().facts, v, tt)
        }
        return if (e.safe) tc.nullable(tt) else tt
    }

    private fun isRangeElem(t: SemType): Boolean = t.isIntegral() || t.isKind(SemTypeKind.Char)

    internal fun checkRange(r: RangeExpr, allowStep: Boolean): SemType {
        val (st, et) = checkOperands(r.start, r.end)
        r.mutates = r.start.mutates || r.end.mutates
        var elem = tc.errorT
        val p = body.binaryRules.poisonedPair(st, et)
        if (p != null) {
            elem = p
        } else if (st !== et || !isRangeElem(st)) {
            checker.error(r.loc, "range bounds must both be Int, UInt, Long, ULong or Char")
            elem = tc.errorT
        } else {
            elem = st
        }
        val stepExpr = r.step
        if (stepExpr != null) {
            val stepWant = if (elem.isKind(SemTypeKind.Char)) tc.intT else if (elem.isIntegral()) elem else null
            val stt = body.checkExpr(stepExpr, stepWant)
            r.mutates = r.mutates || stepExpr.mutates
            if (!allowStep) {
                checker.error(startOf(stepExpr), "'in' checks on stepped progressions are not supported")
                elem = tc.errorT
            } else if (stepWant != null && !body.require(stepExpr, stepWant)) {
                elem = tc.errorT
            } else if (stepExpr is IntLitExpr && !stt.isError() && (stepExpr.negative || stepExpr.magnitude == 0L)) {
                checker.error(stepExpr.loc, "step must be positive")
                elem = tc.errorT
            } else if (stt.isNothing() && !elem.isError()) {
                elem = tc.nothingT
            }
        }
        r.type = if (isRangeElem(elem)) tc.rangeOf(elem) else elem
        return elem
    }

    // Inferring a declaration's type does not take the conversion of the use site.
    fun suspendIntToDouble(): Boolean {
        val saved = allowIntToDouble
        allowIntToDouble = false
        return saved
    }

    fun restoreIntToDouble(saved: Boolean) {
        allowIntToDouble = saved
    }
}

private fun intLitText(lit: IntLitExpr): String =
    (if (lit.negative) "-" else "") + stringOf(lit.magnitude.toULong())
