// A source file: `package` and imports, the top-level declaration loop, functions,
// top-level properties and type aliases.

class DeclParser(private val parser: Parser) {
    private val c: ParserCursor = parser.cursor

    // `a.b.c` (after `package` / `import`); stops before `.*`.
    private fun parseDottedName(ctx: String): String {
        val first = c.expect(Tk.Ident, ctx)
        if (c.failed()) return ""
        val sb = StringBuilder()
        sb.append(first.text)
        while (c.at(Tk.Dot) && c.peek(1).kind == Tk.Ident) {
            c.advance()
            sb.append(".")
            sb.append(c.cur().text)
            c.advance()
        }
        return sb.toString()
    }

    // `package a.b` and `import ...` lines at the start of a file.
    private fun parseHeader(file: AstFile) {
        while (c.at(Tk.Semi)) c.advance()
        if (c.at(Tk.KwPackage)) {
            c.advance()
            val start = c.mark()
            file.pkg = parseDottedName("after 'package'")
            if (c.failed()) c.syncTop(start)
        }
        while (!c.isFatal()) {
            while (c.at(Tk.Semi)) c.advance()
            if (!(c.at(Tk.Ident) && c.cur().text == "import")) break
            val loc = c.cur().loc
            c.advance()
            val start = c.mark()
            val path = parseDottedName("after 'import'")
            if (c.failed()) {
                c.syncTop(start)
                continue
            }
            if (c.at(Tk.Dot) && c.peek(1).kind == Tk.Star) {
                c.advance()
                c.advance()
                file.imports.add(ImportDecl(loc, path, "", true))
            } else if (c.at(Tk.KwAs)) {
                c.advance()
                val alias = c.expect(Tk.Ident, "after 'as'")
                if (c.failed()) {
                    c.syncTop(start)
                    continue
                }
                file.imports.add(ImportDecl(loc, path, alias.text, false))
            } else {
                if (path.indexOf('.') < 0) {
                    c.fail(loc, "import of '$path' needs a package (import a declaration as 'pkg.Name')")
                    c.syncTop(start)
                    continue
                }
                file.imports.add(ImportDecl(loc, path, "", false))
            }
        }
    }

    private fun parseTypeAlias(file: AstFile, mods: DeclMods) {
        c.advance()  // 'type'
        val name = c.expect(Tk.Ident, "(type name)")
        if (c.failed()) return
        if (c.at(Tk.Lt)) {
            c.fail("generic type aliases are not supported yet")
            return
        }
        c.expect(Tk.Assign, "in type alias")
        if (c.failed()) return
        val target = parser.types.parseType()
        if (!c.failed()) file.aliases.add(TypeAliasDecl(qualify(file, name.text), name.loc, target, mods.isPrivate, mods.isInternal))
    }

    // `error object A`, `error class B(val x: T)` or `error set S = { A, B }`.
    private fun parseErrorDecl(file: AstFile, mods: DeclMods) {
        c.advance()  // 'error'
        if (c.at(Tk.Ident)) {  // 'set'
            c.advance()
            val name = c.expect(Tk.Ident, "(error set name)")
            c.expect(Tk.Assign, "in an error set")
            if (c.failed()) return
            val target = parser.types.parseErrorSet()
            if (!c.failed() && target.args.isEmpty()) c.fail(name.loc, "an error set needs at least one member")
            if (!c.failed())
                file.aliases.add(TypeAliasDecl(qualify(file, name.text), name.loc, target, mods.isPrivate, mods.isInternal))
            return
        }
        val cls = parser.classes.parseErrorClass(mods)
        cls.name = qualify(file, cls.name)
        if (!c.failed()) file.classes.add(cls)
    }

    private fun qualify(file: AstFile, name: String): String =
        if (file.pkg.isEmpty() || name == "main") name else "${file.pkg}.$name"

    internal fun parseFile(): AstFile {
        val file = AstFile()
        parser.types.recordTuplesInto(file.tuples)
        parseHeader(file)
        while (!c.at(Tk.Eof)) {
            if (c.at(Tk.Semi)) {
                c.advance()
                continue
            }
            if (c.isFatal()) break
            val start = c.mark()
            c.clearFailure()
            val mods = parseDeclMods(c, true)
            if (c.failed()) {
                c.syncTop(start)
                continue
            }
            val isStruct = c.at(Tk.Ident) && c.cur().text == "struct" && c.peek(1).kind == Tk.Ident
            val isTrait = c.at(Tk.Ident) && c.cur().text == "trait" && c.peek(1).kind == Tk.Ident
            if (!mods.layout.isEmpty() && !isStruct) {
                c.fail("'@StructLayout' is only allowed on structs")
            } else if (startsErrorDecl(c, 0)) {
                if (mods.isExternal || !mods.nativeName.isEmpty() || mods.isEnum || mods.isOpen || mods.isAbstract ||
                    mods.isSealed || mods.isOverride || mods.isFinal) {
                    c.fail("invalid modifier on error declaration: errors are final and cannot be inherited from")
                } else {
                    parseErrorDecl(file, mods)
                }
            } else if (isStruct) {
                if (mods.isExternal || !mods.nativeName.isEmpty() || mods.isEnum || mods.isOpen || mods.isAbstract ||
                    mods.isSealed || mods.isOverride || mods.isFinal) {
                    c.fail("invalid modifier on struct declaration")
                } else {
                    val cls = parser.classes.parseStruct(mods)
                    cls.name = qualify(file, cls.name)
                    if (!c.failed()) file.classes.add(cls)
                }
            } else if (c.at(Tk.KwFun)) {
                if (mods.isEnum || mods.isOpen || mods.isAbstract || mods.isSealed || mods.isOverride || mods.isFinal) {
                    c.fail("inheritance modifiers are only allowed on class/interface members")
                } else {
                    val fn = parseFun(mods, false)
                    fn.name = qualify(file, fn.name)
                    if (!c.failed()) file.funs.add(fn)
                }
            } else if (c.at(Tk.KwClass)) {
                if (mods.isExternal || !mods.nativeName.isEmpty()) c.fail("'external'/'@Native' is only allowed on functions")
                else if (mods.isOverride) c.fail("'override' is not allowed on class declarations")
                else {
                    val cls = parser.classes.parseClass(mods)
                    cls.name = qualify(file, cls.name)
                    if (!c.failed()) file.classes.add(cls)
                }
            } else if (c.at(Tk.KwInterface) || isTrait) {
                if (mods.isExternal || !mods.nativeName.isEmpty()) c.fail("'external'/'@Native' is only allowed on functions")
                else if (mods.isEnum || mods.isOpen || mods.isAbstract || mods.isOverride || mods.isFinal) c.fail(
                    if (isTrait) "invalid modifier on trait declaration: a trait is already open for implementation"
                    else "invalid modifier on interface declaration")
                else {
                    val cls = parser.classes.parseInterface(mods)
                    cls.name = qualify(file, cls.name)
                    if (!c.failed()) file.classes.add(cls)
                }
            } else if (c.at(Tk.KwVal) || c.at(Tk.KwVar)) {
                if (mods.isExternal || mods.isEnum || mods.isOpen || mods.isAbstract || mods.isSealed ||
                    mods.isOverride || mods.isFinal || !mods.nativeName.isEmpty()) {
                    c.fail("invalid modifier on top-level property")
                } else {
                    val g = parseGlobal(mods.isPrivate)
                    g.isInternal = mods.isInternal
                    g.name = qualify(file, g.name)
                    if (!c.failed()) file.globals.add(g)
                }
            } else if (c.at(Tk.Ident) && c.cur().text == "type" && c.peek(1).kind == Tk.Ident) {
                if (mods.isExternal || mods.isEnum || mods.isOpen || mods.isAbstract || mods.isSealed ||
                    mods.isOverride || mods.isFinal || !mods.nativeName.isEmpty()) {
                    c.fail("invalid modifier on type alias")
                } else {
                    parseTypeAlias(file, mods)
                }
            } else if (c.at(Tk.KwTypealias)) {
                c.fail("'typealias' is not supported; write 'type Name = Type'")
            } else if (c.at(Tk.KwObject)) {
                c.fail("object declarations are not supported yet")
            } else if (c.at(Tk.KwPackage)) {
                c.fail("'package' must be the first declaration in a file")
            } else if (c.at(Tk.Ident) && c.cur().text == "import") {
                c.fail("imports must come before the declarations of a file")
            } else {
                c.fail("expected a top-level declaration ('fun', 'class', 'trait', 'interface', 'val' or 'var'), found " +
                    "${c.describe(c.cur())}")
            }
            if (c.failed()) c.syncTop(start)
        }
        return file
    }

    private fun parseGlobal(isPrivate: Boolean): GlobalDecl {
        val isVal = c.at(Tk.KwVal)
        c.advance()
        val name = c.expect(Tk.Ident, "(property name)")
        var tn: TypeNode? = null
        if (c.at(Tk.Colon)) {
            c.advance()
            tn = parser.types.parseType()
        }
        if (!c.at(Tk.Assign) || c.nl()) {
            c.fail("property '${name.text}' must be initialized")
            return GlobalDecl(isVal, isPrivate, name.text, name.loc, tn, c.dummyExpr())
        }
        c.advance()
        val initExpr = parser.exprs.parseExpr()
        return GlobalDecl(isVal, isPrivate, name.text, name.loc, tn, initExpr)
    }

    internal fun parseFun(mods: DeclMods, inInterface: Boolean): FunDecl {
        c.expect(Tk.KwFun, "")
        if (!mods.nativeName.isEmpty() && !mods.isExternal) {
            c.fail("'@Native' is only allowed on 'external fun' declarations")
        }
        val typeParams = if (c.at(Tk.Lt)) parser.types.parseTypeParams() else ArrayList<TypeParam>()
        val name = c.expect(Tk.Ident, "(function name)")
        val params = ArrayList<ParamDecl>()
        c.expect(Tk.LParen, "")
        if (!c.failed()) {
            c.pushNl(true)
            while (!c.at(Tk.RParen) && !c.failed()) {
                if (c.at(Tk.KwVal) || c.at(Tk.KwVar)) {
                    c.fail("function parameters cannot be declared with 'val' or 'var'")
                    break
                }
                val pname = c.expect(Tk.Ident, "(parameter name)")
                c.expect(Tk.Colon, "after parameter name")
                val pt = parser.types.parseType()
                params.add(ParamDecl(pname.text, pname.loc, pt))
                if (!c.at(Tk.Comma)) break
                c.advance()
            }
            c.expect(Tk.RParen, "")
            c.popNl()
        }
        var retType: TypeNode? = null
        if (c.at(Tk.Colon) && !c.failed()) {
            c.advance()
            retType = parser.types.parseReturnType()
        }
        var body: Expr? = null
        var exprBody = false
        var isAbs = mods.isAbstract
        if (!c.failed()) {
            if (mods.isExternal) {
                if (c.at(Tk.LBrace) || c.at(Tk.Assign)) c.fail("'external' functions cannot have a body")
            } else if (mods.isAbstract) {
                if (c.at(Tk.LBrace) || c.at(Tk.Assign)) c.fail("'abstract' functions cannot have a body")
            } else if (c.at(Tk.LBrace)) {
                body = parser.stmts.parseBlock()
            } else if (c.at(Tk.Assign)) {
                c.advance()
                exprBody = true
                body = parser.exprs.parseExpr()
            } else if (inInterface) {
                isAbs = true
            } else {
                c.fail("expected function body ('{' or '='), found ${c.describe(c.cur())}")
            }
        }
        if (mods.isTest && !c.failed()) {
            val rt = retType
            if (rt != null && rt.isFallible())
                c.fail(name.loc, "a '@Test' function cannot be fallible; use 'try!'")
            else if (!typeParams.isEmpty() || !params.isEmpty() || (rt != null && rt.name != "Unit"))
                c.fail(name.loc, "a '@Test' function takes no parameters or type parameters and returns Unit")
        }
        // `equals(Any)` is the compiler's, so the typed one gets its own name.
        val fnName = if (mods.isOperator && name.text == "equals") "__equals" else name.text
        val fd = FunDecl(
            fnName, name.loc, typeParams, params, retType, body, exprBody,
            mods.isPrivate, mods.isExternal, mods.isOpen, isAbs, mods.isOverride, mods.isFinal, mods.nativeName
        )
        fd.isInternal = mods.isInternal
        fd.isProtected = mods.isProtected
        fd.isOperator = mods.isOperator
        fd.isTest = mods.isTest
        return fd
    }
}
