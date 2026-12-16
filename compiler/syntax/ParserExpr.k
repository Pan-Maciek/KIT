// Expressions: the Pratt operator loop, prefix and postfix operators, primaries,
// lambdas, `if` and `when`.

import kit.collection.*

import kit.core.*

private val kPrecNone = 0
private val kPrecDisj = 1
private val kPrecConj = 2
private val kPrecEquality = 3
private val kPrecComparison = 4
private val kPrecNamedCheck = 5
private val kPrecElvis = 6
private val kPrecInfix = 7
private val kPrecRange = 8
private val kPrecAdditive = 9
private val kPrecMultiplicative = 10
private val kPrecCast = 11

class ExprParser(private val parser: Parser) {
    private val c: ParserCursor = parser.cursor

    private fun infixPrec(): Int {
        val t = c.cur()
        if (c.nl()) {
            if (t.kind != Tk.AndAnd && t.kind != Tk.OrOr && t.kind != Tk.Elvis) return kPrecNone
        }
        return when (t.kind) {
            Tk.OrOr -> kPrecDisj
            Tk.AndAnd -> kPrecConj
            Tk.EqEq, Tk.NotEq, Tk.EqEqEq, Tk.NotEqEq -> kPrecEquality
            Tk.Lt, Tk.Gt, Tk.Le, Tk.Ge -> kPrecComparison
            Tk.KwIn, Tk.KwIs -> kPrecNamedCheck
            Tk.Bang -> {
                val n = c.peek(1).kind
                if (n == Tk.KwIn || n == Tk.KwIs) kPrecNamedCheck else kPrecNone
            }
            Tk.Elvis -> kPrecElvis
            Tk.Ident -> kPrecInfix
            Tk.DotDot, Tk.DotDotLt -> kPrecRange
            Tk.Plus, Tk.Minus -> kPrecAdditive
            Tk.Star, Tk.Slash, Tk.Percent -> kPrecMultiplicative
            Tk.KwAs -> kPrecCast
            else -> kPrecNone
        }
    }

    internal fun parseExpr(): Expr = parseOperators(kPrecNone)

    // Operators binding tighter than `minPrec`.
    private fun parseOperators(minPrec: Int): Expr {
        if (!c.enter(1)) return c.dummyExpr()
        var lhs = parsePrefix()
        var chain = 0
        // The comparison this loop built last; a parenthesized one never matches.
        var compared: Expr? = null
        while (!c.failed()) {
            val prec = infixPrec()
            if (prec == kPrecNone || prec <= minPrec) break
            // Left-associative chains nest to the left: count them as depth too.
            chain++
            if (!c.enter(chain)) break
            if (prec == kPrecComparison && compared === lhs) {
                lhs = parseChainLink(lhs)
            } else {
                lhs = parseInfix(lhs, prec)
            }
            if (prec == kPrecComparison) compared = lhs
            c.leave(chain)
        }
        c.leave(1)
        return lhs
    }

    // The next comparison after `lhs`, itself a comparison or a chain of them.
    private fun parseChainLink(lhs: Expr): Expr {
        val t = c.cur()
        val op = when (t.kind) {
            Tk.Lt -> BinaryOp.Lt
            Tk.Gt -> BinaryOp.Gt
            Tk.Le -> BinaryOp.Le
            else -> BinaryOp.Ge
        }
        c.advance()
        val rhs = parseOperators(kPrecComparison)
        if (lhs is ChainExpr) {
            lhs.operands.add(rhs)
            lhs.ops.add(op)
            lhs.opLocs.add(t.loc)
            return lhs
        }
        val first = lhs as BinaryExpr
        val operands = ArrayList<Expr>()
        operands.add(first.lhs)
        operands.add(first.rhs)
        operands.add(rhs)
        val ops = ArrayList<BinaryOp>()
        ops.add(first.op)
        ops.add(op)
        val opLocs = ArrayList<SourceLoc>()
        opLocs.add(first.loc)
        opLocs.add(t.loc)
        return ChainExpr(first.loc, operands, ops, opLocs)
    }

    private fun parseInfix(lhs: Expr, prec: Int): Expr {
        val t = c.cur()
        val loc = t.loc
        val kind = t.kind
        if (kind == Tk.Elvis) {
            c.advance()
            return ElvisExpr(loc, lhs, parseOperators(prec))
        }
        if (kind == Tk.KwIs) {
            c.advance()
            return IsExpr(loc, lhs, parser.types.parseType(), false)
        }
        if (kind == Tk.Bang) {
            c.advance()
            if (c.at(Tk.KwIs)) {
                c.advance()
                return IsExpr(loc, lhs, parser.types.parseType(), true)
            }
            c.advance() // 'in'
            return BinaryExpr(loc, BinaryOp.NotIn, lhs, parseOperators(prec))
        }
        if (kind == Tk.KwAs) {
            c.advance()
            var safe = false
            if (c.at(Tk.Question) && !c.nl()) {
                safe = true
                c.advance()
            }
            return CastExpr(loc, lhs, parser.types.parseType(), safe)
        }
        if (kind == Tk.Ident) {
            val name = t.text
            c.advance()
            if (c.nl()) {
                c.fail("expected an expression after infix function '$name'")
                return lhs
            }
            val rhs = parseOperators(prec)
            if (name == "until") {
                val range = RangeExpr(loc, RangeKind.Until, lhs, rhs, null)
                range.isUntilWord = true
                return range
            }
            if (name == "downTo") return RangeExpr(loc, RangeKind.DownTo, lhs, rhs, null)
            if (name == "step") {
                if (lhs is RangeExpr && lhs.step == null) {
                    lhs.step = rhs
                    return lhs
                }
                c.fail(loc, "'step' can only be applied to a range without a step")
                return lhs
            }
            val args = ArrayList<Expr>()
            args.add(rhs)
            return MemberCallExpr(loc, lhs, name, loc, ArrayList<TypeNode>(), args, true, false)
        }
        c.advance()
        val rhs = parseOperators(prec)
        return when (kind) {
            Tk.OrOr -> BinaryExpr(loc, BinaryOp.OrOr, lhs, rhs)
            Tk.AndAnd -> BinaryExpr(loc, BinaryOp.AndAnd, lhs, rhs)
            Tk.EqEq -> BinaryExpr(loc, BinaryOp.Eq, lhs, rhs)
            Tk.NotEq -> BinaryExpr(loc, BinaryOp.Ne, lhs, rhs)
            Tk.EqEqEq -> BinaryExpr(loc, BinaryOp.Identical, lhs, rhs)
            Tk.NotEqEq -> BinaryExpr(loc, BinaryOp.NotIdentical, lhs, rhs)
            Tk.Lt -> BinaryExpr(loc, BinaryOp.Lt, lhs, rhs)
            Tk.Gt -> BinaryExpr(loc, BinaryOp.Gt, lhs, rhs)
            Tk.Le -> BinaryExpr(loc, BinaryOp.Le, lhs, rhs)
            Tk.Ge -> BinaryExpr(loc, BinaryOp.Ge, lhs, rhs)
            Tk.KwIn -> BinaryExpr(loc, BinaryOp.In, lhs, rhs)
            Tk.DotDot -> RangeExpr(loc, RangeKind.Inclusive, lhs, rhs, null)
            Tk.DotDotLt -> RangeExpr(loc, RangeKind.Until, lhs, rhs, null)
            Tk.Plus -> BinaryExpr(loc, BinaryOp.Add, lhs, rhs)
            Tk.Minus -> BinaryExpr(loc, BinaryOp.Sub, lhs, rhs)
            Tk.Star -> BinaryExpr(loc, BinaryOp.Mul, lhs, rhs)
            Tk.Slash -> BinaryExpr(loc, BinaryOp.Div, lhs, rhs)
            Tk.Percent -> BinaryExpr(loc, BinaryOp.Rem, lhs, rhs)
            else -> lhs
        }
    }

    private fun parsePrefix(): Expr {
        val loc = c.cur().loc
        val k = c.cur().kind
        if (k == Tk.Minus) {
            if (!c.enter(1)) return c.dummyExpr()
            c.advance()
            val operand = parsePrefix()
            c.leave(1)
            if (operand is IntLitExpr && !operand.negative) {
                operand.negative = true
                return operand
            }
            if (operand is DoubleLitExpr) {
                operand.value = -operand.value
                return operand
            }
            return UnaryExpr(loc, UnaryOp.Neg, operand)
        }
        if (k == Tk.Plus || k == Tk.Bang) {
            val op = if (k == Tk.Plus) UnaryOp.Plus else UnaryOp.Not
            if (!c.enter(1)) return c.dummyExpr()
            c.advance()
            val operand = parsePrefix()
            c.leave(1)
            return UnaryExpr(loc, op, operand)
        }
        if (k == Tk.PlusPlus || k == Tk.MinusMinus) {
            val inc = k == Tk.PlusPlus
            if (!c.enter(1)) return c.dummyExpr()
            c.advance()
            val target = parsePrefix()
            c.leave(1)
            return IncDecExpr(loc, inc, true, target)
        }
        return parsePostfix()
    }

    internal fun parseCallArgs(): ArrayList<Expr> {
        val args = ArrayList<Expr>()
        c.expect(Tk.LParen, "")
        c.pushNl(true)
        while (!c.at(Tk.RParen) && !c.at(Tk.RBrace) && !c.at(Tk.Eof) && !c.failed()) {
            args.add(parseExpr())
            if (!c.at(Tk.Comma)) break
            c.advance()
        }
        c.expect(Tk.RParen, "to close the argument list")
        c.popNl()
        return args
    }

    internal fun parseLambda(): Expr {
        if (!c.enter(1)) return c.dummyExpr()
        val r = parseLambdaInner()
        c.leave(1)
        return r
    }

    private fun parseLambdaInner(): Expr {
        val loc = c.cur().loc
        c.expect(Tk.LBrace, "")
        val hasArrow = c.hasLambdaArrow()
        val params = ArrayList<LambdaParam>()
        if (hasArrow) {
            c.pushNl(true)
            while (!c.at(Tk.Arrow) && !c.failed()) {
                val p = c.expect(Tk.Ident, "(lambda parameter name)")
                if (c.failed()) break
                var pt: TypeNode? = null
                if (c.at(Tk.Colon)) {
                    c.advance()
                    pt = parser.types.parseType()
                }
                params.add(LambdaParam(p.loc, p.text, pt))
                if (!c.at(Tk.Comma)) break
                c.advance()
            }
            c.expect(Tk.Arrow, "in lambda")
            c.popNl()
        }
        c.pushNl(false)
        val stmts = parser.stmts.parseStmtList()
        val rb = c.cur().loc
        c.expect(Tk.RBrace, "to close the lambda")
        c.popNl()
        return LambdaExpr(loc, params, hasArrow, BlockExpr(loc, stmts, rb))
    }

    private fun parsePostfix(): Expr {
        var e = parsePrimary()
        var chain = 0
        while (!c.failed()) {
            val isOp = c.at(Tk.Dot) || c.at(Tk.QuestionDot) ||  // a newline before '.' or '?.' is allowed
                (!c.nl() && (c.at(Tk.LBracket) || (c.at(Tk.Bang) && c.peek(1).kind == Tk.Bang) || c.at(Tk.LParen) ||
                           c.at(Tk.PlusPlus) || c.at(Tk.MinusMinus))) ||
                (!c.cur().nlBefore && c.at(Tk.LBrace))
            if (!isOp) break
            // Postfix chains nest to the left: count them as depth too.
            chain++
            if (!c.enter(chain)) return e
            val next = parsePostfixOp(e)
            c.leave(chain)
            if (next == null) return e
            e = next
        }
        return e
    }

    // One postfix operation applied to `e`; null after an error.
    private fun parsePostfixOp(e: Expr): Expr? {
        if (c.at(Tk.Dot) || c.at(Tk.QuestionDot)) {
            val safe = c.at(Tk.QuestionDot)
            val dotLoc = c.cur().loc
            c.advance()
            val name = c.expect(Tk.Ident, if (safe) "after '?.'" else "after '.'")
            // Keep the receiver of a member that is still being typed (`s.`), for tools.
            if (c.failed()) return MemberExpr(e.loc, e, "", dotLoc, safe)
            if (c.at(Tk.Lt) && !c.nl() && c.typeArgsThenCall(0)) {
                val targs = ArrayList<TypeNode>()
                c.advance()
                c.pushNl(true)
                while (!c.failed()) {
                    targs.add(parser.types.parseType())
                    if (!c.at(Tk.Comma)) break
                    c.advance()
                    if (c.typeListEnds("(type name)")) break
                }
                c.expect(Tk.Gt, "to close the type arguments")
                c.popNl()
                val args = if (c.at(Tk.LParen) && !c.cur().nlBefore) parseCallArgs() else ArrayList<Expr>()
                val trailing = c.at(Tk.LBrace) && !c.cur().nlBefore
                if (trailing) args.add(parseLambda())
                val call = MemberCallExpr(e.loc, e, name.text, name.loc, targs, args, false, safe)
                call.trailingLambda = trailing
                return call
            }
            if ((c.at(Tk.LParen) && !c.nl()) || (c.at(Tk.LBrace) && !c.cur().nlBefore)) {
                val args = if (c.at(Tk.LParen)) parseCallArgs() else ArrayList<Expr>()
                val trailing = c.at(Tk.LBrace) && !c.cur().nlBefore
                if (trailing) args.add(parseLambda())
                val call = MemberCallExpr(e.loc, e, name.text, name.loc, ArrayList<TypeNode>(), args, false, safe)
                call.trailingLambda = trailing
                return call
            }
            return MemberExpr(e.loc, e, name.text, name.loc, safe)
        }
        if (c.at(Tk.LBracket)) {
            val loc = c.cur().loc
            c.advance()
            c.pushNl(true)
            val indices = ArrayList<Expr>()
            indices.add(parseExpr())
            while (c.at(Tk.Comma)) {
                c.advance()
                if (c.at(Tk.RBracket)) break
                indices.add(parseExpr())
            }
            c.expect(Tk.RBracket, "to close the index")
            c.popNl()
            return IndexExpr(loc, e, indices)
        }
        if (c.at(Tk.Bang)) {
            val loc = c.cur().loc
            c.advance()
            c.advance()
            return NotNullExpr(loc, e)
        }
        if (c.at(Tk.LParen)) {
            val loc = c.cur().loc
            val args = parseCallArgs()
            val trailing = c.at(Tk.LBrace) && !c.cur().nlBefore
            if (trailing) args.add(parseLambda())
            return makeCall(e, loc, args, trailing)
        }
        if (c.at(Tk.LBrace)) {
            val loc = c.cur().loc
            val args = ArrayList<Expr>()
            args.add(parseLambda())
            return makeCall(e, loc, args, true)
        }
        val loc = c.cur().loc
        val inc = c.at(Tk.PlusPlus)
        c.advance()
        return IncDecExpr(loc, inc, false, e)
    }

    // `e(args)`, with the `(` or `{` at `loc`.
    private fun makeCall(e: Expr, loc: SourceLoc, args: ArrayList<Expr>, trailing: Boolean): Expr {
        if (e is NameExpr) {
            val call = CallExpr(e.loc, e.name, ArrayList<TypeNode>(), args)
            call.trailingLambda = trailing
            return call
        }
        val invoke = InvokeExpr(loc, e, args)
        invoke.trailingLambda = trailing
        return invoke
    }

    private fun startsExpr(k: Tk): Boolean = when (k) {
        Tk.IntLit, Tk.DoubleLit, Tk.StringLit, Tk.TemplateStart, Tk.CharLit, Tk.Ident,
        Tk.KwTrue, Tk.KwFalse, Tk.KwNull, Tk.KwThis, Tk.KwSuper,
        Tk.KwIf, Tk.KwWhen, Tk.KwReturn, Tk.KwBreak, Tk.KwContinue, Tk.KwTry, Tk.KwThrow,
        Tk.LParen, Tk.LBrace, Tk.Minus, Tk.Plus, Tk.Bang, Tk.PlusPlus, Tk.MinusMinus -> true
        else -> false
    }

    private fun parseTemplate(): Expr {
        val loc = c.cur().loc
        c.advance()
        val parts = ArrayList<Expr>()
        // The parts become a left-associative '+' chain: count them as depth.
        var chain = 0
        while (!c.failed() && !c.at(Tk.TemplateEnd)) {
            if (!c.enter(1)) return c.dummyExpr()
            chain++
            if (c.at(Tk.StringLit)) {
                parts.add(StringLitExpr(c.cur().loc, c.cur().strValue))
                c.advance()
            } else {
                c.expect(Tk.TemplateExprStart, "in the string")
                c.pushNl(true)
                parts.add(parseExpr())
                c.popNl()
                c.expect(Tk.TemplateExprEnd, "to close the string template")
            }
        }
        c.leave(chain)
        val endLoc = c.expect(Tk.TemplateEnd, "").loc
        val template = TemplateExpr(loc, parts)
        template.endLoc = endLoc
        return template
    }

    // After '(': a parenthesized expression or a tuple.
    private fun parseParenRest(loc: SourceLoc): Expr {
        val names = ArrayList<String>()
        val elems = ArrayList<Expr>()
        while (!c.failed()) {
            if (c.at(Tk.Ident) && c.peek(1).kind == Tk.Assign) {
                names.add(c.cur().text)
                c.advance()
                c.advance()
            }
            elems.add(parseExpr())
            if (!c.at(Tk.Comma)) break
            c.advance()
            if (elems.size() > 1 && c.at(Tk.RParen)) break
        }
        if (elems.size() == 1 && names.isEmpty()) {
            c.expect(Tk.RParen, "to close the parenthesized expression")
            return elems[0]
        }
        c.expect(Tk.RParen, "to close the tuple")
        if (c.failed()) return c.dummyExpr()
        if (!names.isEmpty() && names.size() != elems.size()) c.fail("name every field of a tuple or none")
        parser.types.tupleShape(names, elems.size(), loc)
        return TupleExpr(loc, names, elems)
    }

    private fun parsePrimary(): Expr {
        val t = c.cur()
        val loc = t.loc
        return when (t.kind) {
            Tk.IntLit -> {
                c.advance()
                IntLitExpr(loc, t.intValue, false, t.longSuffix, t.unsignedSuffix)
            }
            Tk.DoubleLit -> {
                c.advance()
                DoubleLitExpr(loc, t.doubleValue)
            }
            Tk.KwTrue -> {
                c.advance()
                BoolLitExpr(loc, true)
            }
            Tk.KwFalse -> {
                c.advance()
                BoolLitExpr(loc, false)
            }
            Tk.StringLit -> {
                c.advance()
                StringLitExpr(loc, t.strValue)
            }
            Tk.TemplateStart -> parseTemplate()
            Tk.CharLit -> {
                c.advance()
                CharLitExpr(loc, t.charValue)
            }
            Tk.KwNull -> {
                c.advance()
                NullLitExpr(loc)
            }
            Tk.KwThis -> {
                c.advance()
                ThisExpr(loc)
            }
            Tk.KwSuper -> {
                c.fail("'super' is not supported: classes are final and have no supertype; call the trait method " +
                    "directly")
                c.dummyExpr()
            }
            Tk.Ident -> {
                if (c.peek(1).kind == Tk.Lt && c.typeArgsThenCall(1)) {
                    if (!c.enter(1)) return c.dummyExpr()
                    val callee = t.text
                    c.advance()
                    c.advance() // '<'
                    val targs = ArrayList<TypeNode>()
                    c.pushNl(true)
                    while (!c.failed()) {
                        targs.add(parser.types.parseType())
                        if (!c.at(Tk.Comma)) break
                        c.advance()
                        if (c.typeListEnds("(type name)")) break
                    }
                    c.expect(Tk.Gt, "to close the type arguments")
                    c.popNl()
                    // In a `constructor fun` of `callee`, `callee<...> { ... }` is an object literal.
                    if (!c.failed() && callee == parser.ctorClass && c.at(Tk.LBrace) && !c.cur().nlBefore) {
                        val lit = parseObjectLit(loc, callee, targs)
                        c.leave(1)
                        return lit
                    }
                    val args = if (c.at(Tk.LParen) && !c.cur().nlBefore) parseCallArgs() else ArrayList<Expr>()
                    val trailing = c.at(Tk.LBrace) && !c.cur().nlBefore
                    if (trailing) args.add(parseLambda())
                    c.leave(1)
                    val call = CallExpr(loc, callee, targs, args)
                    call.trailingLambda = trailing
                    call
                } else if (c.peek(1).kind == Tk.Lt && c.typeArgsThenDotCall(1)) {
                    // `Box<Int>.of(1)`: the type a constructor function is called on.
                    if (!c.enter(1)) return c.dummyExpr()
                    c.advance()
                    c.advance() // '<'
                    val targs = ArrayList<TypeNode>()
                    c.pushNl(true)
                    while (!c.failed()) {
                        targs.add(parser.types.parseType())
                        if (!c.at(Tk.Comma)) break
                        c.advance()
                        if (c.typeListEnds("(type name)")) break
                    }
                    c.expect(Tk.Gt, "to close the type arguments")
                    c.popNl()
                    c.leave(1)
                    TypeRefExpr(loc, TypeNode(t.text, loc, targs, false))
                } else {
                    c.advance()
                    // In a `constructor fun` of `Name`, `Name { ... }` is an object literal.
                    if (t.text == parser.ctorClass && c.at(Tk.LBrace) && !c.cur().nlBefore) {
                        parseObjectLit(loc, t.text, ArrayList<TypeNode>())
                    } else {
                        NameExpr(loc, t.text)
                    }
                }
            }
            Tk.LParen -> {
                if (!c.enter(1)) return c.dummyExpr()
                c.advance()
                c.pushNl(true)
                val e = parseParenRest(loc)
                c.popNl()
                c.leave(1)
                e
            }
            Tk.KwIf -> parseIf()
            Tk.KwWhen -> parseWhen()
            Tk.KwReturn -> {
                c.advance()
                if (c.at(Tk.At)) c.fail("labeled returns are not supported yet")
                val v = if (!c.nl() && startsExpr(c.cur().kind)) parseExpr() else null
                ReturnExpr(loc, v)
            }
            Tk.KwBreak -> {
                c.advance()
                if (c.at(Tk.At)) c.fail("labeled break/continue is not supported yet")
                BreakExpr(loc)
            }
            Tk.KwContinue -> {
                c.advance()
                if (c.at(Tk.At)) c.fail("labeled break/continue is not supported yet")
                ContinueExpr(loc)
            }
            Tk.LBrace -> parseLambda()
            Tk.KwTry -> parseTry()
            Tk.KwThrow -> {
                c.advance()
                ThrowExpr(loc, parseExpr())
            }
            Tk.KwObject -> {
                if (c.peek(1).kind == Tk.Ident) c.fail("an object can only be declared at the top level")
                else c.fail("anonymous 'object' expressions are not supported yet")
                c.dummyExpr()
            }
            Tk.KwWhile, Tk.KwDo, Tk.KwFor -> {
                c.fail("'${t.text}' is a statement and cannot be used as an expression")
                c.dummyExpr()
            }
            Tk.KwVal, Tk.KwVar -> {
                c.fail("a declaration is not allowed here")
                c.dummyExpr()
            }
            else -> {
                c.fail("expected an expression, found ${c.describe(t)}")
                c.dummyExpr()
            }
        }
    }

    // `{ name = value, other, ... }` after the type name of an object literal (the cursor is at the '{'). Fields are
    // separated by ',' or a newline; `{}` has none; `name` alone reads the local or parameter of that name.
    private fun parseObjectLit(loc: SourceLoc, typeName: String, typeArgs: ArrayList<TypeNode>): Expr {
        val fields = ArrayList<FieldInit>()
        if (!c.enter(1)) return c.dummyExpr()
        val lbrace = c.cur().loc
        c.advance()  // '{'
        c.pushNl(false)
        while (!c.at(Tk.RBrace) && !c.at(Tk.Eof) && !c.failed()) {
            val name = c.expect(Tk.Ident, "(a field name of the object literal)")
            if (c.failed()) break
            var value: Expr? = null
            if (c.at(Tk.Assign) && !c.nl()) {
                c.advance()
                value = parseExpr()
                if (c.failed()) break
            }
            fields.add(FieldInit(name.text, name.loc, value))
            if (c.at(Tk.Comma)) {
                c.advance()
            } else if (!c.at(Tk.RBrace) && !c.cur().nlBefore) {
                c.fail("expected ',' or a newline after the field '${name.text}', found ${c.describe(c.cur())}")
            }
        }
        val rbrace = c.cur().loc
        c.expect(Tk.RBrace, "to close the object literal")
        c.popNl()
        c.leave(1)
        val literal = ObjectLitExpr(loc, typeName, typeArgs, fields)
        literal.lbrace = lbrace
        literal.rbrace = rbrace
        return literal
    }

    // `try f()`, `try? f()`, `try! f()` and `try f() catch { ... }`. The operand
    // binds like a prefix operator's, so `try? f() ?: x` is `(try? f()) ?: x`.
    private fun parseTry(): Expr {
        val loc = c.cur().loc
        c.advance()  // 'try'
        var kind = TryKind.Propagate
        if (c.at(Tk.Question) && !c.cur().nlBefore) {
            kind = TryKind.OrNull
            c.advance()
        } else if (c.at(Tk.Bang) && !c.cur().nlBefore) {
            kind = TryKind.OrTrap
            c.advance()
        }
        if (c.at(Tk.LBrace)) {
            if (kind != TryKind.Propagate) {
                c.fail("'try?' and 'try!' apply to a call, not to a block")
                return c.dummyExpr()
            }
            return parseTryBlock(loc)
        }
        if (!c.enter(1)) return c.dummyExpr()
        val operand = parsePrefix()
        var handler: WhenExpr? = null
        if (!c.failed() && c.at(Tk.Ident) && c.cur().text == "catch" && c.peek(1).kind == Tk.LBrace) {
            if (kind != TryKind.Propagate) c.fail("'catch' cannot follow 'try?' or 'try!'")
            kind = TryKind.Catch
            handler = parseCatch(loc)
        }
        c.leave(1)
        return TryExpr(loc, kind, operand, handler)
    }

    // The rest of `try { ... } catch (e: T) { ... }`, from its `{`.
    private fun parseTryBlock(loc: SourceLoc): Expr {
        val body = parser.stmts.parseBlock()
        val catches = ArrayList<CatchClause>()
        while (!c.failed() && c.at(Tk.Ident) && c.cur().text == "catch" &&
            (c.peek(1).kind == Tk.LParen || c.peek(1).kind == Tk.LBrace)) {
            val clauseLoc = c.cur().loc
            c.advance()  // 'catch'
            c.expect(Tk.LParen, "after 'catch', as in 'catch (e: SomeException)'")
            c.pushNl(true)
            val name = c.expect(Tk.Ident, "to name the caught exception")
            c.expect(Tk.Colon, "and the type of the exceptions to catch")
            val typeNode = parser.types.parseType()
            c.expect(Tk.RParen, "to close the 'catch' parameter")
            c.popNl()
            if (c.failed()) return c.dummyExpr()
            val clause = parser.stmts.parseBlock()
            catches.add(CatchClause(clauseLoc, name.text, name.loc, typeNode, clause))
        }
        if (c.failed()) return c.dummyExpr()
        if (c.at(Tk.Ident) && c.cur().text == "finally" && c.peek(1).kind == Tk.LBrace) {
            c.fail("'finally' is not supported yet")
            return c.dummyExpr()
        }
        if (catches.isEmpty()) {
            c.fail(loc, "a 'try' block needs at least one 'catch (e: SomeException)' clause")
            return c.dummyExpr()
        }
        return TryBlockExpr(loc, body, catches)
    }

    // The branches of `catch { ... }`, as a `when` on `ex`.
    private fun parseCatch(tryLoc: SourceLoc): WhenExpr {
        val loc = c.cur().loc
        c.advance()  // 'catch'
        val lbrace = c.cur().loc
        c.expect(Tk.LBrace, "to open the 'catch' body")
        c.pushNl(false)
        val branches = ArrayList<WhenBranch>()
        while (!c.at(Tk.RBrace) && !c.at(Tk.Eof) && !c.failed()) {
            if (c.at(Tk.Semi)) {
                c.advance()
                continue
            }
            val brLoc = c.cur().loc
            var isElse = false
            val conds = ArrayList<WhenCond>()
            if (c.at(Tk.KwElse)) {
                isElse = true
                c.advance()
            } else {
                while (!c.failed()) {
                    if (!c.at(Tk.KwIs)) {
                        c.fail("'catch' branches are 'is ErrorType -> ...' or 'else -> ...'")
                        break
                    }
                    c.advance()
                    c.pushNl(true)
                    val tn = parser.types.parseType()
                    c.popNl()
                    conds.add(WhenCond(WhenCondKind.Is, null, tn))
                    if (!c.at(Tk.Comma)) break
                    c.advance()
                    if (c.at(Tk.Arrow)) break
                }
            }
            c.expect(Tk.Arrow, "in 'catch' branch")
            val body = parser.stmts.parseControlBody()
            branches.add(WhenBranch(brLoc, isElse, conds, body))
            if (!c.at(Tk.Semi) && !c.at(Tk.RBrace) && !c.at(Tk.Eof) && !c.cur().nlBefore) {
                c.fail("unexpected ${c.describe(c.cur())}; use ';' or a newline to separate 'catch' branches")
            }
        }
        val rbrace = c.cur().loc
        c.expect(Tk.RBrace, "to close the 'catch' body")
        c.popNl()
        val handler = WhenExpr(tryLoc, NameExpr(loc, "ex"), null, branches)
        handler.lbrace = lbrace
        handler.rbrace = rbrace
        return handler
    }

    private fun parseIf(): Expr {
        if (!c.enter(1)) return c.dummyExpr()
        val r = parseIfInner()
        c.leave(1)
        return r
    }

    private fun parseIfInner(): Expr {
        val loc = c.cur().loc
        c.advance()
        val cond = parser.stmts.parseParenCond("if")
        val thenBr = parser.stmts.parseControlBody()
        if (c.at(Tk.Semi) && c.peek(1).kind == Tk.KwElse) c.advance()
        var elseBr: Expr? = null
        if (c.at(Tk.KwElse)) {
            c.advance()
            elseBr = parser.stmts.parseControlBody()
        }
        return IfExpr(loc, cond, thenBr, elseBr)
    }

    private fun parseWhen(): Expr {
        if (!c.enter(1)) return c.dummyExpr()
        val r = parseWhenInner()
        c.leave(1)
        return r
    }

    private fun parseWhenInner(): Expr {
        val loc = c.cur().loc
        c.advance()
        var subject: Expr? = null
        var subjectVar: VarDeclStmt? = null
        if (c.at(Tk.LParen)) {
            c.advance()
            c.pushNl(true)
            if (c.at(Tk.KwVal)) {
                val vloc = c.cur().loc
                c.advance()
                val vname = c.expect(Tk.Ident, "(variable name)")
                var vtype: TypeNode? = null
                if (c.at(Tk.Colon)) {
                    c.advance()
                    vtype = parser.types.parseType()
                }
                c.expect(Tk.Assign, "in 'when' subject declaration")
                val initExpr = parseExpr()
                subjectVar = VarDeclStmt(vloc, true, vname.text, vtype, initExpr)
            } else {
                subject = parseExpr()
            }
            c.expect(Tk.RParen, "to close the 'when' subject")
            c.popNl()
        }
        val lbrace = c.cur().loc
        c.expect(Tk.LBrace, "to open the 'when' body")
        c.pushNl(false)
        val branches = ArrayList<WhenBranch>()
        while (!c.at(Tk.RBrace) && !c.at(Tk.Eof) && !c.failed()) {
            if (c.at(Tk.Semi)) {
                c.advance()
                continue
            }
            val brLoc = c.cur().loc
            var isElse = false
            val conds = ArrayList<WhenCond>()
            if (c.at(Tk.KwElse)) {
                isElse = true
                c.advance()
            } else {
                while (!c.failed()) {
                    var ckind = WhenCondKind.Value
                    var cexpr: Expr? = null
                    var ctype: TypeNode? = null
                    if (c.at(Tk.KwIn)) {
                        ckind = WhenCondKind.In
                        c.advance()
                    } else if (c.at(Tk.Bang) && c.peek(1).kind == Tk.KwIn) {
                        ckind = WhenCondKind.NotIn
                        c.advance()
                        c.advance()
                    } else if (c.at(Tk.KwIs)) {
                        ckind = WhenCondKind.Is
                        c.advance()
                        c.pushNl(true)
                        ctype = parser.types.parseType()
                        c.popNl()
                    } else if (c.at(Tk.Bang) && c.peek(1).kind == Tk.KwIs) {
                        ckind = WhenCondKind.NotIs
                        c.advance()
                        c.advance()
                        c.pushNl(true)
                        ctype = parser.types.parseType()
                        c.popNl()
                    }
                    if (ckind != WhenCondKind.Is && ckind != WhenCondKind.NotIs) {
                        c.pushNl(true)
                        cexpr = parseExpr()
                        c.popNl()
                    }
                    conds.add(WhenCond(ckind, cexpr, ctype))
                    if (!c.at(Tk.Comma)) break
                    c.advance()
                    if (c.at(Tk.Arrow)) break
                }
            }
            c.expect(Tk.Arrow, "in 'when' branch")
            val body = parser.stmts.parseControlBody()
            branches.add(WhenBranch(brLoc, isElse, conds, body))
            if (!c.at(Tk.Semi) && !c.at(Tk.RBrace) && !c.at(Tk.Eof) && !c.cur().nlBefore) {
                c.fail("unexpected ${c.describe(c.cur())}; use ';' or a newline to separate 'when' branches")
            }
        }
        val rbrace = c.cur().loc
        c.expect(Tk.RBrace, "to close the 'when' body")
        c.popNl()
        val result = WhenExpr(loc, subject, subjectVar, branches)
        result.lbrace = lbrace
        result.rbrace = rbrace
        return result
    }
}
