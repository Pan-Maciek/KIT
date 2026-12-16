// Statements and blocks: declarations of locals, assignments and loops.

import kit.collection.*

import kit.core.*

class StmtParser(private val parser: Parser) {
    private val c: ParserCursor = parser.cursor

    internal fun parseBlock(): BlockExpr {
        if (!c.enter(1)) return BlockExpr(c.cur().loc, ArrayList<Stmt>(), c.cur().loc)
        val r = parseBlockInner()
        c.leave(1)
        return r
    }

    private fun parseBlockInner(): BlockExpr {
        val startLoc = c.cur().loc
        c.expect(Tk.LBrace, "")
        c.pushNl(false)
        val stmts = parseStmtList()
        val rb = c.cur().loc
        c.expect(Tk.RBrace, "to close the block")
        c.popNl()
        return BlockExpr(startLoc, stmts, rb)
    }

    // The statements of a block or lambda body, up to (not including) its '}'.
    internal fun parseStmtList(): ArrayList<Stmt> {
        val stmts = ArrayList<Stmt>()
        while (!c.at(Tk.RBrace) && !c.at(Tk.Eof)) {
            if (c.at(Tk.Semi)) {
                c.advance()
                continue
            }
            val start = c.mark()
            c.clearFailure()
            val st = parseStmt()
            if (c.failed()) {
                // What was read of a broken statement is kept, for tools.
                if (c.mark() > start) stmts.add(st)
                c.syncStmt(start)
                continue
            }
            stmts.add(st)
            if (!c.at(Tk.Semi) && !c.at(Tk.RBrace) && !c.at(Tk.Eof) && !c.cur().nlBefore) {
                c.fail("unexpected ${c.describe(c.cur())}; use ';' or a newline to separate statements")
                c.syncStmt(start)
            }
        }
        return stmts
    }

    private fun parseStmt(): Stmt {
        if (!c.enter(1)) return ExprStmt(c.cur().loc, c.dummyExpr())
        val r = parseStmtInner()
        c.leave(1)
        return r
    }

    private fun parseStmtInner(): Stmt {
        val k = c.cur().kind
        if (k == Tk.KwVal || k == Tk.KwVar) {
            return if (c.peek(1).kind == Tk.LParen) parseDestructure() else parseVarDecl()
        }
        // `ref var p = place`: a reference to a struct where it is stored.
        if (k == Tk.Ident && c.cur().text == "ref" && !c.peek(1).nlBefore &&
            (c.peek(1).kind == Tk.KwVar || c.peek(1).kind == Tk.KwVal)) {
            if (c.peek(1).kind == Tk.KwVal) c.fail("only 'ref var' is supported")
            val refLoc = c.cur().loc
            c.advance()
            val v = parseVarDecl()
            v.isRef = true
            v.startLoc = refLoc
            return v
        }
        if (k == Tk.KwWhile) return parseWhile()
        if (k == Tk.KwDo) return parseDoWhile()
        if (k == Tk.KwFor) return parseFor()
        val loc = c.cur().loc
        val e = parser.exprs.parseExpr()
        if (c.failed()) return ExprStmt(loc, e)
        var assign = true
        var op: BinaryOp? = null
        when (c.cur().kind) {
            Tk.Assign -> {}
            Tk.PlusAssign -> op = BinaryOp.Add
            Tk.MinusAssign -> op = BinaryOp.Sub
            Tk.StarAssign -> op = BinaryOp.Mul
            Tk.SlashAssign -> op = BinaryOp.Div
            Tk.PercentAssign -> op = BinaryOp.Rem
            else -> assign = false
        }
        if (assign && !c.nl()) {
            val aloc = c.cur().loc
            c.advance()
            val v = parser.exprs.parseExpr()
            return AssignStmt(aloc, op, e, v)
        }
        return ExprStmt(loc, e)
    }

    private fun parseDestructure(): Stmt {
        val loc = c.cur().loc
        val isVal = c.at(Tk.KwVal)
        c.advance()
        c.advance()  // '('
        c.pushNl(true)
        val names = ArrayList<DestructureName>()
        while (!c.failed()) {
            val name = c.expect(Tk.Ident, "(variable name)")
            names.add(DestructureName(name.text, name.loc))
            if (!c.at(Tk.Comma)) break
            c.advance()
            if (c.at(Tk.RParen)) break
        }
        c.expect(Tk.RParen, "to close the destructured names")
        c.popNl()
        if (!c.failed() && (!c.at(Tk.Assign) || c.nl())) c.fail("a destructuring declaration must be initialized")
        if (c.failed()) return ExprStmt(loc, c.dummyExpr())
        c.advance()
        return DestructureStmt(loc, isVal, names, parser.exprs.parseExpr())
    }

    private fun parseVarDecl(): VarDeclStmt {
        val isVal = c.at(Tk.KwVal)
        val kwLoc = c.cur().loc
        c.advance()
        val name = c.expect(Tk.Ident, "(variable name)")
        val vname = if (name.kind == Tk.Ident) name.text else ""
        var tn: TypeNode? = null
        if (c.at(Tk.Colon)) {
            c.advance()
            tn = parser.types.parseType()
        }
        if (!c.at(Tk.Assign) || c.nl()) {
            c.fail("variable '${name.text}' must be initialized")
            return VarDeclStmt(name.loc, isVal, vname, tn, c.dummyExpr())
        }
        c.advance()
        val initExpr = parser.exprs.parseExpr()
        val decl = VarDeclStmt(name.loc, isVal, vname, tn, initExpr)
        decl.startLoc = kwLoc
        return decl
    }

    internal fun parseControlBody(): Expr {
        if (c.at(Tk.LBrace)) return parseBlock()
        val loc = c.cur().loc
        val s = parseStmt()
        if (s is ExprStmt) return s.expr
        val stmts = ArrayList<Stmt>()
        stmts.add(s)
        return BlockExpr(loc, stmts, loc)
    }

    internal fun parseParenCond(what: String): Expr {
        c.expect(Tk.LParen, "after '$what'")
        c.pushNl(true)
        val e = parser.exprs.parseExpr()
        c.expect(Tk.RParen, "to close the '$what' condition")
        c.popNl()
        return e
    }

    private fun parseLoopBody(): Expr {
        if (c.at(Tk.Semi)) return BlockExpr(c.cur().loc, ArrayList<Stmt>(), c.cur().loc)
        return parseControlBody()
    }

    private fun parseWhile(): Stmt {
        val loc = c.cur().loc
        c.advance()
        val cond = parseParenCond("while")
        val body = parseLoopBody()
        return WhileStmt(loc, cond, body)
    }

    private fun parseDoWhile(): Stmt {
        val loc = c.cur().loc
        c.advance()
        val body = if (c.at(Tk.KwWhile)) BlockExpr(c.cur().loc, ArrayList<Stmt>(), c.cur().loc) else parseControlBody()
        if (c.at(Tk.Semi) && c.peek(1).kind == Tk.KwWhile) c.advance()
        c.expect(Tk.KwWhile, "after the body of 'do'")
        val cond = parseParenCond("while")
        return DoWhileStmt(loc, body, cond)
    }

    private fun parseFor(): Stmt {
        val loc = c.cur().loc
        c.advance()
        c.expect(Tk.LParen, "after 'for'")
        c.pushNl(true)
        val vname = c.expect(Tk.Ident, "(loop variable)")
        var vtype: TypeNode? = null
        if (c.at(Tk.Colon)) {
            c.advance()
            vtype = parser.types.parseType()
        }
        c.expect(Tk.KwIn, "in for loop")
        val iter = parser.exprs.parseExpr()
        c.expect(Tk.RParen, "to close the for-loop header")
        c.popNl()
        val body = parseLoopBody()
        return ForStmt(loc, if (vname.kind == Tk.Ident) vname.text else "", vname.loc, vtype, iter, body)
    }
}
