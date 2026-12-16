// `kit fmt`: expressions. Parentheses come from precedence alone, so the ones the source had beyond need are
// dropped. A line is only broken where the newline cannot change the parse: after a binary operator, `=`, `(`,
// `,` or `->`, and before the `.` of a member.

// Binding strengths, as in ParserExpr.k.

import kit.collection.*
import kit.core.*

private val kFmtLowest = 0       // `if`, `return`, `throw`: they take in whatever follows
private val kFmtDisjunction = 1
private val kFmtConjunction = 2
private val kFmtEquality = 3
private val kFmtComparison = 4
private val kFmtNamedCheck = 5
private val kFmtElvis = 6
private val kFmtInfix = 7
private val kFmtRange = 8
private val kFmtAdditive = 9
private val kFmtMultiplicative = 10
private val kFmtCast = 11
private val kFmtPrefix = 12
private val kFmtPostfix = 13
private val kFmtPrimary = 14

// Up to this many columns in front of its last call, a chain whose last call spans lines is not split.
private val kFmtShortChain = 60

private fun binaryPrecedence(op: BinaryOp): Int = when (op) {
    BinaryOp.OrOr -> kFmtDisjunction
    BinaryOp.AndAnd -> kFmtConjunction
    BinaryOp.Eq, BinaryOp.Ne, BinaryOp.Identical, BinaryOp.NotIdentical -> kFmtEquality
    BinaryOp.Lt, BinaryOp.Le, BinaryOp.Gt, BinaryOp.Ge -> kFmtComparison
    BinaryOp.In, BinaryOp.NotIn -> kFmtNamedCheck
    BinaryOp.Add, BinaryOp.Sub -> kFmtAdditive
    BinaryOp.Mul, BinaryOp.Div, BinaryOp.Rem -> kFmtMultiplicative
}

private fun binaryText(op: BinaryOp): String = when (op) {
    BinaryOp.OrOr -> "||"
    BinaryOp.AndAnd -> "&&"
    BinaryOp.Eq -> "=="
    BinaryOp.Ne -> "!="
    BinaryOp.Identical -> "==="
    BinaryOp.NotIdentical -> "!=="
    BinaryOp.Lt -> "<"
    BinaryOp.Le -> "<="
    BinaryOp.Gt -> ">"
    BinaryOp.Ge -> ">="
    BinaryOp.In -> "in"
    BinaryOp.NotIn -> "!in"
    BinaryOp.Add -> "+"
    BinaryOp.Sub -> "-"
    BinaryOp.Mul -> "*"
    BinaryOp.Div -> "/"
    BinaryOp.Rem -> "%"
}

private fun isNegativeDouble(d: Double): Boolean = d < 0.0 || (d == 0.0 && 1.0 / d < 0.0)

private fun isNegativeLiteral(e: Expr): Boolean = when (e) {
    is IntLitExpr -> e.negative
    is DoubleLitExpr -> isNegativeDouble(e.value)
    else -> false
}

private fun precedenceOf(e: Expr): Int = when (e) {
    is IfExpr -> kFmtLowest
    is ReturnExpr -> kFmtLowest
    is ThrowExpr -> kFmtLowest
    is BinaryExpr -> binaryPrecedence(e.op)
    is ChainExpr -> kFmtComparison
    is IsExpr -> kFmtNamedCheck
    is ElvisExpr -> kFmtElvis
    is MemberCallExpr -> if (e.infix) kFmtInfix else kFmtPostfix
    is RangeExpr ->
        if (e.step != null || e.isUntilWord || e.rangeKind == RangeKind.DownTo) kFmtInfix else kFmtRange
    is CastExpr -> kFmtCast
    is UnaryExpr -> kFmtPrefix
    is TryExpr -> kFmtPrefix
    is IncDecExpr -> if (e.prefix) kFmtPrefix else kFmtPostfix
    is IntLitExpr -> if (e.negative) kFmtPrefix else kFmtPrimary
    is DoubleLitExpr -> if (isNegativeDouble(e.value)) kFmtPrefix else kFmtPrimary
    is MemberExpr -> kFmtPostfix
    is CallExpr -> kFmtPostfix
    is InvokeExpr -> kFmtPostfix
    is IndexExpr -> kFmtPostfix
    is NotNullExpr -> kFmtPostfix
    else -> kFmtPrimary
}

// Whether `e` extends as far to the right as it can, so that nothing may follow it outside parentheses.
private fun isGreedy(e: Expr): Boolean = e is IfExpr || e is ReturnExpr || e is ThrowExpr

// What the postfix operation `e` is applied to, or null if `e` is not one.
private fun postfixReceiver(e: Expr): Expr? = when (e) {
    is MemberCallExpr -> if (e.infix) null else e.receiver
    is MemberExpr -> e.receiver
    is InvokeExpr -> e.target
    is IndexExpr -> e.target
    is NotNullExpr -> e.operand
    is IncDecExpr -> if (e.prefix) null else e.target
    else -> null
}

// The operand `e` begins with, or null.
private fun leftOperand(e: Expr): Expr? = when (e) {
    is BinaryExpr -> e.lhs
    is ChainExpr -> e.operands[0]
    is RangeExpr -> e.start
    is IsExpr -> e.operand
    is CastExpr -> e.operand
    is ElvisExpr -> e.lhs
    is MemberCallExpr -> e.receiver
    else -> postfixReceiver(e)
}

// Whether the text of `e` begins with `{`, which where a body is expected would be read as a block.
private fun startsWithBrace(e: Expr): Boolean {
    var cur = e
    while (true) {
        if (cur is LambdaExpr) return true
        val left = leftOperand(cur)
        if (left == null) return false
        cur = left
    }
    return false
}

// Whether `e` ends in the type of an `is` or `as`, after which a `<` would open type arguments.
private fun endsInType(e: Expr): Boolean {
    var cur = e
    while (true) {
        val c = cur
        if (c is IsExpr || c is CastExpr) return true
        if (c is BinaryExpr) cur = c.rhs
        else if (c is ElvisExpr) cur = c.rhs
        else if (c is UnaryExpr) cur = c.operand
        else if (c is MemberCallExpr && c.infix) cur = c.args[0]
        else return false
    }
    return false
}

private fun manyStatements(e: LambdaExpr): Boolean {
    val stmts = e.body.stmts
    if (stmts.size() != 1) return stmts.size() > 1
    val only = stmts[0]
    if (only is ExprStmt) {
        val x = only.expr
        return x is WhenExpr || x is TryBlockExpr
    }
    return only is WhileStmt || only is ForStmt || only is DoWhileStmt
}

// A call whose trailing lambda spans lines.
private fun hasBlockLambda(args: ArrayList<Expr>, trailing: Boolean): Boolean {
    if (!trailing || args.isEmpty()) return false
    val last = args.last()
    return last is LambdaExpr && manyStatements(last)
}

class ExprFormatter(private val fmt: Formatter) {
    private val source: SourceText = fmt.source
    private val comments: CommentCursor = fmt.comments

    // `e` where an operator binding at least as tightly as `minPrec` is needed; `followed`: an operator or a
    // member comes right after it.
    fun expr(e: Expr, minPrec: Int, followed: Boolean): Doc {
        val parens = if (isGreedy(e)) followed || minPrec >= kFmtPrefix else precedenceOf(e) < minPrec
        return if (parens) parenthesized(e) else bare(e, followed)
    }

    private fun parenthesized(e: Expr): Doc = dConcat3(dText("("), bare(e, false), dText(")"))

    // An expression statement.
    fun statementExpr(e: Expr): Doc = bare(e, false)

    // The expression between the parentheses of a condition or loop header.
    fun enclosed(e: Expr): Doc {
        val out = DocList()
        comments.safeBefore(startOf(e).start, out)
        out.add(expr(e, kFmtLowest, false))
        return out.toDoc()
    }

    // Whether `e` opens on the line of the `=` or `->` in front of it and spans lines from there.
    private fun hugs(e: Expr): Boolean = when (e) {
        is WhenExpr -> true
        is TryBlockExpr -> true
        is ObjectLitExpr -> true
        is LambdaExpr -> true
        is StringLitExpr -> literalText(e.loc).indexOf('\n') >= 0
        is TemplateExpr -> source.textOf(e.loc.start, e.endLoc.end()).indexOf('\n') >= 0
        is TryExpr -> e.handler != null || hugs(e.operand)
        is IfExpr -> isBracedBody(e.thenBranch) && !e.usedAsValue
        is CallExpr -> hasBlockLambda(e.args, e.trailingLambda)
        is MemberCallExpr -> !e.infix && hasBlockLambda(e.args, e.trailingLambda)
        is InvokeExpr -> hasBlockLambda(e.args, e.trailingLambda)
        else -> false
    }

    // What follows `=`: on the same line, or indented on the next one.
    fun assigned(e: Expr): Doc {
        val start = startOf(e).start
        if (hugs(e) && !comments.hasBefore(start)) return dConcat2(dText(" "), expr(e, kFmtLowest, false))
        if (opensList(e) && !comments.hasBefore(start)) return dHanging(expr(e, kFmtLowest, false))
        val inner = DocList()
        comments.lineEnd(start, inner)
        inner.line()
        comments.inlineBefore(start, inner)
        inner.add(expr(e, kFmtLowest, false))
        return dGroup(dIndent(inner.toDoc()))
    }

    // A call or tuple, which can be broken where it starts: not a longer chain of calls.
    private fun opensList(e: Expr): Boolean {
        if (e is TupleExpr) return true
        if (e is CallExpr) return !e.args.isEmpty()
        if (!(e is MemberCallExpr) || e.infix || e.args.isEmpty()) return false
        var receiver: Expr? = e.receiver
        while (receiver != null) {
            if (receiver is MemberCallExpr) return false
            receiver = postfixReceiver(receiver)
        }
        return true
    }

    // --- Lists ---

    // `open a, b close`, where `starts` are the offsets of the elements and `item` writes one of them.
    // `from` is at or before the brackets, to find them when they are empty.
    fun delimited(open: String, close: Char, starts: ArrayList<Int>, from: Int, item: (Int) -> Doc): Doc =
        bracketed(open, close, starts, false, from, item)

    // `hug`: a single element stays against the brackets.
    private fun bracketed(open: String, close: Char, starts: ArrayList<Int>, hug: Boolean, from: Int,
        item: (Int) -> Doc): Doc {
        val closing = if (close == ']') "]" else ")"
        val n = starts.size()
        if (n == 0) return emptyList(open, closing, from)
        val out = DocList()
        out.text(open)
        if (n == 1 && hug && !comments.hasBefore(starts[0])) {
            out.add(item(0))
            comments.beforeClose(starts[0], close.code, out)
            out.text(closing)
            return out.toDoc()
        }
        // Elements with comments each take a line, so that a comment stays with its own.
        val apart = n > 1 && comments.withinList(starts[n - 1], close.code)
        val list = DocList()
        comments.inlineBefore(starts[0], list)
        val first = item(0)
        list.add(first)
        var lines = apart || first.forced
        for (i in 1 until n) {
            comments.beforeSeparator(list)
            list.text(",")
            lines = filled(list, starts[i], lines, { item(i) }) || apart
        }
        comments.beforeClose(starts[0], close.code, list)
        val indented = DocList()
        indented.softLine()
        indented.add(list.toDoc())
        out.add(dIndent(indented.toDoc()))
        out.softLine()
        out.text(closing)
        return dGroup(out.toDoc())
    }

    // Adds to a list the line break in front of one of its elements and the element, which `item` writes. The
    // lines are filled: a break is taken only where the element would not fit, or around one that spans lines
    // or has a comment. Returns whether the element spans lines.
    fun filled(list: DocList, start: Int, afterLines: Boolean, item: () -> Doc): Boolean {
        if (comments.hasBefore(start) || afterLines) {
            comments.lineEnd(start, list)
            list.line()
            comments.inlineBefore(start, list)
            val doc = item()
            list.add(doc)
            return doc.forced
        }
        val next = DocList()
        next.line()
        val doc = item()
        next.add(doc)
        list.add(dGroup(next.toDoc()))
        return doc.forced
    }

    // Brackets with nothing but comments in them.
    private fun emptyList(open: String, close: String, from: Int): Doc {
        if (!comments.insideEmptyParens(from)) return dText("$open$close")
        val out = DocList()
        comments.bracketedComments(open, close, out)
        return out.toDoc()
    }

    // `(args)`.
    fun arguments(args: ArrayList<Expr>, from: Int): Doc = firstArguments(args, args.size(), from)

    private fun firstArguments(args: ArrayList<Expr>, count: Int, from: Int): Doc {
        val starts = ArrayList<Int>()
        for (i in 0 until count) starts.add(startOf(args[i]).start)
        return bracketed("(", ')', starts, count == 1 && hugs(args[0]), from,
            { i -> expr(args[i], kFmtLowest, false) })
    }

    // The arguments of a call, the trailing lambda behind the `)`.
    private fun callArguments(args: ArrayList<Expr>, trailing: Boolean, keepParens: Boolean, from: Int): Doc {
        if (!trailing) return firstArguments(args, args.size(), from)
        val out = DocList()
        val inside = args.size() - 1
        if (inside > 0 || keepParens) out.add(firstArguments(args, inside, from))
        out.text(" ")
        val lambda = args[inside]
        comments.safeBefore(lambda.loc.start, out)
        out.add(expr(lambda, kFmtLowest, false))
        return out.toDoc()
    }

    // --- Bodies ---

    private fun isBracedBody(e: Expr): Boolean = e is BlockExpr && fmt.isBraced(e)

    // The body of a loop, branch or `else`, with the space or line break in front of it.
    fun body(e: Expr): Doc {
        if (e is BlockExpr) {
            if (fmt.isBraced(e)) return dConcat2(dText(" "), fmt.block(e))
            if (e.stmts.isEmpty()) return dText(" {}")
            val s = e.stmts[0]
            val inner = DocList()
            comments.lineEnd(e.loc.start, inner)
            inner.line()
            comments.inlineBefore(e.loc.start, inner)
            inner.add(fmt.statement(s))
            return dGroup(dIndent(inner.toDoc()))
        }
        val start = startOf(e).start
        val brace = startsWithBrace(e)
        if (!brace && hugs(e) && !comments.hasBefore(start)) return dConcat2(dText(" "), expr(e, kFmtLowest, false))
        val inner = DocList()
        comments.lineEnd(start, inner)
        inner.line()
        comments.inlineBefore(start, inner)
        inner.add(if (brace) parenthesized(e) else expr(e, kFmtLowest, false))
        return dGroup(dIndent(inner.toDoc()))
    }

    // A braceless body put in braces.
    private fun wrappedBody(e: Expr): Doc {
        val lines = DocList()
        lines.hardLine()
        if (e is BlockExpr) {
            comments.inlineBefore(e.loc.start, lines)
            lines.add(fmt.statement(e.stmts[0]))
        } else {
            comments.inlineBefore(startOf(e).start, lines)
            lines.add(expr(e, kFmtLowest, false))
        }
        val out = DocList()
        out.text(" {")
        out.add(dIndent(lines.toDoc()))
        out.hardLine()
        out.text("}")
        return out.toDoc()
    }

    // Whether an `else` written after `e` would belong to an `if` inside it.
    private fun endsWithOpenIf(e: Expr): Boolean {
        var cur = e
        while (true) {
            val c = cur
            if (c is IfExpr) {
                val e2 = c.elseBranch
                if (e2 == null) return true
                cur = e2
            } else if (c is BlockExpr) {
                if (fmt.isBraced(c) || c.stmts.isEmpty()) return false
                val s = c.stmts[0]
                if (s is ForStmt) cur = s.body
                else if (s is WhileStmt) cur = s.body
                else if (s is AssignStmt) cur = s.value
                else if (s is VarDeclStmt) cur = s.init
                else if (s is DestructureStmt) cur = s.init
                else if (s is ExprStmt) cur = s.expr
                else return false
            } else if (c is ReturnExpr) {
                val v = c.value
                if (v == null) return false
                cur = v
            } else if (c is ThrowExpr) cur = c.value
            else if (c is BinaryExpr) cur = c.rhs
            else if (c is ElvisExpr) cur = c.rhs
            else if (c is UnaryExpr) cur = c.operand
            else if (c is MemberCallExpr && c.infix) cur = c.args[0]
            else return false
        }
        return false
    }

    private fun ifExpr(e: IfExpr): Doc {
        val out = DocList()
        var cur = e
        while (true) {
            out.text("if (")
            out.add(enclosed(cur.cond))
            out.text(")")
            val thenBranch = cur.thenBranch
            val elseBranch = cur.elseBranch
            var braced = isBracedBody(thenBranch)
            if (elseBranch != null && !braced && endsWithOpenIf(thenBranch)) {
                out.add(wrappedBody(thenBranch))
                braced = true
            } else {
                out.add(body(thenBranch))
            }
            if (elseBranch == null) break
            if (braced) {
                comments.lineEnd(startOf(elseBranch).start, out)
                out.text(" else")
            } else {
                comments.ownLinesBefore(startOf(elseBranch).start, out)
                out.line()
                out.text("else")
            }
            if (elseBranch is IfExpr) {
                out.text(" ")
                comments.safeBefore(elseBranch.loc.start, out)
                cur = elseBranch
                continue
            }
            out.add(body(elseBranch))
            break
        }
        return dGroup(out.toDoc())
    }

    // --- `when` ---

    private fun whenExpr(e: WhenExpr): Doc {
        val out = DocList()
        out.text("when ")
        val v = e.subjectVar
        val subject = e.subject
        if (v != null) {
            out.text("(val ${v.name}")
            val tn = v.typeNode
            if (tn != null) out.text(": ${fmt.typeText(tn)}")
            out.text(" =")
            out.add(assigned(v.init))
            out.text(") ")
        } else if (subject != null) {
            out.text("(")
            out.add(enclosed(subject))
            out.text(") ")
        }
        out.add(branches(e))
        return out.toDoc()
    }

    // The `{ ... }` of a `when` or `catch`.
    private fun branches(e: WhenExpr): Doc {
        val out = DocList()
        out.text("{")
        val rbrace = e.rbrace.start
        val opened = out.docs.size()
        comments.lineEnd(if (e.branches.isEmpty()) rbrace else e.branches[0].loc.start, out)
        val commented = out.docs.size() > opened
        val inner = DocList()
        for (b in e.branches) {
            comments.leadingCommentsBefore(b.loc.start, inner, false)
            inner.add(branch(b))
        }
        comments.dangling(rbrace, inner)
        if (!inner.isEmpty()) {
            val lines = DocList()
            lines.hardLine()
            lines.add(inner.toDoc())
            out.add(dIndent(lines.toDoc()))
            out.hardLine()
        } else if (commented) {
            out.hardLine()
        }
        out.text("}")
        return out.toDoc()
    }

    private fun branch(b: WhenBranch): Doc {
        val out = DocList()
        if (b.isElse) {
            out.text("else")
        } else {
            val conds = DocList()
            for (i in 0 until b.conds.size()) {
                val cond = b.conds[i]
                val x = cond.expr
                val t = cond.typeTarget
                var start = b.loc.start
                if (x != null) start = startOf(x).start
                else if (t != null) start = t.loc.start
                if (i > 0) {
                    conds.text(",")
                    comments.lineEnd(start, conds)
                    conds.line()
                }
                comments.inlineBefore(start, conds)
                if (cond.kind == WhenCondKind.In) conds.text("in ")
                else if (cond.kind == WhenCondKind.NotIn) conds.text("!in ")
                else if (cond.kind == WhenCondKind.Is) conds.text("is ")
                else if (cond.kind == WhenCondKind.NotIs) conds.text("!is ")
                if (x != null) conds.add(expr(x, kFmtLowest, false))
                else if (t != null) conds.text(fmt.typeText(t))
            }
            out.add(dGroup(dIndent(conds.toDoc())))
        }
        out.text(" ->")
        out.add(body(b.body))
        return out.toDoc()
    }

    // --- Operators ---

    // `lhs op rhs`, a run of operators of one strength broken as a whole.
    private fun binary(e: BinaryExpr, followed: Boolean): Doc {
        val level = binaryPrecedence(e.op)
        val run = level == kFmtDisjunction || level == kFmtConjunction || level == kFmtAdditive ||
            level == kFmtMultiplicative
        val ops = ArrayList<BinaryOp>()
        val rights = ArrayList<Expr>()
        var cur: Expr = e
        while (run || ops.isEmpty()) {
            val c = cur
            if (!(c is BinaryExpr) || binaryPrecedence(c.op) != level) break
            ops.add(c.op)
            rights.add(c.rhs)
            cur = c.lhs
        }
        // A comparison inside a comparison keeps its parentheses, or the two would make a chain.
        val minLeft = if (level == kFmtComparison) kFmtComparison + 1 else level
        val out = DocList()
        out.add(
            if (e.op == BinaryOp.Lt && endsInType(cur)) parenthesized(cur) else expr(cur, minLeft, true))
        val rest = DocList()
        var lines = false
        for (i in ops.size() - 1 downTo 0) {
            rest.text(" ${binaryText(ops[i])}")
            lines = filled(rest, startOf(rights[i]).start, lines, { expr(rights[i], level + 1, i > 0 || followed) })
        }
        out.add(dIndent(rest.toDoc()))
        return dGroup(out.toDoc())
    }

    private fun comparisonChain(e: ChainExpr, followed: Boolean): Doc {
        val out = DocList()
        val rest = DocList()
        for (i in 0 until e.operands.size()) {
            val x = e.operands[i]
            val last = i == e.operands.size() - 1
            if (i > 0) {
                rest.text(" ${binaryText(e.ops[i - 1])}")
                comments.lineEnd(startOf(x).start, rest)
                rest.line()
                comments.inlineBefore(startOf(x).start, rest)
            }
            val doc = if (!last && e.ops[i] == BinaryOp.Lt && endsInType(x)) parenthesized(x)
                else expr(x, kFmtComparison + 1, !last || followed)
            if (i == 0) out.add(doc) else rest.add(doc)
        }
        out.add(dIndent(rest.toDoc()))
        return dGroup(out.toDoc())
    }

    private fun elvis(e: ElvisExpr, followed: Boolean): Doc {
        val rights = ArrayList<Expr>()
        var cur: Expr = e
        while (true) {
            val c = cur
            if (!(c is ElvisExpr)) break
            rights.add(c.rhs)
            cur = c.lhs
        }
        val out = DocList()
        out.add(expr(cur, kFmtElvis, true))
        val rest = DocList()
        for (i in rights.size() - 1 downTo 0) {
            rest.text(" ?:")
            comments.lineEnd(startOf(rights[i]).start, rest)
            rest.line()
            comments.inlineBefore(startOf(rights[i]).start, rest)
            rest.add(expr(rights[i], kFmtElvis + 1, i > 0 || followed))
        }
        out.add(dIndent(rest.toDoc()))
        return dGroup(out.toDoc())
    }

    private fun range(e: RangeExpr, followed: Boolean): Doc {
        val step = e.step
        val more = followed || step != null
        val out = DocList()
        val word = e.isUntilWord || e.rangeKind == RangeKind.DownTo
        out.add(expr(e.start, if (word) kFmtInfix else kFmtRange, true))
        if (e.rangeKind == RangeKind.DownTo) out.text(" downTo ")
        else if (e.isUntilWord) out.text(" until ")
        else if (e.rangeKind == RangeKind.Until) out.text("..<")
        else out.text("..")
        comments.safeBefore(startOf(e.end).start, out)
        out.add(expr(e.end, (if (word) kFmtInfix else kFmtRange) + 1, more))
        if (step != null) {
            out.text(" step ")
            comments.safeBefore(startOf(step).start, out)
            out.add(expr(step, kFmtInfix + 1, followed))
        }
        return out.toDoc()
    }

    private fun unary(e: UnaryExpr, followed: Boolean): Doc {
        val x = e.operand
        // `- -x` and `-(-1)` must not run together into `--`, nor become a literal.
        var parens = false
        if (e.op == UnaryOp.Neg) {
            parens = isNegativeLiteral(x) || (x is UnaryExpr && x.op == UnaryOp.Neg) ||
                (x is IncDecExpr && x.prefix && !x.increment)
        } else if (e.op == UnaryOp.Plus) {
            parens = (x is UnaryExpr && x.op == UnaryOp.Plus) || (x is IncDecExpr && x.prefix && x.increment)
        }
        val out = DocList()
        out.text(if (e.op == UnaryOp.Neg) "-" else if (e.op == UnaryOp.Plus) "+" else "!")
        comments.safeBefore(startOf(x).start, out)
        out.add(if (parens) parenthesized(x) else expr(x, kFmtPrefix, followed))
        return out.toDoc()
    }

    private fun tryExpr(e: TryExpr, followed: Boolean): Doc {
        val out = DocList()
        out.text(
            if (e.kind == TryKind.OrNull) "try? " else if (e.kind == TryKind.OrTrap) "try! " else "try ")
        val x = e.operand
        val handler = e.handler
        comments.safeBefore(startOf(x).start, out)
        // `try !x` would read as `try!`, and `try {` as a block.
        val parens = precedenceOf(x) < kFmtPrefix || x is TryExpr || x is WhenExpr || startsWithBrace(x) ||
            (x is UnaryExpr && x.op == UnaryOp.Not && (e.kind == TryKind.Propagate || e.kind == TryKind.Catch))
        out.add(if (parens) parenthesized(x) else expr(x, kFmtPrefix, followed || handler != null))
        if (handler != null) {
            out.text(" catch ")
            out.add(branches(handler))
        }
        return out.toDoc()
    }

    private fun tryBlock(e: TryBlockExpr): Doc {
        val out = DocList()
        out.text("try ")
        out.add(fmt.block(e.body))
        for (clause in e.catches) {
            out.text(" catch (${clause.name}: ${fmt.typeText(clause.typeNode)}) ")
            out.add(fmt.block(clause.body))
        }
        return out.toDoc()
    }

    // --- Postfix chains ---

    private fun segment(e: Expr): Doc {
        if (e is MemberExpr) return dText((if (e.safe) "?." else ".") + e.name)
        if (e is MemberCallExpr) {
            val head = (if (e.safe) "?." else ".") + e.name + fmt.typeArgsText(e.typeArgs)
            return dConcat2(dText(head), callArguments(e.args, e.trailingLambda, false, e.nameLoc.start))
        }
        // `f(a)() { }` needs its `()`; `(a.b) { }` has its parentheses already.
        if (e is InvokeExpr) {
            val target = e.target
            val keep = !(target is MemberExpr || target is TypeRefExpr)
            return callArguments(e.args, e.trailingLambda, keep, e.loc.start)
        }
        if (e is IndexExpr) {
            val starts = ArrayList<Int>()
            for (a in e.args) starts.add(startOf(a).start)
            return delimited("[", ']', starts, e.loc.start, { i -> expr(e.args[i], kFmtLowest, false) })
        }
        if (e is NotNullExpr) return dText("!!")
        val step = e as IncDecExpr
        return dText(if (step.increment) "++" else "--")
    }

    // Where the `.name` of a member is, or -1.
    private fun memberOffset(e: Expr): Int = when (e) {
        is MemberExpr -> e.nameLoc.start
        is MemberCallExpr -> e.nameLoc.start
        else -> -1
    }

    // A head that the first call of a chain stays with: `sb`, `this`, a type name.
    private fun isShortHead(e: Expr): Boolean {
        if (e is ThisExpr || e is TypeRefExpr) return true
        if (e is NameExpr) {
            val first = e.name.byteAt(0).toInt()
            return e.name.length <= kFmtIndentWidth || (first >= 'A'.code && first <= 'Z'.code)
        }
        return false
    }

    // A receiver and what is applied to it. A chain of two calls or more that does not fit is broken before
    // each call.
    private fun postfix(e: Expr): Doc {
        val segments = ArrayList<Expr>()
        var head = e
        var headParens = false
        while (true) {
            val receiver = postfixReceiver(head)
            if (receiver == null) break
            val applied = head
            segments.add(applied)
            head = receiver
            // `(a.f)(x)`: without the parentheses, a call of the member `f`.
            if (applied is InvokeExpr && (receiver is MemberExpr || receiver is TypeRefExpr)) {
                headParens = true
                break
            }
        }
        val prefix = DocList()
        if (head is CallExpr) {
            val call = head
            prefix.text(call.callee + fmt.typeArgsText(call.typeArgs))
            val keep = call.callee == fmt.ctorClass
            prefix.add(callArguments(call.args, call.trailingLambda, keep, call.loc.start))
        } else if (headParens) {
            prefix.add(parenthesized(head))
        } else {
            prefix.add(expr(head, kFmtPostfix, !segments.isEmpty()))
        }
        // The pieces a broken chain puts on their own lines: the comments before one, then its text.
        val leads = ArrayList<DocList>()
        val pieces = ArrayList<DocList>()
        var calls = 0
        var commented = false
        for (i in segments.size() - 1 downTo 0) {
            val s = segments[i]
            val offset = memberOffset(s)
            val call = s is MemberCallExpr
            val remarked = offset >= 0 && comments.hasBefore(offset)
            val stays = pieces.isEmpty() && i == segments.size() - 1 && isShortHead(head)
            if (remarked || (call && !stays)) {
                val lead = DocList()
                if (remarked) {
                    comments.ownLinesBefore(offset, lead)
                    commented = true
                }
                leads.add(lead)
                pieces.add(DocList())
            }
            if (call) calls++
            val doc = segment(s)
            if (pieces.isEmpty()) prefix.add(doc) else pieces.last().add(doc)
        }
        if (pieces.isEmpty()) return prefix.toDoc()
        val n = pieces.size()
        var split = calls >= 2 || commented
        if (split && !commented) {
            // Only the last call spans lines, such as a `forEach` with a block: it stays with what is before it.
            var early = prefix.toDoc().forced
            val before = DocList()
            before.add(prefix.toDoc())
            for (i in 0 until n - 1) {
                val piece = pieces[i].toDoc()
                if (piece.forced) early = true
                before.add(piece)
            }
            if (!early && pieces[n - 1].toDoc().forced && docFlatText(before.toDoc()).length <= kFmtShortChain) {
                split = false
            }
        }
        val out = DocList()
        out.add(prefix.toDoc())
        if (!split) {
            for (piece in pieces) out.add(piece.toDoc())
            return out.toDoc()
        }
        val lines = DocList()
        for (i in 0 until n) {
            if (!leads[i].isEmpty()) lines.add(leads[i].toDoc())
            lines.softLine()
            lines.add(pieces[i].toDoc())
        }
        out.add(dIndent(lines.toDoc()))
        return dGroup(out.toDoc())
    }

    // --- The rest ---

    private fun lambda(e: LambdaExpr): Doc {
        val out = DocList()
        val head = StringBuilder()
        head.append("{")
        if (e.hasArrow) {
            for (i in 0 until e.params.size()) {
                val p = e.params[i]
                head.append(if (i == 0) " " else ", ")
                head.append(p.name)
                val tn = p.typeNode
                if (tn != null) head.append(": ${fmt.typeText(tn)}")
            }
            head.append(" ->")
        }
        out.text(head.toString())
        val stmts = e.body.stmts
        val rbrace = e.body.rbrace.start
        val opened = out.docs.size()
        fmt.openingComments(stmts, rbrace, out)
        val commented = out.docs.size() > opened
        val inner = DocList()
        fmt.statements(stmts, rbrace, inner)
        if (!inner.isEmpty()) {
            val lines = DocList()
            lines.line()
            lines.add(inner.toDoc())
            out.add(dIndent(lines.toDoc()))
            out.line()
        } else if (commented) {
            out.hardLine()
        } else if (e.hasArrow) {
            out.text(" ")
        }
        out.text("}")
        return dGroup(out.toDoc())
    }

    private fun objectLiteral(e: ObjectLitExpr): Doc {
        val out = DocList()
        out.text("${e.typeName}${fmt.typeArgsText(e.typeArgs)} {")
        val rbrace = e.rbrace.start
        val opened = out.docs.size()
        comments.lineEnd(if (e.fields.isEmpty()) rbrace else e.fields[0].nameLoc.start, out)
        val commented = out.docs.size() > opened
        val inner = DocList()
        for (i in 0 until e.fields.size()) {
            val field = e.fields[i]
            if (i > 0) {
                inner.text(",")
                comments.lineEnd(field.nameLoc.start, inner)
                inner.line()
            }
            comments.inlineBefore(field.nameLoc.start, inner)
            inner.text(field.name)
            val value = field.value
            if (value != null) {
                inner.text(" =")
                inner.add(assigned(value))
            }
        }
        comments.dangling(rbrace, inner)
        if (!inner.isEmpty()) {
            val lines = DocList()
            lines.line()
            lines.add(inner.toDoc())
            out.add(dIndent(lines.toDoc()))
            out.line()
        } else if (commented) {
            out.hardLine()
        }
        out.text("}")
        return dGroup(out.toDoc())
    }

    private fun tuple(e: TupleExpr): Doc {
        val starts = ArrayList<Int>()
        for (x in e.elems) starts.add(startOf(x).start)
        return delimited("(", ')', starts, e.loc.start, { i ->
            val value = expr(e.elems[i], kFmtLowest, false)
            if (e.names.isEmpty()) value else dConcat2(dText("${e.names[i]} = "), value)
        })
    }

    // A literal as written.
    private fun literalText(loc: SourceLoc): String = withoutCarriageReturns(source.textOf(loc))

    private fun withoutCarriageReturns(s: String): String {
        if (s.indexOf('\r') < 0) return s
        val sb = StringBuilder()
        for (i in 0 until s.length) if (s.byteAt(i).toInt() != '\r'.code) sb.appendByte(s.byteAt(i))
        return sb.toString()
    }

    private fun verbatim(s: String): Doc = if (s.indexOf('\n') >= 0) DocRaw(s) else dText(s)

    // `e` without parentheses around it.
    private fun bare(e: Expr, followed: Boolean): Doc = when (e) {
        is IntLitExpr -> dText(if (e.negative) "-" + literalText(e.loc) else literalText(e.loc))
        is DoubleLitExpr -> dText(if (isNegativeDouble(e.value)) "-" + literalText(e.loc) else literalText(e.loc))
        is BoolLitExpr -> dText(if (e.value) "true" else "false")
        is StringLitExpr -> verbatim(literalText(e.loc))
        is CharLitExpr -> dText(literalText(e.loc))
        is NullLitExpr -> dText("null")
        is TemplateExpr -> template(e)
        is ThisExpr -> dText("this")
        is NameExpr -> dText(e.name)
        is UnaryExpr -> unary(e, followed)
        is BinaryExpr -> binary(e, followed)
        is ChainExpr -> comparisonChain(e, followed)
        is IncDecExpr ->
            if (e.prefix) dConcat2(dText(if (e.increment) "++" else "--"), expr(e.target, kFmtPrefix, followed))
            else postfix(e)
        is CallExpr -> postfix(e)
        is LambdaExpr -> lambda(e)
        is InvokeExpr -> postfix(e)
        is MemberCallExpr -> if (e.infix) infix(e, followed) else postfix(e)
        is MemberExpr -> postfix(e)
        is TypeRefExpr -> dText(fmt.typeText(e.typeNode))
        is ObjectLitExpr -> objectLiteral(e)
        is TupleExpr -> tuple(e)
        is TempExpr -> DocEmpty  // made by the checker only
        is IndexExpr -> postfix(e)
        is NotNullExpr -> postfix(e)
        is ElvisExpr -> elvis(e, followed)
        is RangeExpr -> range(e, followed)
        is IsExpr -> dConcat2(
            expr(e.operand, kFmtNamedCheck, true),
            dText((if (e.negated) " !is " else " is ") + fmt.typeText(e.target)))
        is CastExpr -> dConcat2(
            expr(e.operand, kFmtCast, true), dText((if (e.safe) " as? " else " as ") + fmt.typeText(e.target)))
        is IfExpr -> ifExpr(e)
        is WhenExpr -> whenExpr(e)
        is BlockExpr -> fmt.block(e)
        is ReturnExpr -> returnExpr(e, followed)
        is ThrowExpr -> throwExpr(e, followed)
        is TryExpr -> tryExpr(e, followed)
        is TryBlockExpr -> tryBlock(e)
        is BreakExpr -> dText("break")
        is ContinueExpr -> dText("continue")
    }

    private fun template(e: TemplateExpr): Doc {
        val text = withoutCarriageReturns(source.textOf(e.loc.start, e.endLoc.end()))
        comments.skipCommentsUntil(e.endLoc.end())
        return verbatim(text)
    }

    private fun infix(e: MemberCallExpr, followed: Boolean): Doc {
        val out = DocList()
        out.add(expr(e.receiver, kFmtInfix, true))
        out.text(" ${e.name} ")
        comments.safeBefore(startOf(e.args[0]).start, out)
        out.add(expr(e.args[0], kFmtInfix + 1, followed))
        return out.toDoc()
    }

    private fun returnExpr(e: ReturnExpr, followed: Boolean): Doc {
        val value = e.value
        if (value == null) return dText("return")
        val out = DocList()
        out.text("return ")
        comments.safeBefore(startOf(value).start, out)
        out.add(expr(value, kFmtLowest, followed))
        return out.toDoc()
    }

    private fun throwExpr(e: ThrowExpr, followed: Boolean): Doc {
        val out = DocList()
        out.text("throw ")
        comments.safeBefore(startOf(e.value).start, out)
        out.add(expr(e.value, kFmtLowest, followed))
        return out.toDoc()
    }
}
