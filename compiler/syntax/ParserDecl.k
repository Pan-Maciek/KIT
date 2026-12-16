// A source file: `package` and imports, the top-level declaration loop, functions,
// top-level properties and type aliases.

import kit.collection.*
import kit.core.*

class DeclParser(private val parser: Parser) {
    private val c: ParserCursor = parser.cursor

    // `a.b.c` (after `package` / `import`); stops before `.*`.
    private fun parseDottedName(ctx: String): String {
        val first = c.expect(Tk.Ident, ctx)
        if (c.failed()) return ""
        val sb = StringBuilder()
        sb.append(first.text)
        while (c.at(Tk.Dot) && c.peek(1).kind == Tk.Ident) {
            // After a trailing '.', the next line's declaration or import is not a part of the name.
            val next = c.peek(1)
            if (next.nlBefore && (next.text == "import" || isSoftDeclWord(next.text))) break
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
            file.pkgLoc = c.cur().loc
            c.advance()
            val start = c.mark()
            file.pkg = parseDottedName("after 'package'")
            if (c.failed()) c.syncTop(start)
        }
        while (!c.isFatal()) {
            while (c.at(Tk.Semi)) c.advance()
            if (!(c.at(Tk.Ident) && c.cur().text == "import")) break
            val loc = c.cur().loc
            val start = c.mark()
            c.advance()
            val path = parseDottedName("after 'import'")
            if (c.failed()) {
                addIncompleteImport(file, loc, path)
                syncImport(start)
                continue
            }
            if (c.at(Tk.Dot) && c.peek(1).kind == Tk.Star) {
                c.advance()
                c.advance()
                addImport(file, ImportDecl(loc, path, "", true))
            } else if (c.at(Tk.Dot)) {
                c.advance()
                addIncompleteImport(file, loc, path)
                c.fail("expected identifier or '*' after '.'")
                syncImport(start)
            } else if (c.at(Tk.KwAs)) {
                c.advance()
                val alias = c.expect(Tk.Ident, "after 'as'")
                if (c.failed()) {
                    addIncompleteImport(file, loc, path)
                    syncImport(start)
                    continue
                }
                addImport(file, ImportDecl(loc, path, alias.text, false))
            } else {
                if (path.indexOf('.') < 0) {
                    c.fail(loc, "import of '$path' needs a package (import a declaration as 'pkg.Name')")
                    addIncompleteImport(file, loc, path)
                    syncImport(start)
                    continue
                }
                addImport(file, ImportDecl(loc, path, "", false))
            }
        }
    }

    // Just after the last token of `imp`.
    private fun addImport(file: AstFile, imp: ImportDecl) {
        imp.endLoc = c.peek(-1).loc
        file.imports.add(imp)
    }

    private fun addIncompleteImport(file: AstFile, loc: SourceLoc, path: String) {
        val imp = ImportDecl(loc, path, "", false)
        imp.incomplete = true
        file.imports.add(imp)
    }

    // Past a broken import: on to the next line's `import`, else to the next declaration.
    private fun syncImport(start: Int) {
        if (c.at(Tk.Ident) && c.cur().text == "import" && c.cur().nlBefore) c.clearFailure()
        else c.syncTop(start)
    }

    private fun parseTypeAlias(file: AstFile, mods: DeclMods) {
        val kwLoc = c.cur().loc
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
        if (!c.failed()) addAlias(file, TypeAliasDecl(qualify(file, name.text), name.loc, target, mods.isPrivate, mods.isInternal),
            mods, kwLoc)
    }

    // Just after the last token of `alias`, which starts at `mods` or else at `kwLoc`.
    private fun addAlias(file: AstFile, alias: TypeAliasDecl, mods: DeclMods, kwLoc: SourceLoc) {
        alias.startLoc = if (mods.startLoc.isValid()) mods.startLoc else kwLoc
        alias.endLoc = c.peek(-1).loc
        file.aliases.add(alias)
    }

    // `error object A`, `error class B(val x: T)` or `error set S = { A, B }`.
    private fun parseErrorDecl(file: AstFile, mods: DeclMods) {
        val kwLoc = c.cur().loc
        c.advance()  // 'error'
        if (c.at(Tk.Ident)) {  // 'set'
            c.advance()
            val name = c.expect(Tk.Ident, "(error set name)")
            c.expect(Tk.Assign, "in an error set")
            if (c.failed()) return
            val target = parser.types.parseErrorSet()
            if (!c.failed() && target.args.isEmpty()) c.fail(name.loc, "an error set needs at least one member")
            if (!c.failed())
                addAlias(file, TypeAliasDecl(qualify(file, name.text), name.loc, target, mods.isPrivate, mods.isInternal),
                    mods, kwLoc)
            return
        }
        addClass(file, parser.classes.parseErrorClass(mods))
    }

    // A declaration cut short by a syntax error is kept if its name was read, for tools.
    private fun addClass(file: AstFile, cls: ClassDecl) {
        if (cls.name.isEmpty()) return
        cls.name = qualify(file, cls.name)
        file.classes.add(cls)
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
                if (mods.isExternal || !mods.bindingName.isEmpty() || mods.isEnum ||
                    mods.isSealed || mods.isOverride || mods.isFinal) {
                    c.fail("invalid modifier on error declaration: errors are final and cannot be inherited from")
                } else {
                    parseErrorDecl(file, mods)
                }
            } else if (isStruct) {
                if (mods.isExternal || !mods.bindingName.isEmpty() || mods.isEnum ||
                    mods.isSealed || mods.isOverride || mods.isFinal) {
                    c.fail("invalid modifier on struct declaration")
                } else {
                    addClass(file, parser.classes.parseStruct(mods))
                }
            } else if (c.at(Tk.KwFun)) {
                if (mods.isEnum || mods.isSealed || mods.isOverride || mods.isFinal) {
                    c.fail("inheritance modifiers are only allowed on trait members")
                } else {
                    val fn = parseFun(mods, false)
                    if (!fn.name.isEmpty()) {
                        fn.name = qualify(file, fn.name)
                        file.funs.add(fn)
                    }
                }
            } else if (c.at(Tk.KwClass)) {
                if (mods.isExternal || !mods.bindingName.isEmpty()) c.fail("'external'/'@${mods.bindingKind.annotation}' is only allowed on functions")
                else if (mods.isOverride) c.fail("'override' is not allowed on class declarations")
                else if (mods.isSealed) c.fail("sealed classes are not supported: use 'sealed trait'")
                else {
                    addClass(file, parser.classes.parseClass(mods))
                }
            } else if (isTrait) {
                if (mods.isExternal || !mods.bindingName.isEmpty()) c.fail("'external'/'@${mods.bindingKind.annotation}' is only allowed on functions")
                else if (mods.isEnum || mods.isOverride || mods.isFinal) c.fail(
                    "invalid modifier on trait declaration: a trait is already open for implementation")
                else {
                    addClass(file, parser.classes.parseTrait(mods))
                }
            } else if (c.at(Tk.KwInterface)) {
                c.fail("'interface' is not supported: use 'trait' instead of 'interface'")
            } else if (c.at(Tk.KwVal) || c.at(Tk.KwVar)) {
                if (mods.isExternal || mods.isEnum || mods.isSealed ||
                    mods.isOverride || mods.isFinal || !mods.bindingName.isEmpty()) {
                    c.fail("invalid modifier on top-level property")
                } else {
                    val kwLoc = c.cur().loc
                    val g = parseGlobal(mods.isPrivate)
                    g.isInternal = mods.isInternal
                    g.startLoc = if (mods.startLoc.isValid()) mods.startLoc else kwLoc
                    g.endLoc = c.peek(-1).loc
                    if (!g.name.isEmpty()) {
                        g.name = qualify(file, g.name)
                        file.globals.add(g)
                    }
                }
            } else if (c.at(Tk.Ident) && c.cur().text == "type" && c.peek(1).kind == Tk.Ident) {
                if (mods.isExternal || mods.isEnum || mods.isSealed ||
                    mods.isOverride || mods.isFinal || !mods.bindingName.isEmpty()) {
                    c.fail("invalid modifier on type alias")
                } else {
                    parseTypeAlias(file, mods)
                }
            } else if (c.at(Tk.KwTypealias)) {
                c.fail("'typealias' is not supported; write 'type Name = Type'")
            } else if (c.at(Tk.KwObject)) {
                if (mods.isExternal || !mods.bindingName.isEmpty()) c.fail("'external'/'@${mods.bindingKind.annotation}' is only allowed on functions")
                else if (mods.isEnum || mods.isSealed || mods.isOverride || mods.isFinal) c.fail(
                    "invalid modifier on object declaration: an object is final")
                else {
                    addClass(file, parser.classes.parseObject(mods))
                }
            } else if (c.at(Tk.KwPackage)) {
                c.fail("'package' must be the first declaration in a file")
            } else if (c.at(Tk.Ident) && c.cur().text == "import") {
                c.fail("imports must come before the declarations of a file")
            } else {
                c.fail("expected a top-level declaration ('fun', 'class', 'object', 'trait', 'val' or 'var'), found " +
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
        val gname = if (name.kind == Tk.Ident) name.text else ""
        var tn: TypeNode? = null
        if (c.at(Tk.Colon)) {
            c.advance()
            tn = parser.types.parseType()
        }
        if (!c.at(Tk.Assign) || c.nl()) {
            c.fail("property '${name.text}' must be initialized")
            return GlobalDecl(isVal, isPrivate, gname, name.loc, tn, c.dummyExpr())
        }
        c.advance()
        val initExpr = parser.exprs.parseExpr()
        return GlobalDecl(isVal, isPrivate, gname, name.loc, tn, initExpr)
    }

    internal fun parseFun(mods: DeclMods, inInterface: Boolean): FunDecl {
        val kwLoc = c.expect(Tk.KwFun, "").loc
        if (!mods.bindingName.isEmpty() && !mods.isExternal) {
            c.fail("'@${mods.bindingKind.annotation}' is only allowed on 'external fun' declarations")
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
                if (pname.kind == Tk.Ident) params.add(ParamDecl(pname.text, pname.loc, pt))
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
        var isAbs = false
        if (!c.failed()) {
            if (mods.isExternal) {
                if (c.at(Tk.LBrace) || c.at(Tk.Assign)) c.fail("'external' functions cannot have a body")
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
        // A function cut short before its body gets an empty one: the checker expects a body.
        if (body == null && !isAbs && !mods.isExternal) body = BlockExpr(name.loc, ArrayList<Stmt>(), name.loc)
        // `equals(Any)` is the compiler's, so the typed one gets its own name.
        var fnName = if (name.kind == Tk.Ident) name.text else ""
        if (mods.isOperator && fnName == "equals") fnName = "__equals"
        val fd = FunDecl(
            fnName, name.loc, typeParams, params, retType, body, exprBody,
            mods.isPrivate, mods.isExternal, isAbs, mods.isOverride, mods.isFinal, mods.bindingName
        )
        fd.bindingKind = mods.bindingKind
        fd.isInternal = mods.isInternal
        fd.isProtected = mods.isProtected
        fd.isOperator = mods.isOperator
        fd.isTest = mods.isTest
        fd.isConstructor = mods.isConstructor
        fd.startLoc = if (mods.startLoc.isValid()) mods.startLoc else kwLoc
        fd.endLoc = c.peek(-1).loc
        return fd
    }
}
