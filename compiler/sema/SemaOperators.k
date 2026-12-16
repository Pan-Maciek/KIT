// Operator functions: which member functions may be `operator`, and the calls that operator syntax stands for.
// Each use becomes a MemberCallExpr on an already checked receiver, so overloads, generics and dispatch work as
// for a call written out.

// The function a binary operator calls, if it can be overloaded.

import kit.collection.*

import kit.core.*

internal fun binaryOperatorName(op: BinaryOp): String? = when (op) {
    BinaryOp.Add -> "plus"
    BinaryOp.Sub -> "minus"
    BinaryOp.Mul -> "times"
    BinaryOp.Div -> "div"
    BinaryOp.Rem -> "rem"
    BinaryOp.Lt, BinaryOp.Le, BinaryOp.Gt, BinaryOp.Ge -> "compareTo"
    else -> null
}

private fun isComparison(name: String): Boolean = name == "compareTo"

// The parameter count `operator fun name` must have: -1 any, -2 at least one, -3 at least two, -4 not an operator.
private fun operatorArity(name: String): Int = when (name) {
    "__equals", "contains", "compareTo", "plus", "minus", "times", "div", "rem", "plusAssign", "minusAssign",
    "timesAssign", "divAssign", "remAssign" -> 1
    "unaryMinus", "unaryPlus", "not" -> 0
    "invoke" -> -1
    "get" -> -2
    "set" -> -3
    else -> -4
}

internal fun checkOperatorDecl(checker: Checker, decl: FunDecl, owner: ClassSym?) {
    val arity = operatorArity(decl.name)
    if (owner == null || arity == -4) {
        checker.error(decl.loc, "'operator' is only allowed on member functions named 'equals', 'get', 'set', " +
            "'contains', 'compareTo', 'plus', 'minus', 'times', 'div', 'rem' (or one of these five with 'Assign'), " +
            "'unaryMinus', 'unaryPlus', 'not' or 'invoke'")
        return
    }
    // `equals` has its own checks (OverrideRules.resolveEquality).
    if (decl.name == "__equals") return
    val n = decl.params.size()
    val ok = if (arity == -1) true else if (arity == -2) n >= 1 else if (arity == -3) n >= 2 else n == arity
    if (ok) return
    val want = if (arity == -2) "at least one parameter" else if (arity == -3) "at least two parameters"
        else if (arity == 0) "no parameters" else "one parameter"
    checker.error(decl.loc, "'operator fun ${decl.name}' takes $want")
}

class OperatorChecker(val body: BodyChecker) {
    private val checker: Checker = body.checker
    private val tc: TypeContext = body.checker.prog.types

    // Whether values of `t` (nullable or not) have a member function `name`.
    fun has(t: SemType, name: String): Boolean {
        if (t.isError() || t.isNothing()) return false
        val c = checker.classOf(tc.nonNull(t)) ?: return false
        return !checker.methodsNamed(c, name).isEmpty() || checker.findGenericMethodOwner(c, name) != null
    }

    // Whether `op` on a left operand of type `lt` is a call. `String + String` is built in.
    fun overloads(op: BinaryOp, lt: SemType): Boolean {
        val name = binaryOperatorName(op) ?: return false
        if (lt.isKind(SemTypeKind.String) && !isComparison(name)) return false
        return has(lt, name)
    }

    // `receiver.name(args)` for the operator use at `loc`; `receiver` is already checked. `use` names the
    // operator in errors. The result's `type` is that of the call.
    fun call(loc: SourceLoc, receiver: Expr, name: String, args: ArrayList<Expr>, expected: SemType?,
             use: String): MemberCallExpr {
        val m = MemberCallExpr(loc, receiver, name, loc, ArrayList<TypeNode>(), args, false, false)
        m.receiverChecked = true
        val saved = body.consumed
        body.consumed = m  // an operator cannot fail: reported below
        body.checkExpr(m, expected)
        body.consumed = saved
        val fn = m.fn
        if (fn != null) {
            requireOperator(fn, loc, use)
            checker.errorChecks.requireInfallible(fn, loc, use)
        } else if (!m.type.isError()) {
            checker.error(loc, "'$name' is not a function, so it cannot be used for $use")
            m.type = tc.errorT
        }
        return m
    }

    fun requireOperator(fn: FunSym, loc: SourceLoc, use: String) {
        if (isOperator(fn)) return
        checker.error(loc, "'${fn.name}' must be declared 'operator' to be used for $use")
    }

    // An override of an operator is one.
    private fun isOperator(fn: FunSym): Boolean {
        if (fn.decl!!.isOperator) return true
        val owner = fn.owner ?: return false
        for (i in owner.allInterfaces) {
            for (m in i.methods) {
                if (m.name == fn.name && m.params.size() == fn.params.size() && m.decl!!.isOperator) return true
            }
        }
        return false
    }

    // A temp for the value of `source`.
    fun temp(source: Expr): TempExpr {
        val t = TempExpr(source.loc, null)
        t.type = source.type
        return t
    }

    fun typedTemp(loc: SourceLoc, type: SemType, source: TempExpr?): TempExpr {
        val t = TempExpr(loc, source)
        t.type = type
        return t
    }

    fun unary(u: UnaryExpr, name: String): SemType {
        val m = call(u.loc, u.operand, name, ArrayList<Expr>(), null, "operator '${unaryText(u.op)}'")
        u.opCall = m
        u.mutates = m.mutates
        return m.type
    }

    private fun unaryText(op: UnaryOp): String =
        if (op == UnaryOp.Not) "!" else if (op == UnaryOp.Neg) "-" else "+"

    // `b.lhs` is checked and `overloads(b.op, ...)`.
    fun binary(b: BinaryExpr, name: String): SemType {
        val args = ArrayList<Expr>()
        args.add(b.rhs)
        val use = "operator '${binOpText(b.op)}'"
        val m = call(b.loc, b.lhs, name, args, null, use)
        b.opCall = m
        b.mutates = m.mutates
        if (m.type.isError() || m.type.isNothing()) return m.type
        if (!isComparison(name)) return m.type
        return comparisonResult(m, b.loc)
    }

    private fun comparisonResult(m: MemberCallExpr, loc: SourceLoc): SemType {
        if (m.type.isKind(SemTypeKind.Int) && !m.type.nullable) return tc.boolT
        checker.error(loc, "'compareTo' must return Int to be used for comparisons, not ${m.type.name()}")
        return tc.errorT
    }

    // Link `i` of a chain whose operands are checked; false if it is wrong.
    fun chainLink(e: ChainExpr, i: Int): Boolean {
        val a = e.operands[i]
        val b = e.operands[i + 1]
        val args = ArrayList<Expr>()
        args.add(temp(b))
        val m = call(e.opLocs[i], temp(a), "compareTo", args, null, "operator '${binOpText(e.ops[i])}'")
        e.calls.add(m)
        return !m.type.isError() && !comparisonResult(m, e.opLocs[i]).isError()
    }

    // `x in c` / `x !in c`: `c.contains(x)`, with `x` evaluated first.
    fun contains(b: BinaryExpr): SemType {
        val use = "operator '${binOpText(b.op)}'"
        // A literal, or a tuple with its names left out, takes its type from `contains`.
        val literal = isPlainIntLit(b.lhs) || b.lhs is TupleExpr
        var lt = tc.errorT
        if (!literal) lt = body.checkExpr(b.lhs)
        val rt = body.checkExpr(b.rhs)
        if (literal) lt = body.checkExpr(b.lhs, agreedParam(rt, "contains", 1, 0))
        b.mutates = b.lhs.mutates || b.rhs.mutates
        val p = body.binaryRules.poisonedPair(lt, rt)
        if (p != null) return p
        if (!has(rt, "contains")) {
            checker.error(startOf(b.rhs), "the right side of '${binOpText(b.op)}' must be a range or have " +
                "'operator fun contains'")
            return tc.errorT
        }
        val arg = temp(b.lhs)
        val args = ArrayList<Expr>()
        args.add(arg)
        val m = call(b.loc, b.rhs, "contains", args, null, use)
        b.opCall = m
        b.opArg = arg
        return containsResult(m, b.loc)
    }

    private fun containsResult(m: MemberCallExpr, loc: SourceLoc): SemType {
        if (m.type.isError() || m.type.isNothing()) return m.type
        if (m.type.isKind(SemTypeKind.Boolean) && !m.type.nullable) return tc.boolT
        checker.error(loc, "'contains' must return Boolean to be used for 'in', not ${m.type.name()}")
        return tc.errorT
    }

    // The `in c` condition of a `when` on `subject`.
    fun whenContains(c: WhenCond, subject: SemType) {
        val ce = c.expr!!
        val t = body.checkExpr(ce)
        if (t.isError() || t.isNothing() || subject.isError()) return
        if (!has(t, "contains")) {
            checker.error(startOf(ce), "expected a range or a value with 'operator fun contains' after 'in'")
            return
        }
        val arg = typedTemp(ce.loc, subject, null)
        val args = ArrayList<Expr>()
        args.add(arg)
        val m = call(ce.loc, ce, "contains", args, null, "operator 'in'")
        c.opCall = m
        c.opArg = arg
        containsResult(m, ce.loc)
    }

    // The type every `name` of `t` with `arity` parameters gives parameter `k`, if they agree.
    fun agreedParam(t: SemType, name: String, arity: Int, k: Int): SemType? {
        if (t.isError() || t.isNothing()) return null
        val c = checker.classOf(tc.nonNull(t)) ?: return null
        var found: SemType? = null
        for (o in checker.methodsNamed(c, name)) {
            if (o.params.size() != arity || !o.fn.ownTypeParams.isEmpty()) continue
            val p = o.params[k]
            if (found != null && found !== p) return null
            found = p
        }
        return found
    }

    fun oneIndex(x: IndexExpr, t: SemType): Boolean {
        if (x.args.size() == 1) return true
        for (i in x.args) body.checkExpr(i)
        checker.error(x.loc, "${t.name()} takes one index")
        return false
    }
}
