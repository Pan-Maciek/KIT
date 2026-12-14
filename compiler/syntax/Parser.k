// Recursive-descent + Pratt parser for .k source files.

private val kPrecNone = 0

// Bound on the nesting depth of the AST, so later recursive passes (and the
// parser itself) cannot overflow the stack. Same limit as src/front/parser.cpp.
private val kMaxDepth = 256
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
    // `internal`: visible only inside the declaring module.
    var isInternal: Boolean = false
    var isExternal: Boolean = false
    var isEnum: Boolean = false
    var isOpen: Boolean = false
    var isAbstract: Boolean = false
    var isSealed: Boolean = false
    var isOverride: Boolean = false
    var isFinal: Boolean = false
    var isOperator: Boolean = false
    var isLateinit: Boolean = false
    var nativeName: String = ""
    // `@StructLayout(LayoutKind.X)`: "", "Sequential" or "Explicit".
    var layout: String = ""
    // `@Test`: a function `kit test` runs.
    var isTest: Boolean = false
}

private fun isSupportedMod(s: String): Boolean =
    s == "private" || s == "internal" || s == "open" || s == "abstract" || s == "sealed" ||
    s == "enum" || s == "override" || s == "final" || s == "external" || s == "lateinit" || s == "operator"

private fun isUnsupportedMod(s: String): Boolean = when (s) {
    "data", "inner", "public", "protected",
    "const", "annotation", "inline", "value", "infix",
    "suspend", "tailrec", "companion", "vararg", "noinline", "crossinline",
    "expect", "actual" -> true
    else -> false
}

class Parser(val toks: ArrayList<Token>, val diags: Diagnostics) {
    private var pos: Int = 0
    private val nlIgnored: ArrayList<Boolean> = ArrayList<Boolean>()
    private var failed: Boolean = false
    private var depth: Int = 0
    // Set when nesting is too deep: parsing stops (the rest of the file is skipped).
    private var fatal: Boolean = false

    init {
        nlIgnored.add(false)
    }

    private fun cur(): Token = toks[pos]

    private fun peek(ahead: Int): Token {
        val i = pos + ahead
        return if (i < toks.size()) toks[i] else toks.last()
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

    private fun nl(): Boolean = cur().nlBefore && !nlIgnored.last()

    private fun describe(t: Token): String = when (t.kind) {
        Tk.Ident -> "identifier '${t.text}'"
        Tk.IntLit, Tk.DoubleLit -> "number '${t.text}'"
        Tk.Eof -> "end of file"
        else -> tkName(t.kind)
    }

    // Adds `add` to the nesting depth; on overflow reports an error, stops
    // parsing and returns false. Pair with `depth -= add` when it returns true.
    private fun enter(add: Int): Boolean {
        depth += add
        if (depth <= kMaxDepth) return true
        depth -= add
        if (!fatal) diags.error(cur().loc, "expression or block is nested too deeply")
        fatal = true
        failed = true
        pos = toks.size() - 1  // Eof
        return false
    }

    private fun fail(loc: SourceLoc, msg: String) {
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
            if (ctx.isEmpty()) fail("expected ${tkName(k)}, found ${describe(t)}")
            else fail("expected ${tkName(k)} $ctx, found ${describe(t)}")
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
        if (k == Tk.Ident && (t.text == "type" || t.text == "struct") && peek(ahead + 1).kind == Tk.Ident)
            return true
        return k == Tk.Ident && isSupportedMod(t.text)
    }

    private fun syncTop(start: Int) {
        failed = fatal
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
        failed = fatal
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
            if (name.text == "Test") {
                if (!allowExternal) fail("'@Test' is only allowed on top-level functions")
                else if (mods.isTest) fail("duplicate '@Test' annotation")
                mods.isTest = true
                continue
            }
            if (name.text == "StructLayout") {
                expect(Tk.LParen, "after '@StructLayout'")
                if (failed) return mods
                pushNl(true)
                val kind = expect(Tk.Ident, "('LayoutKind')")
                expect(Tk.Dot, "after 'LayoutKind'")
                val value = expect(Tk.Ident, "('Sequential' or 'Explicit')")
                if (!failed && (kind.text != "LayoutKind" || (value.text != "Sequential" && value.text != "Explicit")))
                    fail(kind.loc, "expected 'LayoutKind.Sequential' or 'LayoutKind.Explicit'")
                if (!failed) mods.layout = value.text
                expect(Tk.RParen, "to close '@StructLayout(...)'")
                popNl()
                continue
            }
            if (name.text != "Native") {
                fail("annotation '@${name.text}' is not supported yet")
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
                    else if (mods.isInternal) fail("'private' and 'internal' cannot be combined")
                    mods.isPrivate = true
                } else if (m == "internal") {
                    if (mods.isInternal) fail("duplicate 'internal' modifier")
                    else if (mods.isPrivate) fail("'private' and 'internal' cannot be combined")
                    mods.isInternal = true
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
                } else if (m == "operator") {
                    if (mods.isOperator) fail("duplicate 'operator' modifier")
                    val nk = peek(1).kind
                    if (nk == Tk.KwClass || nk == Tk.KwInterface || nk == Tk.KwVal || nk == Tk.KwVar) {
                        fail("'operator' is only allowed on 'equals' member functions")
                    }
                    mods.isOperator = true
                } else if (m == "lateinit") {
                    if (mods.isLateinit) fail("duplicate 'lateinit' modifier")
                    mods.isLateinit = true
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
                    fail("the '${cur().text}' modifier is not supported yet")
                    return mods
                }
            }
            break
        }
        if (mods.isTest && (mods.isExternal || !at(Tk.KwFun)))
            fail("'@Test' is only allowed on top-level functions with a body")
        // `allowExternal` marks the top level.
        if (mods.isLateinit && (allowExternal || !at(Tk.KwVar)))
            fail("'lateinit' is only allowed on 'var' properties in a class body")
        return mods
    }

    // After a type name `first`: the rest of a qualified name (`.b.Foo`), on the same line.
    private fun qualifiedRest(first: String): String {
        if (!(at(Tk.Dot) && !nl() && peek(1).kind == Tk.Ident)) return first
        val sb = StringBuilder()
        sb.append(first)
        while (at(Tk.Dot) && !nl() && peek(1).kind == Tk.Ident) {
            advance()
            sb.append(".")
            sb.append(cur().text)
            advance()
        }
        return sb.toString()
    }

    // `a.b.c` (after `package` / `import`); stops before `.*`.
    private fun parseDottedName(ctx: String): String {
        val first = expect(Tk.Ident, ctx)
        if (failed) return ""
        val sb = StringBuilder()
        sb.append(first.text)
        while (at(Tk.Dot) && peek(1).kind == Tk.Ident) {
            advance()
            sb.append(".")
            sb.append(cur().text)
            advance()
        }
        return sb.toString()
    }

    // `package a.b` and `import ...` lines at the start of a file.
    private fun parseHeader(file: AstFile) {
        while (at(Tk.Semi)) advance()
        if (at(Tk.KwPackage)) {
            advance()
            val start = pos
            file.pkg = parseDottedName("after 'package'")
            if (failed) syncTop(start)
        }
        while (!fatal) {
            while (at(Tk.Semi)) advance()
            if (!(at(Tk.Ident) && cur().text == "import")) break
            val loc = cur().loc
            advance()
            val start = pos
            val path = parseDottedName("after 'import'")
            if (failed) {
                syncTop(start)
                continue
            }
            if (at(Tk.Dot) && peek(1).kind == Tk.Star) {
                advance()
                advance()
                file.imports.add(ImportDecl(loc, path, "", true))
            } else if (at(Tk.KwAs)) {
                advance()
                val alias = expect(Tk.Ident, "after 'as'")
                if (failed) {
                    syncTop(start)
                    continue
                }
                file.imports.add(ImportDecl(loc, path, alias.text, false))
            } else {
                if (path.indexOf('.') < 0) {
                    fail(loc, "import of '$path' needs a package (import a declaration as 'pkg.Name')")
                    syncTop(start)
                    continue
                }
                file.imports.add(ImportDecl(loc, path, "", false))
            }
        }
    }

    private var tupleShapes: ArrayList<TupleShape> = ArrayList<TupleShape>()

    // Checks the field names of a tuple and records its shape (`names` empty:
    // unnamed, of `size` fields); the name of its class.
    private fun tupleShape(names: ArrayList<String>, size: Int, loc: SourceLoc): String {
        val fields = ArrayList<String>()
        val seen = HashSet<String>()
        for (n in names) {
            if (n == "_") fail("'_' cannot be a tuple field name")
            else if (!seen.add(n)) fail("duplicate tuple field '$n'")
            fields.add(n)
        }
        if (names.isEmpty()) for (i in 0 until size) fields.add("_$i")
        if (size < 2) fail("a tuple needs at least two fields")
        val shape = TupleShape(fields, !names.isEmpty(), loc)
        if (!failed) tupleShapes.add(shape)
        return shape.className()
    }

    private fun parseTypeAlias(file: AstFile, mods: DeclMods) {
        advance()  // 'type'
        val name = expect(Tk.Ident, "(type name)")
        if (failed) return
        if (at(Tk.Lt)) {
            fail("generic type aliases are not supported yet")
            return
        }
        expect(Tk.Assign, "in type alias")
        if (failed) return
        val target = parseType()
        if (!failed) file.aliases.add(TypeAliasDecl(qualify(file, name.text), name.loc, target, mods.isPrivate, mods.isInternal))
    }

    private fun qualify(file: AstFile, name: String): String =
        if (file.pkg.isEmpty() || name == "main") name else "${file.pkg}.$name"

    fun parseFile(): AstFile {
        val file = AstFile()
        tupleShapes = file.tuples
        parseHeader(file)
        while (!at(Tk.Eof)) {
            if (at(Tk.Semi)) {
                advance()
                continue
            }
            if (fatal) break
            val start = pos
            failed = fatal
            val mods = parseDeclMods(true)
            if (failed) {
                syncTop(start)
                continue
            }
            val isStruct = at(Tk.Ident) && cur().text == "struct" && peek(1).kind == Tk.Ident
            if (!mods.layout.isEmpty() && !isStruct) {
                fail("'@StructLayout' is only allowed on structs")
            } else if (isStruct) {
                if (mods.isExternal || !mods.nativeName.isEmpty() || mods.isEnum || mods.isOpen || mods.isAbstract ||
                    mods.isSealed || mods.isOverride || mods.isFinal) {
                    fail("invalid modifier on struct declaration")
                } else {
                    val cls = parseStruct(mods)
                    cls.name = qualify(file, cls.name)
                    if (!failed) file.classes.add(cls)
                }
            } else if (at(Tk.KwFun)) {
                if (mods.isEnum || mods.isOpen || mods.isAbstract || mods.isSealed || mods.isOverride || mods.isFinal) {
                    fail("inheritance modifiers are only allowed on class/interface members")
                } else {
                    val fn = parseFun(mods, false)
                    fn.name = qualify(file, fn.name)
                    if (!failed) file.funs.add(fn)
                }
            } else if (at(Tk.KwClass)) {
                if (mods.isExternal || !mods.nativeName.isEmpty()) fail("'external'/'@Native' is only allowed on functions")
                else if (mods.isOverride) fail("'override' is not allowed on class declarations")
                else {
                    val cls = parseClass(mods)
                    cls.name = qualify(file, cls.name)
                    if (!failed) file.classes.add(cls)
                }
            } else if (at(Tk.KwInterface)) {
                if (mods.isExternal || !mods.nativeName.isEmpty()) fail("'external'/'@Native' is only allowed on functions")
                else if (mods.isEnum || mods.isOpen || mods.isAbstract || mods.isOverride || mods.isFinal) fail("invalid modifier on interface declaration")
                else {
                    val cls = parseInterface(mods)
                    cls.name = qualify(file, cls.name)
                    if (!failed) file.classes.add(cls)
                }
            } else if (at(Tk.KwVal) || at(Tk.KwVar)) {
                if (mods.isExternal || mods.isEnum || mods.isOpen || mods.isAbstract || mods.isSealed ||
                    mods.isOverride || mods.isFinal || !mods.nativeName.isEmpty()) {
                    fail("invalid modifier on top-level property")
                } else {
                    val g = parseGlobal(mods.isPrivate)
                    g.isInternal = mods.isInternal
                    g.name = qualify(file, g.name)
                    if (!failed) file.globals.add(g)
                }
            } else if (at(Tk.Ident) && cur().text == "type" && peek(1).kind == Tk.Ident) {
                if (mods.isExternal || mods.isEnum || mods.isOpen || mods.isAbstract || mods.isSealed ||
                    mods.isOverride || mods.isFinal || !mods.nativeName.isEmpty()) {
                    fail("invalid modifier on type alias")
                } else {
                    parseTypeAlias(file, mods)
                }
            } else if (at(Tk.KwTypealias)) {
                fail("'typealias' is not supported; write 'type Name = Type'")
            } else if (at(Tk.KwObject)) {
                fail("object declarations are not supported yet")
            } else if (at(Tk.KwPackage)) {
                fail("'package' must be the first declaration in a file")
            } else if (at(Tk.Ident) && cur().text == "import") {
                fail("imports must come before the declarations of a file")
            } else {
                fail("expected a top-level declaration ('fun', 'class', 'interface', 'val' or 'var'), found " +
                    "${describe(cur())}")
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
                fail("type parameter modifier '${cur().text}' is not supported yet")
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
        if (at(Tk.LParen)) return parseParenOrFuncType()
        val t = expect(Tk.Ident, "(type name)")
        if (failed) return dummyType()
        val tname = qualifiedRest(t.text)
        val args = ArrayList<TypeNode>()
        if (at(Tk.Lt) && !nl()) {
            if (!enter(1)) return dummyType()
            advance()
            pushNl(true)
            while (!failed) {
                if (at(Tk.Star)) {
                    popNl()
                    depth -= 1
                    fail("star projections are not supported")
                    return dummyType()
                }
                args.add(parseType())
                if (!at(Tk.Comma)) break
                advance()
            }
            expect(Tk.Gt, "to close the type arguments")
            popNl()
            depth -= 1
        }
        var nullable = false
        if (at(Tk.Question) && !nl()) {
            nullable = true
            advance()
        }
        return TypeNode(tname, t.loc, args, nullable)
    }

    private fun parseParenOrFuncType(): TypeNode {
        if (!enter(1)) return dummyType()
        val r = parseParenOrFuncTypeInner()
        depth -= 1
        return r
    }

    private fun parseParenOrFuncTypeInner(): TypeNode {
        val loc = cur().loc
        advance()  // '('
        pushNl(true)
        val params = ArrayList<TypeNode>()
        val names = ArrayList<String>()
        var mustBeFunc = false
        if (at(Tk.RParen)) {
            advance()
            mustBeFunc = true
        } else {
            while (!failed) {
                if (at(Tk.Ident) && peek(1).kind == Tk.Colon) {
                    names.add(cur().text)
                    advance()
                    advance()
                }
                params.add(parseType())
                if (!at(Tk.Comma)) break
                advance()
                if (params.size() > 1 && at(Tk.RParen)) break
            }
            expect(Tk.RParen, "to close the parameter type list")
            mustBeFunc = params.size() > 1 || !names.isEmpty()
        }
        popNl()
        if (failed) return dummyType()
        if (at(Tk.Arrow) && (!nl() || mustBeFunc)) {
            advance()
            val ret = parseType()
            val fn = TypeNode("", loc, params, false)
            fn.isFunc = true
            fn.retType = ret
            return fn
        }
        // `(x: A, y: B)`: a tuple type.
        if (!names.isEmpty() && names.size() == params.size()) {
            val tuple = TypeNode(tupleShape(names, params.size(), loc), loc, params, false)
            if (at(Tk.Question) && !nl()) {
                advance()
                tuple.nullable = true
            }
            return if (failed) dummyType() else tuple
        }
        if (mustBeFunc) {
            expect(Tk.Arrow, "in function type")
            return dummyType()
        }
        val inner = params[0]
        if (at(Tk.Question) && !nl()) {
            advance()
            inner.nullable = true
        }
        return inner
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
            fail("property '${name.text}' must be initialized")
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
                fail("expected function body ('{' or '='), found ${describe(cur())}")
            }
        }
        if (mods.isTest && !failed) {
            val rt = retType
            if (!typeParams.isEmpty() || !params.isEmpty() || (rt != null && rt.name != "Unit"))
                fail(name.loc, "a '@Test' function takes no parameters or type parameters and returns Unit")
        }
        // `equals(Any)` is the compiler's, so the typed one gets its own name.
        val fnName = if (mods.isOperator && name.text == "equals") "__equals" else name.text
        val fd = FunDecl(
            fnName, name.loc, typeParams, params, retType, body, exprBody,
            mods.isPrivate, mods.isExternal, mods.isOpen, isAbs, mods.isOverride, mods.isFinal, mods.nativeName
        )
        fd.isInternal = mods.isInternal
        fd.isOperator = mods.isOperator
        fd.isTest = mods.isTest
        return fd
    }

    private fun parseSupertypes(out: ArrayList<SuperTypeEntry>) {
        if (!at(Tk.Colon)) return
        advance()
        while (!failed) {
            val sname = expect(Tk.Ident, "(supertype name)")
            if (failed) return
            val stName = qualifiedRest(sname.text)
            val targs = ArrayList<TypeNode>()
            if (at(Tk.Lt) && !nl()) {
                if (!enter(1)) return
                advance()
                pushNl(true)
                while (!failed) {
                    targs.add(parseType())
                    if (!at(Tk.Comma)) break
                    advance()
                }
                expect(Tk.Gt, "to close the type arguments")
                popNl()
                depth -= 1
            }
            var hasCtor = false
            var ctorArgs = ArrayList<Expr>()
            if (at(Tk.LParen) && !nl()) {
                hasCtor = true
                ctorArgs = parseCallArgs()
            }
            out.add(SuperTypeEntry(stName, sname.loc, targs, hasCtor, ctorArgs))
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
        val cd = ClassDecl(
            name.text, name.loc, tps, mods.isPrivate, true,
            false, false, mods.isSealed, false,
            ArrayList<CtorParam>(), supers, entries, members
        )
        cd.isInternal = mods.isInternal
        return cd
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
                var intl = false
                if (at(Tk.Ident) && (cur().text == "private" || cur().text == "internal") &&
                    (peek(1).kind == Tk.KwVal || peek(1).kind == Tk.KwVar)) {
                    priv = cur().text == "private"
                    intl = !priv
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
                val cp = CtorParam(kind, priv, pname.text, pname.loc, pt)
                cp.isInternal = intl
                params.add(cp)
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
        if (mods.isEnum) {
            addEnumToString(members, name.loc)
            addEnumHashCode(members, name.loc)
        }
        val cd = ClassDecl(
            name.text, name.loc, tps, mods.isPrivate, false,
            mods.isOpen, mods.isAbstract, mods.isSealed, mods.isEnum,
            params, supers, entries, members
        )
        cd.isInternal = mods.isInternal
        return cd
    }

    // `struct Name(val a: T, ...) { methods }`; the fields are the
    // constructor's parameters.
    private fun parseStruct(mods: DeclMods): ClassDecl {
        advance()  // 'struct'
        val name = expect(Tk.Ident, "(struct name)")
        val explicit = mods.layout == "Explicit"
        val tps = if (at(Tk.Lt) && !nl()) parseTypeParams() else ArrayList<TypeParam>()
        if (!failed && explicit && !tps.isEmpty()) {
            fail(name.loc, "a generic struct cannot have an explicit layout: it is laid out per type argument")
        }
        for (tp in tps) {
            if (!failed && tp.bound != null) fail(tp.loc, "a struct's type parameters cannot have bounds yet")
        }
        val params = ArrayList<CtorParam>()
        expect(Tk.LParen, "(the fields of a struct are its constructor parameters)")
        if (!failed) {
            pushNl(true)
            while (!at(Tk.RParen) && !failed) {
                var offset = -1
                if (at(Tk.At)) offset = parseFieldOffset()
                var priv = false
                var intl = false
                if (at(Tk.Ident) && (cur().text == "private" || cur().text == "internal") &&
                    (peek(1).kind == Tk.KwVal || peek(1).kind == Tk.KwVar)) {
                    priv = cur().text == "private"
                    intl = !priv
                    advance()
                }
                var kind = CtorParamKind.Val
                if (at(Tk.KwVar)) kind = CtorParamKind.Var
                else if (!at(Tk.KwVal)) fail("a struct field is declared with 'val' or 'var'")
                advance()
                val pname = expect(Tk.Ident, "(field name)")
                expect(Tk.Colon, "after field name")
                val pt = parseType()
                if (!failed && explicit && offset < 0) fail(pname.loc, "field '${pname.text}' needs '@FieldOffset(n)' " +
                    "in an explicit layout")
                if (!failed && !explicit && offset >= 0) fail(pname.loc, "'@FieldOffset' needs " +
                    "'@StructLayout(LayoutKind.Explicit)' on the struct")
                val cp = CtorParam(kind, priv, pname.text, pname.loc, pt)
                cp.isInternal = intl
                cp.offset = offset
                params.add(cp)
                if (!at(Tk.Comma)) break
                advance()
            }
            expect(Tk.RParen, "to close the struct fields")
            popNl()
        }
        if (!failed && at(Tk.Colon)) fail("a struct cannot have supertypes yet")
        val entries = ArrayList<EnumEntryDecl>()
        val members = ArrayList<ClassMember>()
        if (!failed && at(Tk.LBrace)) parseClassBody(false, false, entries, members)
        val cd = ClassDecl(
            name.text, name.loc, tps, mods.isPrivate, false,
            false, false, false, false,
            params, ArrayList<SuperTypeEntry>(), entries, members
        )
        cd.isInternal = mods.isInternal
        cd.isStruct = true
        cd.explicitLayout = explicit
        return cd
    }

    private fun parseFieldOffset(): Int {
        advance()  // '@'
        val name = expect(Tk.Ident, "annotation name after '@'")
        if (!failed && name.text != "FieldOffset") fail(name.loc, "only '@FieldOffset' is allowed on a struct field")
        expect(Tk.LParen, "after '@FieldOffset'")
        if (failed) return -1
        if (!at(Tk.IntLit)) {
            fail("expected an integer literal in '@FieldOffset(n)'")
            return -1
        }
        val tok = cur()
        var value = -1
        if (tok.intValue >= 0L && tok.intValue <= 4095L && !tok.longSuffix && !tok.unsignedSuffix)
            value = tok.intValue.toInt()
        else fail("'@FieldOffset' must be an Int from 0 to 4095")
        advance()
        expect(Tk.RParen, "to close '@FieldOffset(...)'")
        return value
    }

    // An enum class without its own `toString()` prints the entry's name.
    private fun addEnumToString(members: ArrayList<ClassMember>, loc: SourceLoc) {
        for (m in members) {
            val f = m.method
            if (f != null && f.name == "toString" && f.params.isEmpty()) return
        }
        val toString = FunDecl("toString", loc, ArrayList<TypeParam>(), ArrayList<ParamDecl>(),
            TypeNode("String", loc, ArrayList<TypeNode>(), false), MemberExpr(loc, ThisExpr(loc), "name", loc, false),
            true, false, false, false, false, true, false, "")
        members.add(ClassMember(ClassMemberKind.Method, null, null, toString))
    }

    // An enum class without its own `hashCode()` hashes the entry's ordinal.
    private fun addEnumHashCode(members: ArrayList<ClassMember>, loc: SourceLoc) {
        for (m in members) {
            val f = m.method
            if (f != null && f.name == "hashCode" && f.params.isEmpty()) return
        }
        val args = ArrayList<Expr>()
        args.add(MemberExpr(loc, ThisExpr(loc), "ordinal", loc, false))
        val hashCode = FunDecl("hashCode", loc, ArrayList<TypeParam>(), ArrayList<ParamDecl>(),
            TypeNode("ULong", loc, ArrayList<TypeNode>(), false), CallExpr(loc, "hashOf", ArrayList<TypeNode>(), args),
            true, false, false, false, false, true, false, "")
        members.add(ClassMember(ClassMemberKind.Method, null, null, hashCode))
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
            failed = fatal
            val m = parseMember(inInterface)
            if (failed) {
                syncStmt(start)
                continue
            }
            if (m != null) members.add(m)
            if (!at(Tk.Semi) && !at(Tk.RBrace) && !at(Tk.Eof) && !cur().nlBefore) {
                fail("unexpected ${describe(cur())}; use ';' or a newline to separate declarations")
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
            var initExpr: Expr? = null
            if (mods.isLateinit) {
                if (tn == null) fail("'lateinit' property '${name.text}' needs a type")
                else if (at(Tk.Assign) && !nl()) fail("'lateinit' property '${name.text}' cannot have an " +
                    "initializer")
                if (failed) return null
            } else {
                if (!at(Tk.Assign) || nl()) {
                    fail("property '${name.text}' must be initialized")
                    return null
                }
                advance()
                initExpr = parseExpr(kPrecNone)
            }
            val prop = PropertyDecl(isVal, mods.isPrivate, name.text, name.loc, tn, initExpr)
            prop.isInternal = mods.isInternal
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
        fail("expected a member declaration, found ${describe(cur())}")
        return null
    }

    private fun parseBlock(): BlockExpr {
        if (!enter(1)) return BlockExpr(cur().loc, ArrayList<Stmt>(), cur().loc)
        val r = parseBlockInner()
        depth -= 1
        return r
    }

    private fun parseBlockInner(): BlockExpr {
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
            failed = fatal
            val st = parseStmt()
            if (failed) {
                syncStmt(start)
                continue
            }
            stmts.add(st)
            if (!at(Tk.Semi) && !at(Tk.RBrace) && !at(Tk.Eof) && !cur().nlBefore) {
                fail("unexpected ${describe(cur())}; use ';' or a newline to separate statements")
                syncStmt(start)
            }
        }
        val rb = cur().loc
        expect(Tk.RBrace, "to close the block")
        popNl()
        return BlockExpr(startLoc, stmts, rb)
    }

    private fun parseStmt(): Stmt {
        if (!enter(1)) return ExprStmt(cur().loc, dummyExpr())
        val r = parseStmtInner()
        depth -= 1
        return r
    }

    private fun parseStmtInner(): Stmt {
        val k = cur().kind
        if (k == Tk.KwVal || k == Tk.KwVar) {
            return if (peek(1).kind == Tk.LParen) parseDestructure() else parseVarDecl()
        }
        // `ref var p = place`: a reference to a struct where it is stored.
        if (k == Tk.Ident && cur().text == "ref" && !peek(1).nlBefore &&
            (peek(1).kind == Tk.KwVar || peek(1).kind == Tk.KwVal)) {
            if (peek(1).kind == Tk.KwVal) fail("only 'ref var' is supported")
            advance()
            val v = parseVarDecl()
            v.isRef = true
            return v
        }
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

    private fun parseDestructure(): Stmt {
        val loc = cur().loc
        val isVal = at(Tk.KwVal)
        advance()
        advance()  // '('
        pushNl(true)
        val names = ArrayList<DestructureName>()
        while (!failed) {
            val name = expect(Tk.Ident, "(variable name)")
            names.add(DestructureName(name.text, name.loc))
            if (!at(Tk.Comma)) break
            advance()
            if (at(Tk.RParen)) break
        }
        expect(Tk.RParen, "to close the destructured names")
        popNl()
        if (!failed && (!at(Tk.Assign) || nl())) fail("a destructuring declaration must be initialized")
        if (failed) return ExprStmt(loc, dummyExpr())
        advance()
        return DestructureStmt(loc, isVal, names, parseExpr(kPrecNone))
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
            fail("variable '${name.text}' must be initialized")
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
        expect(Tk.LParen, "after '$what'")
        pushNl(true)
        val e = parseExpr(kPrecNone)
        expect(Tk.RParen, "to close the '$what' condition")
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
        if (!enter(1)) return dummyExpr()
        var lhs = parsePrefix()
        var chain = 0
        while (!failed) {
            val prec = infixPrec()
            if (prec == kPrecNone || prec <= minPrec) break
            // Left-associative chains nest to the left: count them as depth too.
            chain++
            if (!enter(chain)) break
            lhs = parseInfix(lhs, prec)
            depth -= chain
        }
        depth -= 1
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
                fail("expected an expression after infix function '$name'")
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
                fail(loc, "'step' can only be applied to a range without a step")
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
            if (!enter(1)) return dummyExpr()
            advance()
            val operand = parsePrefix()
            depth -= 1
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
            if (!enter(1)) return dummyExpr()
            advance()
            val operand = parsePrefix()
            depth -= 1
            return UnaryExpr(loc, op, operand)
        }
        if (k == Tk.PlusPlus || k == Tk.MinusMinus) {
            val inc = k == Tk.PlusPlus
            if (!enter(1)) return dummyExpr()
            advance()
            val target = parsePrefix()
            depth -= 1
            return IncDecExpr(loc, inc, true, target)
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
                    if (i + 1 >= toks.size()) return false
                    val nxt = toks[i + 1]
                    return !nxt.nlBefore && (nxt.kind == Tk.LParen || nxt.kind == Tk.LBrace)
                }
            } else if (k != Tk.Ident && k != Tk.Comma && k != Tk.Question && k != Tk.Dot &&
                       k != Tk.LParen && k != Tk.RParen && k != Tk.Arrow && k != Tk.Colon) {
                return false
            }
            i++
            steps++
        }
        return false
    }

    private fun skipTypeAt(start: Int, depth: Int): Int {
        if (depth > 64 || start >= toks.size()) return -1
        var i = start
        if (toks[i].kind == Tk.LParen) {
            i++
            if (i < toks.size() && toks[i].kind == Tk.RParen) {
                i++
            } else {
                while (true) {
                    if (i + 1 < toks.size() && toks[i].kind == Tk.Ident && toks[i + 1].kind == Tk.Colon) {
                        i += 2
                    }
                    i = skipTypeAt(i, depth + 1)
                    if (i < 0) return -1
                    if (i < toks.size() && toks[i].kind == Tk.Comma) {
                        i++
                        continue
                    }
                    break
                }
                if (i >= toks.size() || toks[i].kind != Tk.RParen) return -1
                i++
            }
            if (i < toks.size() && toks[i].kind == Tk.Arrow) {
                return skipTypeAt(i + 1, depth + 1)
            }
            while (i < toks.size() && toks[i].kind == Tk.Question) i++
            return i
        }
        if (toks[i].kind == Tk.Ident) {
            i++
            if (i < toks.size() && toks[i].kind == Tk.Lt && !toks[i].nlBefore) {
                i++
                while (true) {
                    i = skipTypeAt(i, depth + 1)
                    if (i < 0) return -1
                    if (i < toks.size() && toks[i].kind == Tk.Comma) {
                        i++
                        continue
                    }
                    break
                }
                if (i >= toks.size() || toks[i].kind != Tk.Gt) return -1
                i++
            }
            if (i < toks.size() && toks[i].kind == Tk.Question && !toks[i].nlBefore) i++
            return i
        }
        return -1
    }

    private fun hasLambdaArrow(): Boolean {
        var i = pos
        if (i >= toks.size()) return false
        if (toks[i].kind == Tk.Arrow) return true
        while (i < toks.size()) {
            if (toks[i].kind != Tk.Ident) return false
            i++
            if (i < toks.size() && toks[i].kind == Tk.Colon) {
                i = skipTypeAt(i + 1, 0)
                if (i < 0) return false
            }
            if (i < toks.size() && toks[i].kind == Tk.Comma) {
                i++
                continue
            }
            return i < toks.size() && toks[i].kind == Tk.Arrow
        }
        return false
    }

    private fun parseLambda(): Expr {
        if (!enter(1)) return dummyExpr()
        val r = parseLambdaInner()
        depth -= 1
        return r
    }

    private fun parseLambdaInner(): Expr {
        val loc = cur().loc
        expect(Tk.LBrace, "")
        val hasArrow = hasLambdaArrow()
        val params = ArrayList<LambdaParam>()
        if (hasArrow) {
            pushNl(true)
            while (!at(Tk.Arrow) && !failed) {
                val p = expect(Tk.Ident, "(lambda parameter name)")
                if (failed) break
                var pt: TypeNode? = null
                if (at(Tk.Colon)) {
                    advance()
                    pt = parseType()
                }
                params.add(LambdaParam(p.loc, p.text, pt))
                if (!at(Tk.Comma)) break
                advance()
            }
            expect(Tk.Arrow, "in lambda")
            popNl()
        }
        pushNl(false)
        val stmts = ArrayList<Stmt>()
        while (!at(Tk.RBrace) && !at(Tk.Eof)) {
            if (at(Tk.Semi)) {
                advance()
                continue
            }
            val start = pos
            failed = fatal
            val st = parseStmt()
            if (failed) {
                syncStmt(start)
                continue
            }
            stmts.add(st)
            if (!at(Tk.Semi) && !at(Tk.RBrace) && !at(Tk.Eof) && !cur().nlBefore) {
                fail("unexpected ${describe(cur())}; use ';' or a newline to separate statements")
                syncStmt(start)
            }
        }
        val rb = cur().loc
        expect(Tk.RBrace, "to close the lambda")
        popNl()
        return LambdaExpr(loc, params, hasArrow, BlockExpr(loc, stmts, rb))
    }

    private fun parsePostfix(): Expr {
        var e = parsePrimary()
        var chain = 0
        while (!failed) {
            val isOp = at(Tk.Dot) || at(Tk.QuestionDot) ||  // a newline before '.' or '?.' is allowed
                (!nl() && (at(Tk.LBracket) || (at(Tk.Bang) && peek(1).kind == Tk.Bang) || at(Tk.LParen) ||
                           at(Tk.PlusPlus) || at(Tk.MinusMinus))) ||
                (!cur().nlBefore && at(Tk.LBrace))
            if (!isOp) break
            // Postfix chains nest to the left: count them as depth too.
            chain++
            if (!enter(chain)) return e
            val next = parsePostfixOp(e)
            depth -= chain
            if (next == null) return e
            e = next
        }
        return e
    }

    // One postfix operation applied to `e`; null after an error.
    private fun parsePostfixOp(e: Expr): Expr? {
        if (at(Tk.Dot) || at(Tk.QuestionDot)) {
            val safe = at(Tk.QuestionDot)
            advance()
            val name = expect(Tk.Ident, if (safe) "after '?.'" else "after '.'")
            if (failed) return null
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
                val args = if (at(Tk.LParen) && !cur().nlBefore) parseCallArgs() else ArrayList<Expr>()
                if (at(Tk.LBrace) && !cur().nlBefore) args.add(parseLambda())
                return MemberCallExpr(e.loc, e, name.text, name.loc, targs, args, false, safe)
            }
            if ((at(Tk.LParen) && !nl()) || (at(Tk.LBrace) && !cur().nlBefore)) {
                val args = if (at(Tk.LParen)) parseCallArgs() else ArrayList<Expr>()
                if (at(Tk.LBrace) && !cur().nlBefore) args.add(parseLambda())
                return MemberCallExpr(e.loc, e, name.text, name.loc, ArrayList<TypeNode>(), args, false, safe)
            }
            return MemberExpr(e.loc, e, name.text, name.loc, safe)
        }
        if (at(Tk.LBracket)) {
            val loc = cur().loc
            advance()
            pushNl(true)
            val idx = parseExpr(kPrecNone)
            expect(Tk.RBracket, "to close the index")
            popNl()
            return IndexExpr(loc, e, idx)
        }
        if (at(Tk.Bang)) {
            val loc = cur().loc
            advance()
            advance()
            return NotNullExpr(loc, e)
        }
        if (at(Tk.LParen)) {
            val loc = cur().loc
            val args = parseCallArgs()
            if (at(Tk.LBrace) && !cur().nlBefore) args.add(parseLambda())
            if (e is NameExpr) return CallExpr(e.loc, e.name, ArrayList<TypeNode>(), args)
            return InvokeExpr(loc, e, args)
        }
        if (at(Tk.LBrace)) {
            val loc = cur().loc
            val args = ArrayList<Expr>()
            args.add(parseLambda())
            if (e is NameExpr) return CallExpr(e.loc, e.name, ArrayList<TypeNode>(), args)
            return InvokeExpr(loc, e, args)
        }
        val loc = cur().loc
        val inc = at(Tk.PlusPlus)
        advance()
        return IncDecExpr(loc, inc, false, e)
    }

    private fun startsExpr(k: Tk): Boolean = when (k) {
        Tk.IntLit, Tk.DoubleLit, Tk.StringLit, Tk.TemplateStart, Tk.CharLit, Tk.Ident,
        Tk.KwTrue, Tk.KwFalse, Tk.KwNull, Tk.KwThis, Tk.KwSuper,
        Tk.KwIf, Tk.KwWhen, Tk.KwReturn, Tk.KwBreak, Tk.KwContinue,
        Tk.LParen, Tk.LBrace, Tk.Minus, Tk.Plus, Tk.Bang, Tk.PlusPlus, Tk.MinusMinus -> true
        else -> false
    }

    private fun parseTemplate(): Expr {
        val loc = cur().loc
        advance()
        val parts = ArrayList<Expr>()
        // The parts become a left-associative '+' chain: count them as depth.
        var chain = 0
        while (!failed && !at(Tk.TemplateEnd)) {
            if (!enter(1)) return dummyExpr()
            chain++
            if (at(Tk.StringLit)) {
                parts.add(StringLitExpr(cur().loc, cur().strValue))
                advance()
            } else {
                expect(Tk.TemplateExprStart, "in the string")
                pushNl(true)
                parts.add(parseExpr(kPrecNone))
                popNl()
                expect(Tk.TemplateExprEnd, "to close the string template")
            }
        }
        depth -= chain
        expect(Tk.TemplateEnd, "")
        return TemplateExpr(loc, parts)
    }

    // After '(': a parenthesized expression or a tuple.
    private fun parseParenRest(loc: SourceLoc): Expr {
        val names = ArrayList<String>()
        val elems = ArrayList<Expr>()
        while (!failed) {
            if (at(Tk.Ident) && peek(1).kind == Tk.Assign) {
                names.add(cur().text)
                advance()
                advance()
            }
            elems.add(parseExpr(kPrecNone))
            if (!at(Tk.Comma)) break
            advance()
            if (elems.size() > 1 && at(Tk.RParen)) break
        }
        if (elems.size() == 1 && names.isEmpty()) {
            expect(Tk.RParen, "to close the parenthesized expression")
            return elems[0]
        }
        expect(Tk.RParen, "to close the tuple")
        if (failed) return dummyExpr()
        if (!names.isEmpty() && names.size() != elems.size()) fail("name every field of a tuple or none")
        tupleShape(names, elems.size(), loc)
        return TupleExpr(loc, names, elems)
    }

    private fun parsePrimary(): Expr {
        val t = cur()
        val loc = t.loc
        return when (t.kind) {
            Tk.IntLit -> {
                advance()
                IntLitExpr(loc, t.intValue, false, t.longSuffix, t.unsignedSuffix)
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
            Tk.TemplateStart -> parseTemplate()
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
                    if (!enter(1)) return dummyExpr()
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
                    val args = if (at(Tk.LParen) && !cur().nlBefore) parseCallArgs() else ArrayList<Expr>()
                    if (at(Tk.LBrace) && !cur().nlBefore) args.add(parseLambda())
                    depth -= 1
                    CallExpr(loc, callee, targs, args)
                } else {
                    advance()
                    NameExpr(loc, t.text)
                }
            }
            Tk.LParen -> {
                if (!enter(1)) return dummyExpr()
                advance()
                pushNl(true)
                val e = parseParenRest(loc)
                popNl()
                depth -= 1
                e
            }
            Tk.KwIf -> parseIf()
            Tk.KwWhen -> parseWhen()
            Tk.KwReturn -> {
                advance()
                if (at(Tk.At)) fail("labeled returns are not supported yet")
                val v = if (!nl() && startsExpr(cur().kind)) parseExpr(kPrecNone) else null
                ReturnExpr(loc, v)
            }
            Tk.KwBreak -> {
                advance()
                if (at(Tk.At)) fail("labeled break/continue is not supported yet")
                BreakExpr(loc)
            }
            Tk.KwContinue -> {
                advance()
                if (at(Tk.At)) fail("labeled break/continue is not supported yet")
                ContinueExpr(loc)
            }
            Tk.LBrace -> parseLambda()
            Tk.KwThrow, Tk.KwTry, Tk.KwObject -> {
                fail("'${t.text}' is not supported yet")
                dummyExpr()
            }
            Tk.KwWhile, Tk.KwDo, Tk.KwFor -> {
                fail("'${t.text}' is a statement and cannot be used as an expression")
                dummyExpr()
            }
            Tk.KwVal, Tk.KwVar -> {
                fail("a declaration is not allowed here")
                dummyExpr()
            }
            else -> {
                fail("expected an expression, found ${describe(t)}")
                dummyExpr()
            }
        }
    }

    private fun parseIf(): Expr {
        if (!enter(1)) return dummyExpr()
        val r = parseIfInner()
        depth -= 1
        return r
    }

    private fun parseIfInner(): Expr {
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
        if (!enter(1)) return dummyExpr()
        val r = parseWhenInner()
        depth -= 1
        return r
    }

    private fun parseWhenInner(): Expr {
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
                fail("unexpected ${describe(cur())}; use ';' or a newline to separate 'when' branches")
            }
        }
        expect(Tk.RBrace, "to close the 'when' body")
        popNl()
        return WhenExpr(loc, subject, subjectVar, branches)
    }
}

fun parse(tokens: ArrayList<Token>, diags: Diagnostics): AstFile =
    Parser(tokens, diags).parseFile()
