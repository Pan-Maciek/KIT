// Binary-operator classification and operand type rules.

import kit.core.*

internal fun binOpText(op: BinaryOp): String = when (op) {
    BinaryOp.Add -> "+"
    BinaryOp.Sub -> "-"
    BinaryOp.Mul -> "*"
    BinaryOp.Div -> "/"
    BinaryOp.Rem -> "%"
    BinaryOp.Eq -> "=="
    BinaryOp.Ne -> "!="
    BinaryOp.Lt -> "<"
    BinaryOp.Le -> "<="
    BinaryOp.Gt -> ">"
    BinaryOp.Ge -> ">="
    BinaryOp.AndAnd -> "&&"
    BinaryOp.OrOr -> "||"
    BinaryOp.In -> "in"
    BinaryOp.NotIn -> "!in"
    BinaryOp.Identical -> "==="
    BinaryOp.NotIdentical -> "!=="
}

private fun isArith(op: BinaryOp): Boolean =
    op == BinaryOp.Add || op == BinaryOp.Sub || op == BinaryOp.Mul || op == BinaryOp.Div || op == BinaryOp.Rem

private fun isCompare(op: BinaryOp): Boolean =
    op == BinaryOp.Lt || op == BinaryOp.Le || op == BinaryOp.Gt || op == BinaryOp.Ge

internal fun isEquality(op: BinaryOp): Boolean =
    op == BinaryOp.Eq || op == BinaryOp.Ne || op == BinaryOp.Identical || op == BinaryOp.NotIdentical

class BinaryOpTypeRules(val checker: Checker) {
    private val tc: TypeContext = checker.prog.types
    private val prog: Program = checker.prog

    fun poisonedPair(a: SemType, b: SemType): SemType? {
        if (a.isError() || b.isError()) return tc.errorT
        if (a.isNothing() || b.isNothing()) return tc.nothingT
        return null
    }

    // Types of lhs and rhs are known; reports errors and returns the expression type.
    fun resultType(b: BinaryExpr, lt: SemType, rt: SemType): SemType {
        val p = poisonedPair(lt, rt)
        if (p != null) return p

        // Structs, optional or not: only `==` and `!=`, with the same struct or `null`.
        if (lt.kind == SemTypeKind.Struct || rt.kind == SemTypeKind.Struct) {
            if ((b.op == BinaryOp.Eq || b.op == BinaryOp.Ne) && (tc.nonNull(lt) === tc.nonNull(rt) ||
                lt.isKind(SemTypeKind.Null) || rt.isKind(SemTypeKind.Null))) return tc.boolT
            checker.error(b.loc, "operator '${binOpText(b.op)}' cannot be applied to ${lt.name()} and ${rt.name()}")
            return tc.errorT
        }
        if ((b.op == BinaryOp.Eq || b.op == BinaryOp.Ne) && lt.isParam() && rt.isParam() &&
            tc.nonNull(lt) === tc.nonNull(rt)) {
            return tc.boolT
        }
        // Values that may be absent: primitives and unbounded type parameters.
        if ((b.op == BinaryOp.Eq || b.op == BinaryOp.Ne) &&
            (((lt.isPrimitiveKind() || rt.isPrimitiveKind()) &&
                (lt.isKind(SemTypeKind.Null) || rt.isKind(SemTypeKind.Null) ||
                    ((lt.nullable || rt.nullable) && tc.nonNull(lt) === tc.nonNull(rt)))) ||
             (lt.isValueOptional() && rt.isKind(SemTypeKind.Null)) ||
             (rt.isValueOptional() && lt.isKind(SemTypeKind.Null)))) {
            return tc.boolT
        }
        if (isEquality(b.op) && (lt.isRef() || rt.isRef())) {
            if (!lt.isRef() || !rt.isRef()) {
                checker.error(b.loc, "operator '${binOpText(b.op)}' cannot be applied to ${lt.name()} and ${rt.name()}")
                return tc.errorT
            }
            val withNull = lt.isKind(SemTypeKind.Null) || rt.isKind(SemTypeKind.Null)
            val lb = tc.nonNull(lt)
            val rb = tc.nonNull(rt)
            val refCompat = withNull || lb === rb || checker.assignable(lb, rb) || checker.assignable(rb, lb) ||
                (lb is ClassType && rb is ClassType && (lb.cls.isInterface || rb.cls.isInterface))
            val equals = b.op == BinaryOp.Eq || b.op == BinaryOp.Ne
            if (!equals && !withNull && (tupleClass(lb) != null || tupleClass(rb) != null)) {
                checker.error(b.loc, "operator '${binOpText(b.op)}' cannot be applied to tuples: they have no identity")
                return tc.errorT
            }
            if (!refCompat && !equals) {
                checker.error(b.loc, "operator '${binOpText(b.op)}' cannot be applied to ${lt.name()} and ${rt.name()}")
                return tc.errorT
            }
            if (!withNull && equals) {
                b.equality = checker.equalityOf(lb, rb)
            }
            return tc.boolT
        }
        if (b.op == BinaryOp.Add && lt.isKind(SemTypeKind.String) && !lt.nullable &&
            rt.isKind(SemTypeKind.String) && !rt.nullable && prog.stringPlusFn != null) {
            return tc.stringT
        }
        if (b.op == BinaryOp.Identical || b.op == BinaryOp.NotIdentical) {
            checker.error(b.loc, "operator '${binOpText(b.op)}' cannot be applied to ${lt.name()} and ${rt.name()}")
            return tc.errorT
        }
        var ok = false
        if (lt === rt) {
            if (isArith(b.op)) ok = lt.isNumeric()
            else if (isCompare(b.op)) ok = lt.isNumeric() || lt.isNarrowInt() || lt.isKind(SemTypeKind.Char)
            else ok = lt.hasValue()
        }
        if (!ok) {
            checker.error(b.loc, "operator '${binOpText(b.op)}' cannot be applied to ${lt.name()} and ${rt.name()}")
            return tc.errorT
        }
        return if (isArith(b.op)) lt else tc.boolT
    }
}
