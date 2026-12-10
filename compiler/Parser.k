// Recursive-descent + Pratt parser for .k source files.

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

class DeclMods {
    var isPrivate: Boolean = false
    var isExternal: Boolean = false
    var isEnum: Boolean = false
    var isOpen: Boolean = false
    var isAbstract: Boolean = false
    var isSealed: Boolean = false
    var isOverride: Boolean = false
    var isFinal: Boolean = false
    var nativeName: String = ""
}

private fun isSupportedMod(s: String): Boolean =
    s == "private" || s == "open" || s == "abstract" || s == "sealed" ||
    s == "enum" || s == "override" || s == "final" || s == "external"

private fun isUnsupportedMod(s: String): Boolean = when (s) {
    "data", "inner", "public", "internal", "protected", "lateinit",
    "const", "annotation", "inline", "value", "operator", "infix",
    "suspend", "tailrec", "companion", "vararg", "noinline", "crossinline",
    "expect", "actual" -> true
    else -> false
}

class Parser(val toks: ArrayList<Token>, val diags: Diagnostics) {
    private var pos: Int = 0
    private val nlIgnored: ArrayList<Boolean> = ArrayList<Boolean>()
    private var failed: Boolean = false

    init {
        nlIgnored.add(false)
    }

    private fun cur(): Token = toks[pos]

    private fun peek(ahead: Int): Token {
        val i = pos + ahead
        return if (i < toks.size()) toks[i] else toks[toks.size() - 1]
    }

    private fun at(k: Tk): Boolean = cur().kind == k

    private fun advance() {
        if (pos + 1 < toks.size()) pos++
    }

    private fun pushNl(ignore: Boolean) {
        nlIgnored.add(ignore)
    }

    private fun popNl() {
        nlIgnored.pop()
    }

    private fun nl(): Boolean = cur().nlBefore && !nlIgnored[nlIgnored.size() - 1]

    private fun describe(t: Token): String = when (t.kind) {
        Tk.Ident -> "identifier '" + t.text + "'"
        Tk.IntLit, Tk.DoubleLit -> "number '" + t.text + "'"
        Tk.Eof -> "end of file"
        else -> tkName(t.kind)
    }

    private fun failAt(loc: SourceLoc, msg: String) {
        if (!failed) {
            diags.error(loc, msg)
            failed = true
        }
    }

    private fun fail(msg: String) {
        if (!failed) {
            if (!at(Tk.Error)) diags.error(cur().loc, msg)
            failed = true
        }
    }

    private fun expect(k: Tk, ctx: String): Token {
        val t = cur()
        if (!at(k)) {
            if (ctx.isEmpty()) fail("expected " + tkName(k) + ", found " + describe(t))
            else fail("expected " + tkName(k) + " " + ctx + ", found " + describe(t))
            return t
        }
        advance()
        return t
    }

    private fun dummyExpr(): Expr = NullLitExpr(cur().loc)
    private fun dummyType(): TypeNode = TypeNode("<error>", cur().loc, ArrayList<TypeNode>(), false)

    private fun nextStartsDecl(ahead: Int): Boolean {
        val t = peek(ahead)
        val k = t.kind
        if (k == Tk.KwClass || k == Tk.KwInterface || k == Tk.KwFun ||
            k == Tk.KwVal || k == Tk.KwVar || k == Tk.KwObject) return true
        return k == Tk.Ident && isSupportedMod(t.text)
    }

    private fun syncTop(start: Int) {
        failed = false
        if (pos == start && !at(Tk.Eof)) advance()
        while (!at(Tk.Eof)) {
            val k = cur().kind
            if ((k == Tk.KwFun || k == Tk.KwClass || k == Tk.KwInterface ||
                 k == Tk.KwVal || k == Tk.KwVar || k == Tk.At) && (cur().nlBefore || pos == 0)) {
                return
            }
            advance()
        }
    }

    private fun syncStmt(start: Int) {
        failed = false
        if (pos == start && !at(Tk.RBrace) && !at(Tk.Eof)) advance()
        var depth = 0
        while (!at(Tk.Eof)) {
            if (depth == 0) {
                if (at(Tk.RBrace)) return
                if (at(Tk.Semi)) {
                    advance()
                    return
                }
                if (cur().nlBefore && pos != start) return
            }
            if (at(Tk.LBrace)) depth++
            if (at(Tk.RBrace)) depth--
            advance()
        }
    }

    private fun parseDeclMods(allowExternal: Boolean): DeclMods {
        val mods = DeclMods()
        while (at(Tk.At) && !failed) {
            advance()
            val name = expect(Tk.Ident, "annotation name after '@'")
            if (failed) return mods
            if (name.text != "Native") {
                fail("annotation '@" + name.text + "' is not supported yet")
                return mods
            }
            expect(Tk.LParen, "after '@Native'")
            if (failed) return mods
            pushNl(true)
            if (!at(Tk.StringLit)) {
                popNl()
                fail("expected a string literal in '@Native(\"...\")'")
                return mods
            }
            mods.nativeName = cur().strValue
            advance()
            expect(Tk.RParen, "to close '@Native(...)'")
            popNl()
        }
        while (!failed) {
            if (at(Tk.Ident) && isSupportedMod(cur().text) && nextStartsDecl(1)) {
                val m = cur().text
                if (m == "private") {
                    if (mods.isPrivate) fail("duplicate 'private' modifier")
                    mods.isPrivate = true
                } else if (m == "open") {
                    if (mods.isOpen) fail("duplicate 'open' modifier")
                    mods.isOpen = true
                } else if (m == "abstract") {
                    if (mods.isAbstract) fail("duplicate 'abstract' modifier")
                    mods.isAbstract = true
                } else if (m == "sealed") {
                    if (!allowExternal) fail("nested sealed types are not supported yet")
                    if (mods.isSealed) fail("duplicate 'sealed' modifier")
                    mods.isSealed = true
                } else if (m == "enum") {
                    if (!allowExternal) fail("nested enum classes are not supported yet")
                    if (mods.isEnum) fail("duplicate 'enum' modifier")
                    mods.isEnum = true
                } else if (m == "override") {
                    if (mods.isOverride) fail("duplicate 'override' modifier")
                    mods.isOverride = true
                } else if (m == "final") {
                    if (mods.isFinal) fail("duplicate 'final' modifier")
                    mods.isFinal = true
                } else if (m == "external") {
                    if (!allowExternal) fail("'external' is only allowed on top-level functions")
                    if (mods.isExternal) fail("duplicate 'external' modifier")
                    mods.isExternal = true
                }
                advance()
                continue
            }
            if (at(Tk.Ident) && isUnsupportedMod(cur().text)) {
                val nk = peek(1).kind
                if (nk == Tk.KwClass || nk == Tk.KwFun || nk == Tk.KwVal || nk == Tk.KwVar ||
                    nk == Tk.KwInterface || nk == Tk.KwObject || nk == Tk.Ident) {
                    fail("the '" + cur().text + "' modifier is not supported yet")
                    return mods
                }
            }
            break
        }
        return mods
    }

    fun parseFile(): AstFile {
        val file = AstFile()
        while (!at(Tk.Eof)) {
            if (at(Tk.Semi)) {
                advance()
                continue
            }
            val start = pos
            failed = false
            val mods = parseDeclMods(true)
            if (failed) {
                syncTop(start)
                continue
            }
            if (at(Tk.KwFun)) {
                if (mods.isEnum || mods.isOpen || mods.isAbstract || mods.isSealed || mods.isOverride || mods.isFinal) {
                    fail("inheritance modifiers are only allowed on class/interface members")
                } else {
                    val fn = parseFun(mods, false)
                    if (!failed) file.funs.add(fn)
                }
            } else if (at(Tk.KwClass)) {
                if (mods.isExternal || !mods.nativeName.isEmpty()) fail("'external'/'@Native' is only allowed on functions")
                else if (mods.isOverride) fail("'override' is not allowed on class declarations")
                else {
                    val cls = parseClass(mods)
                    if (!failed) file.classes.add(cls)
                }
            } else if (at(Tk.KwInterface)) {
                if (mods.isExternal || !mods.nativeName.isEmpty()) fail("'external'/'@Native' is only allowed on functions")
                else if (mods.isEnum || mods.isOpen || mods.isAbstract || mods.isOverride || mods.isFinal) fail("invalid modifier on interface declaration")
                else {
                    val cls = parseInterface(mods)
                    if (!failed) file.classes.add(cls)
                }
            } else if (at(Tk.KwVal) || at(Tk.KwVar)) {
                if (mods.isExternal || mods.isEnum || mods.isOpen || mods.isAbstract || mods.isSealed ||
                    mods.isOverride || mods.isFinal || !mods.nativeName.isEmpty()) {
                    fail("invalid modifier on top-level property")
                } else {
                    val g = parseGlobal(mods.isPrivate)
                    if (!failed) file.globals.add(g)
                }
            } else {
                fail("expected a top-level declaration, found " + describe(cur()))
            }
            if (failed) syncTop(start)
        }
        return file
    }

    private fun parseTypeParams(): ArrayList<TypeParam> {
        val params = ArrayList<TypeParam>()
        expect(Tk.Lt, "")
        pushNl(true)
        if (at(Tk.Gt)) {
            popNl()
            fail("expected a type parameter name")
            return params
        }
        while (!failed) {
            if (at(Tk.KwIn) || (at(Tk.Ident) && (cur().text == "out" || cur().text == "reified") && peek(1).kind == Tk.Ident)) {
                popNl()
                fail("type parameter modifier '" + cur().text + "' is not supported yet")
                return params
            }
            val t = expect(Tk.Ident, "(type parameter name)")
            if (failed) {
                popNl()
                return params
            }
            var bound: TypeNode? = null
            if (at(Tk.Colon)) {
                advance()
                bound = parseType()
            }
            params.add(TypeParam(t.text, t.loc, bound))
            if (!at(Tk.Comma)) break
            advance()
        }
        expect(Tk.Gt, "to close the type parameter list")
        popNl()
        return params
    }

    private fun parseType(): TypeNode {
        if (at(Tk.LParen)) {
            fail("function types are not supported yet")
            return dummyType()
        }
        val t = expect(Tk.Ident, "(type name)")
        if (failed) return dummyType()
        val args = ArrayList<TypeNode>()
        if (at(Tk.Lt) && !nl()) {
            advance()
            pushNl(true)
            while (!failed) {
                if (at(Tk.Star)) {
                    popNl()
                    fail("star projections are not supported")
                    return dummyType()
                }
                args.add(parseType())
                if (!at(Tk.Comma)) break
                advance()
            }
            expect(Tk.Gt, "to close the type arguments")
            popNl()
        }
        var nullable = false
        if (at(Tk.Question) && !nl()) {
            nullable = true
            advance()
        }
        return TypeNode(t.text, t.loc, args, nullable)
    }

    private fun parseGlobal(isPrivate: Boolean): GlobalDecl {
        val isVal = at(Tk.KwVal)
        advance()
        val name = expect(Tk.Ident, "(property name)")
        var tn: TypeNode? = null
        if (at(Tk.Colon)) {
            advance()
            tn = parseType()
        }
        if (!at(Tk.Assign) || nl()) {
            fail("property '" + name.text + "' must be initialized")
            return GlobalDecl(isVal, isPrivate, name.text, name.loc, tn, dummyExpr())
        }
        advance()
        val initExpr = parseExpr(kPrecNone)
        return GlobalDecl(isVal, isPrivate, name.text, name.loc, tn, initExpr)
    }

    private fun parseFun(mods: DeclMods, inInterface: Boolean): FunDecl {
        expect(Tk.KwFun, "")
        if (!mods.nativeName.isEmpty() && !mods.isExternal) {
            fail("'@Native' is only allowed on 'external fun' declarations")
        }
        val typeParams = if (at(Tk.Lt)) parseTypeParams() else ArrayList<TypeParam>()
        val name = expect(Tk.Ident, "(function name)")
        val params = ArrayList<ParamDecl>()
        expect(Tk.LParen, "")
        if (!failed) {
            pushNl(true)
            while (!at(Tk.RParen) && !failed) {
                if (at(Tk.KwVal) || at(Tk.KwVar)) {
                    fail("function parameters cannot be declared with 'val' or 'var'")
                    break
                }
                val pname = expect(Tk.Ident, "(parameter name)")
                expect(Tk.Colon, "after parameter name")
                val pt = parseType()
                params.add(ParamDecl(pname.text, pname.loc, pt))
                if (!at(Tk.Comma)) break
                advance()
            }
            expect(Tk.RParen, "")
            popNl()
        }
        var retType: TypeNode? = null
        if (at(Tk.Colon) && !failed) {
            advance()
            retType = parseType()
        }
        var body: Expr? = null
        var exprBody = false
        var isAbs = mods.isAbstract
        if (!failed) {
            if (mods.isExternal) {
                if (at(Tk.LBrace) || at(Tk.Assign)) fail("'external' functions cannot have a body")
            } else if (mods.isAbstract) {
                if (at(Tk.LBrace) || at(Tk.Assign)) fail("'abstract' functions cannot have a body")
            } else if (at(Tk.LBrace)) {
                body = parseBlock()
            } else if (at(Tk.Assign)) {
                advance()
                exprBody = true
                body = parseExpr(kPrecNone)
            } else if (inInterface) {
                isAbs = true
            } else {
                fail("expected function body ('{' or '='), found " + describe(cur()))
            }
        }
        return FunDecl(
            name.text, name.loc, typeParams, params, retType, body, exprBody,
            mods.isPrivate, mods.isExternal, mods.isOpen, isAbs, mods.isOverride, mods.isFinal, mods.nativeName
        )
    }

    private fun parseSupertypes(out: ArrayList<SuperTypeEntry>) {
        if (!at(Tk.Colon)) return
        advance()
        while (!failed) {
            val sname = expect(Tk.Ident, "(supertype name)")
            if (failed) return
            val targs = ArrayList<TypeNode>()
            if (at(Tk.Lt) && !nl()) {
                advance()
                pushNl(true)
                while (!failed) {
                    targs.add(parseType())
                    if (!at(Tk.Comma)) break
                    advance()
                }
                expect(Tk.Gt, "to close the type arguments")
                popNl()
            }
            var hasCtor = false
            var ctorArgs = ArrayList<Expr>()
            if (at(Tk.LParen) && !nl()) {
                hasCtor = true
                ctorArgs = parseCallArgs()
            }
            out.add(SuperTypeEntry(sname.text, sname.loc, targs, hasCtor, ctorArgs))
            if (!at(Tk.Comma)) break
            advance()
        }
    }

    private fun parseInterface(mods: DeclMods): ClassDecl {
        expect(Tk.KwInterface, "")
        val name = expect(Tk.Ident, "(interface name)")
        val tps = if (at(Tk.Lt) && !nl()) parseTypeParams() else ArrayList<TypeParam>()
        if (at(Tk.LParen)) fail("an interface cannot have a constructor")
        val supers = ArrayList<SuperTypeEntry>()
        if (!failed) parseSupertypes(supers)
        val entries = ArrayList<EnumEntryDecl>()
        val members = ArrayList<ClassMember>()
        if (!failed && at(Tk.LBrace)) parseClassBody(true, false, entries, members)
        return ClassDecl(
            name.text, name.loc, tps, mods.isPrivate, true,
            false, false, mods.isSealed, false,
            ArrayList<CtorParam>(), supers, entries, members
        )
    }

    private fun parseClass(mods: DeclMods): ClassDecl {
        expect(Tk.KwClass, "")
        val name = expect(Tk.Ident, "(class name)")
        val tps = if (at(Tk.Lt) && !nl()) {
            if (mods.isEnum) fail("enum classes cannot have type parameters")
            parseTypeParams()
        } else ArrayList<TypeParam>()
        val params = ArrayList<CtorParam>()
        if (!failed && at(Tk.LParen)) {
            advance()
            pushNl(true)
            while (!at(Tk.RParen) && !failed) {
                var priv = false
                if (at(Tk.Ident) && cur().text == "private" &&
                    (peek(1).kind == Tk.KwVal || peek(1).kind == Tk.KwVar)) {
                    priv = true
                    advance()
                }
                var kind = CtorParamKind.Plain
                if (at(Tk.KwVal)) {
                    kind = CtorParamKind.Val
                    advance()
                } else if (at(Tk.KwVar)) {
                    kind = CtorParamKind.Var
                    advance()
                }
                val pname = expect(Tk.Ident, "(parameter name)")
                expect(Tk.Colon, "after parameter name")
                val pt = parseType()
                params.add(CtorParam(kind, priv, pname.text, pname.loc, pt))
                if (!at(Tk.Comma)) break
                advance()
            }
            expect(Tk.RParen, "to close the constructor parameters")
            popNl()
        }
        val supers = ArrayList<SuperTypeEntry>()
        if (!failed) parseSupertypes(supers)
        val entries = ArrayList<EnumEntryDecl>()
        val members = ArrayList<ClassMember>()
        if (!failed && at(Tk.LBrace)) parseClassBody(false, mods.isEnum, entries, members)
        return ClassDecl(
            name.text, name.loc, tps, mods.isPrivate, false,
            mods.isOpen, mods.isAbstract, mods.isSealed, mods.isEnum,
            params, supers, entries, members
        )
    }

    private fun parseClassBody(
        inInterface: Boolean,
        isEnum: Boolean,
        entries: ArrayList<EnumEntryDecl>,
        members: ArrayList<ClassMember>
    ) {
        expect(Tk.LBrace, "")
        pushNl(false)
        if (isEnum) {
            while (!at(Tk.RBrace) && !at(Tk.Semi) && !at(Tk.Eof) && !failed) {
                val ename = expect(Tk.Ident, "(enum entry name)")
                val args = if (at(Tk.LParen) && !nl()) parseCallArgs() else ArrayList<Expr>()
                entries.add(EnumEntryDecl(ename.text, ename.loc, args))
                if (at(Tk.Comma)) {
                    advance()
                    continue
                }
                if (at(Tk.Semi) || at(Tk.RBrace) || at(Tk.Eof)) break
                fail("expected ',', ';' or '}' after enum entry")
            }
            if (at(Tk.Semi)) advance()
        }
        while (!at(Tk.RBrace) && !at(Tk.Eof)) {
            if (at(Tk.Semi)) {
                advance()
                continue
            }
            val start = pos
            failed = false
            val m = parseMember(inInterface)
            if (failed) {
                syncStmt(start)
                continue
            }
            if (m != null) members.add(m)
            if (!at(Tk.Semi) && !at(Tk.RBrace) && !at(Tk.Eof) && !cur().nlBefore) {
                fail("unexpected " + describe(cur()) + "; use ';' or a newline")
                syncStmt(start)
            }
        }
        expect(Tk.RBrace, "to close the class body")
        popNl()
    }

    private fun parseMember(inInterface: Boolean): ClassMember? {
        val mods = parseDeclMods(false)
        if (failed) return null
        if (at(Tk.KwFun)) {
            val fn = parseFun(mods, inInterface)
            return if (failed) null else ClassMember(ClassMemberKind.Method, null, null, fn)
        }
        if (at(Tk.KwVal) || at(Tk.KwVar)) {
            if (inInterface) {
                fail("properties in interfaces are not supported yet")
                return null
            }
            val isVal = at(Tk.KwVal)
            advance()
            val name = expect(Tk.Ident, "(property name)")
            var tn: TypeNode? = null
            if (at(Tk.Colon)) {
                advance()
                tn = parseType()
            }
            if (!at(Tk.Assign) || nl()) {
                fail("property '" + name.text + "' must be initialized")
                return null
            }
            advance()
            val initExpr = parseExpr(kPrecNone)
            val prop = PropertyDecl(isVal, mods.isPrivate, name.text, name.loc, tn, initExpr)
            return if (failed) null else ClassMember(ClassMemberKind.Property, prop, null, null)
        }
        if (at(Tk.Ident) && cur().text == "init" && peek(1).kind == Tk.LBrace) {
            if (inInterface) {
                fail("interfaces cannot have 'init' blocks")
                return null
            }
            advance()
            val blk = parseBlock()
            return if (failed) null else ClassMember(ClassMemberKind.Init, null, blk, null)
        }
        fail("expected a member declaration, found " + describe(cur()))
        return null
    }

    private fun parseBlock(): BlockExpr {
        val startLoc = cur().loc
        expect(Tk.LBrace, "")
        pushNl(false)
        val stmts = ArrayList<Stmt>()
        while (!at(Tk.RBrace) && !at(Tk.Eof)) {
            if (at(Tk.Semi)) {
                advance()
                continue
            }
            val start = pos
            failed = false
            val st = parseStmt()
            if (failed) {
                syncStmt(start)
                continue
            }
            stmts.add(st)
            if (!at(Tk.Semi) && !at(Tk.RBrace) && !at(Tk.Eof) && !cur().nlBefore) {
                fail("unexpected " + describe(cur()) + "; use ';' or a newline")
                syncStmt(start)
            }
        }
        val rb = cur().loc
        expect(Tk.RBrace, "to close the block")
        popNl()
        return BlockExpr(startLoc, stmts, rb)
    }

    private fun parseStmt(): Stmt {
        val k = cur().kind
        if (k == Tk.KwVal || k == Tk.KwVar) return parseVarDecl()
        if (k == Tk.KwWhile) return parseWhile()
        if (k == Tk.KwDo) return parseDoWhile()
        if (k == Tk.KwFor) return parseFor()
        val loc = cur().loc
        val e = parseExpr(kPrecNone)
        if (failed) return ExprStmt(loc, e)
        var assign = true
        var op: BinaryOp? = null
        when (cur().kind) {
            Tk.Assign -> {}
            Tk.PlusAssign -> op = BinaryOp.Add
            Tk.MinusAssign -> op = BinaryOp.Sub
            Tk.StarAssign -> op = BinaryOp.Mul
            Tk.SlashAssign -> op = BinaryOp.Div
            Tk.PercentAssign -> op = BinaryOp.Rem
            else -> assign = false
        }
        if (assign && !nl()) {
            val aloc = cur().loc
            advance()
            val v = parseExpr(kPrecNone)
            return AssignStmt(aloc, op, e, v)
        }
        return ExprStmt(loc, e)
    }

    private fun parseVarDecl(): VarDeclStmt {
        val isVal = at(Tk.KwVal)
        advance()
        val name = expect(Tk.Ident, "(variable name)")
        var tn: TypeNode? = null
        if (at(Tk.Colon)) {
            advance()
            tn = parseType()
        }
        if (!at(Tk.Assign) || nl()) {
            fail("variable '" + name.text + "' must be initialized")
            return VarDeclStmt(name.loc, isVal, name.text, tn, dummyExpr())
        }
        advance()
        val initExpr = parseExpr(kPrecNone)
        return VarDeclStmt(name.loc, isVal, name.text, tn, initExpr)
    }

    private fun parseControlBody(): Expr {
        if (at(Tk.LBrace)) return parseBlock()
        val loc = cur().loc
        val s = parseStmt()
        if (s is ExprStmt) return s.expr
        val stmts = ArrayList<Stmt>()
        stmts.add(s)
        return BlockExpr(loc, stmts, loc)
    }

    private fun parseParenCond(what: String): Expr {
        expect(Tk.LParen, "after '" + what + "'")
        pushNl(true)
        val e = parseExpr(kPrecNone)
        expect(Tk.RParen, "to close the '" + what + "' condition")
        popNl()
        return e
    }

    private fun parseLoopBody(): Expr {
        if (at(Tk.Semi)) return BlockExpr(cur().loc, ArrayList<Stmt>(), cur().loc)
        return parseControlBody()
    }

    private fun parseWhile(): Stmt {
        val loc = cur().loc
        advance()
        val cond = parseParenCond("while")
        val body = parseLoopBody()
        return WhileStmt(loc, cond, body)
    }

    private fun parseDoWhile(): Stmt {
        val loc = cur().loc
        advance()
        val body = if (at(Tk.KwWhile)) BlockExpr(cur().loc, ArrayList<Stmt>(), cur().loc) else parseControlBody()
        if (at(Tk.Semi) && peek(1).kind == Tk.KwWhile) advance()
        expect(Tk.KwWhile, "after the body of 'do'")
        val cond = parseParenCond("while")
        return DoWhileStmt(loc, body, cond)
    }

    private fun parseFor(): Stmt {
        val loc = cur().loc
        advance()
        expect(Tk.LParen, "after 'for'")
        pushNl(true)
        val vname = expect(Tk.Ident, "(loop variable)")
        var vtype: TypeNode? = null
        if (at(Tk.Colon)) {
            advance()
            vtype = parseType()
        }
        expect(Tk.KwIn, "in for loop")
        val iter = parseExpr(kPrecNone)
        expect(Tk.RParen, "to close the for-loop header")
        popNl()
        val body = parseLoopBody()
        return ForStmt(loc, vname.text, vname.loc, vtype, iter, body)
    }

    // --- Expressions ---

    private fun infixPrec(): Int {
        val t = cur()
        if (nl()) {
            if (t.kind != Tk.AndAnd && t.kind != Tk.OrOr && t.kind != Tk.Elvis) return kPrecNone
        }
        return when (t.kind) {
            Tk.OrOr -> kPrecDisj
            Tk.AndAnd -> kPrecConj
            Tk.EqEq, Tk.NotEq, Tk.EqEqEq, Tk.NotEqEq -> kPrecEquality
            Tk.Lt, Tk.Gt, Tk.Le, Tk.Ge -> kPrecComparison
            Tk.KwIn, Tk.KwIs -> kPrecNamedCheck
            Tk.Bang -> {
                val n = peek(1).kind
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

    private fun parseExpr(minPrec: Int): Expr {
        var lhs = parsePrefix()
        while (!failed) {
            val prec = infixPrec()
            if (prec == kPrecNone || prec <= minPrec) break
            lhs = parseInfix(lhs, prec)
        }
        return lhs
    }

    private fun parseInfix(lhs: Expr, prec: Int): Expr {
        val t = cur()
        val loc = t.loc
        val kind = t.kind
        if (kind == Tk.Elvis) {
            advance()
            return ElvisExpr(loc, lhs, parseExpr(prec))
        }
        if (kind == Tk.KwIs) {
            advance()
            return IsExpr(loc, lhs, parseType(), false)
        }
        if (kind == Tk.Bang) {
            advance()
            if (at(Tk.KwIs)) {
                advance()
                return IsExpr(loc, lhs, parseType(), true)
            }
            advance() // 'in'
            return BinaryExpr(loc, BinaryOp.NotIn, lhs, parseExpr(prec))
        }
        if (kind == Tk.KwAs) {
            advance()
            var safe = false
            if (at(Tk.Question) && !nl()) {
                safe = true
                advance()
            }
            return CastExpr(loc, lhs, parseType(), safe)
        }
        if (kind == Tk.Ident) {
            val name = t.text
            advance()
            if (nl()) {
                fail("expected an expression after infix function '" + name + "'")
                return lhs
            }
            val rhs = parseExpr(prec)
            if (name == "until") return RangeExpr(loc, RangeKind.Until, lhs, rhs, null)
            if (name == "downTo") return RangeExpr(loc, RangeKind.DownTo, lhs, rhs, null)
            if (name == "step") {
                if (lhs is RangeExpr && lhs.step == null) {
                    lhs.step = rhs
                    return lhs
                }
                failAt(loc, "'step' can only be applied to a range without a step")
                return lhs
            }
            val args = ArrayList<Expr>()
            args.add(rhs)
            return MemberCallExpr(loc, lhs, name, loc, ArrayList<TypeNode>(), args, true, false)
        }
        advance()
        val rhs = parseExpr(prec)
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
        val loc = cur().loc
        val k = cur().kind
        if (k == Tk.Minus) {
            advance()
            val operand = parsePrefix()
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
            advance()
            return UnaryExpr(loc, op, parsePrefix())
        }
        if (k == Tk.PlusPlus || k == Tk.MinusMinus) {
            val inc = k == Tk.PlusPlus
            advance()
            return IncDecExpr(loc, inc, true, parsePrefix())
        }
        return parsePostfix()
    }

    private fun parseCallArgs(): ArrayList<Expr> {
        val args = ArrayList<Expr>()
        expect(Tk.LParen, "")
        pushNl(true)
        while (!at(Tk.RParen) && !failed) {
            args.add(parseExpr(kPrecNone))
            if (!at(Tk.Comma)) break
            advance()
        }
        expect(Tk.RParen, "to close the argument list")
        popNl()
        return args
    }

    private fun typeArgsThenCall(startIdx: Int): Boolean {
        var depth = 0
        var i = startIdx
        var steps = 0
        while (steps < 256 && i < toks.size()) {
            val k = toks[i].kind
            if (k == Tk.Lt) {
                depth++
            } else if (k == Tk.Gt) {
                depth--
                if (depth == 0) {
                    return i + 1 < toks.size() && toks[i + 1].kind == Tk.LParen && !toks[i + 1].nlBefore
                }
            } else if (k != Tk.Ident && k != Tk.Comma && k != Tk.Question && k != Tk.Dot) {
                return false
            }
            i++
            steps++
        }
        return false
    }

    private fun parsePostfix(): Expr {
        var e = parsePrimary()
        while (!failed) {
            if (at(Tk.Dot) || at(Tk.QuestionDot)) {
                val safe = at(Tk.QuestionDot)
                advance()
                val name = expect(Tk.Ident, if (safe) "after '?.'" else "after '.'")
                if (failed) return e
                if (at(Tk.Lt) && !nl() && typeArgsThenCall(pos)) {
                    val targs = ArrayList<TypeNode>()
                    advance()
                    pushNl(true)
                    while (!failed) {
                        targs.add(parseType())
                        if (!at(Tk.Comma)) break
                        advance()
                    }
                    expect(Tk.Gt, "to close the type arguments")
                    popNl()
                    val args = parseCallArgs()
                    e = MemberCallExpr(e.loc, e, name.text, name.loc, targs, args, false, safe)
                    continue
                }
                if (!at(Tk.LParen) || nl()) {
                    e = MemberExpr(e.loc, e, name.text, name.loc, safe)
                    continue
                }
                val args = parseCallArgs()
                e = MemberCallExpr(e.loc, e, name.text, name.loc, ArrayList<TypeNode>(), args, false, safe)
                continue
            }
            if (nl()) break
            if (at(Tk.LBracket)) {
                val loc = cur().loc
                advance()
                pushNl(true)
                val idx = parseExpr(kPrecNone)
                expect(Tk.RBracket, "to close the index")
                popNl()
                e = IndexExpr(loc, e, idx)
                continue
            }
            if (at(Tk.Bang) && peek(1).kind == Tk.Bang) {
                val loc = cur().loc
                advance()
                advance()
                e = NotNullExpr(loc, e)
                continue
            }
            if (at(Tk.LParen)) {
                if (e is NameExpr) {
                    val args = parseCallArgs()
                    e = CallExpr(e.loc, e.name, ArrayList<TypeNode>(), args)
                    continue
                }
                fail("only named functions can be called")
                return e
            }
            if (at(Tk.PlusPlus) || at(Tk.MinusMinus)) {
                val loc = cur().loc
                val inc = at(Tk.PlusPlus)
                advance()
                e = IncDecExpr(loc, inc, false, e)
                continue
            }
            break
        }
        return e
    }

    private fun startsExpr(k: Tk): Boolean = when (k) {
        Tk.IntLit, Tk.DoubleLit, Tk.StringLit, Tk.CharLit, Tk.Ident,
        Tk.KwTrue, Tk.KwFalse, Tk.KwNull, Tk.KwThis, Tk.KwSuper,
        Tk.KwIf, Tk.KwWhen, Tk.KwReturn, Tk.KwBreak, Tk.KwContinue,
        Tk.LParen, Tk.LBrace, Tk.Minus, Tk.Plus, Tk.Bang, Tk.PlusPlus, Tk.MinusMinus -> true
        else -> false
    }

    private fun parsePrimary(): Expr {
        val t = cur()
        val loc = t.loc
        return when (t.kind) {
            Tk.IntLit -> {
                advance()
                IntLitExpr(loc, t.intValue, false, t.longSuffix, t.intOverflow)
            }
            Tk.DoubleLit -> {
                advance()
                DoubleLitExpr(loc, t.doubleValue)
            }
            Tk.KwTrue -> {
                advance()
                BoolLitExpr(loc, true)
            }
            Tk.KwFalse -> {
                advance()
                BoolLitExpr(loc, false)
            }
            Tk.StringLit -> {
                advance()
                StringLitExpr(loc, t.strValue)
            }
            Tk.CharLit -> {
                advance()
                CharLitExpr(loc, t.charValue)
            }
            Tk.KwNull -> {
                advance()
                NullLitExpr(loc)
            }
            Tk.KwThis -> {
                advance()
                ThisExpr(loc)
            }
            Tk.KwSuper -> {
                advance()
                SuperExpr(loc)
            }
            Tk.Ident -> {
                if (peek(1).kind == Tk.Lt && typeArgsThenCall(pos + 1)) {
                    val callee = t.text
                    advance()
                    advance() // '<'
                    val targs = ArrayList<TypeNode>()
                    pushNl(true)
                    while (!failed) {
                        targs.add(parseType())
                        if (!at(Tk.Comma)) break
                        advance()
                    }
                    expect(Tk.Gt, "to close the type arguments")
                    popNl()
                    val args = parseCallArgs()
                    CallExpr(loc, callee, targs, args)
                } else {
                    advance()
                    NameExpr(loc, t.text)
                }
            }
            Tk.LParen -> {
                advance()
                pushNl(true)
                val e = parseExpr(kPrecNone)
                expect(Tk.RParen, "to close the parenthesized expression")
                popNl()
                e
            }
            Tk.KwIf -> parseIf()
            Tk.KwWhen -> parseWhen()
            Tk.KwReturn -> {
                advance()
                val v = if (!nl() && startsExpr(cur().kind)) parseExpr(kPrecNone) else null
                ReturnExpr(loc, v)
            }
            Tk.KwBreak -> {
                advance()
                BreakExpr(loc)
            }
            Tk.KwContinue -> {
                advance()
                ContinueExpr(loc)
            }
            else -> {
                fail("expected an expression, found " + describe(t))
                dummyExpr()
            }
        }
    }

    private fun parseIf(): Expr {
        val loc = cur().loc
        advance()
        val cond = parseParenCond("if")
        val thenBr = parseControlBody()
        if (at(Tk.Semi) && peek(1).kind == Tk.KwElse) advance()
        var elseBr: Expr? = null
        if (at(Tk.KwElse)) {
            advance()
            elseBr = parseControlBody()
        }
        return IfExpr(loc, cond, thenBr, elseBr)
    }

    private fun parseWhen(): Expr {
        val loc = cur().loc
        advance()
        var subject: Expr? = null
        var subjectVar: VarDeclStmt? = null
        if (at(Tk.LParen)) {
            advance()
            pushNl(true)
            if (at(Tk.KwVal)) {
                val vloc = cur().loc
                advance()
                val vname = expect(Tk.Ident, "(variable name)")
                var vtype: TypeNode? = null
                if (at(Tk.Colon)) {
                    advance()
                    vtype = parseType()
                }
                expect(Tk.Assign, "in 'when' subject declaration")
                val initExpr = parseExpr(kPrecNone)
                subjectVar = VarDeclStmt(vloc, true, vname.text, vtype, initExpr)
            } else {
                subject = parseExpr(kPrecNone)
            }
            expect(Tk.RParen, "to close the 'when' subject")
            popNl()
        }
        expect(Tk.LBrace, "to open the 'when' body")
        pushNl(false)
        val branches = ArrayList<WhenBranch>()
        while (!at(Tk.RBrace) && !at(Tk.Eof) && !failed) {
            if (at(Tk.Semi)) {
                advance()
                continue
            }
            val brLoc = cur().loc
            var isElse = false
            val conds = ArrayList<WhenCond>()
            if (at(Tk.KwElse)) {
                isElse = true
                advance()
            } else {
                while (!failed) {
                    var ckind = WhenCondKind.Value
                    var cexpr: Expr? = null
                    var ctype: TypeNode? = null
                    if (at(Tk.KwIn)) {
                        ckind = WhenCondKind.In
                        advance()
                    } else if (at(Tk.Bang) && peek(1).kind == Tk.KwIn) {
                        ckind = WhenCondKind.NotIn
                        advance()
                        advance()
                    } else if (at(Tk.KwIs)) {
                        ckind = WhenCondKind.Is
                        advance()
                        pushNl(true)
                        ctype = parseType()
                        popNl()
                    } else if (at(Tk.Bang) && peek(1).kind == Tk.KwIs) {
                        ckind = WhenCondKind.NotIs
                        advance()
                        advance()
                        pushNl(true)
                        ctype = parseType()
                        popNl()
                    }
                    if (ckind != WhenCondKind.Is && ckind != WhenCondKind.NotIs) {
                        pushNl(true)
                        cexpr = parseExpr(kPrecNone)
                        popNl()
                    }
                    conds.add(WhenCond(ckind, cexpr, ctype))
                    if (!at(Tk.Comma)) break
                    advance()
                    if (at(Tk.Arrow)) break
                }
            }
            expect(Tk.Arrow, "in 'when' branch")
            val body = parseControlBody()
            branches.add(WhenBranch(brLoc, isElse, conds, body))
            if (!at(Tk.Semi) && !at(Tk.RBrace) && !at(Tk.Eof) && !cur().nlBefore) {
                fail("unexpected " + describe(cur()) + "; use ';' or a newline")
            }
        }
        expect(Tk.RBrace, "to close the 'when' body")
        popNl()
        return WhenExpr(loc, subject, subjectVar, branches)
    }
}

fun parse(tokens: ArrayList<Token>, diags: Diagnostics): AstFile =
    Parser(tokens, diags).parseFile()
