// Classes, interfaces, structs and enums: headers, supertypes and members.

class ClassParser(private val parser: Parser) {
    private val c: ParserCursor = parser.cursor

    private fun parseSupertypes(out: ArrayList<SuperTypeEntry>) {
        if (!c.at(Tk.Colon)) return
        c.advance()
        while (!c.failed()) {
            val sname = c.expect(Tk.Ident, "(supertype name)")
            if (c.failed()) return
            val stName = parser.types.qualifiedRest(sname.text)
            val targs = ArrayList<TypeNode>()
            if (c.at(Tk.Lt) && !c.nl()) {
                if (!c.enter(1)) return
                c.advance()
                c.pushNl(true)
                while (!c.failed()) {
                    targs.add(parser.types.parseType())
                    if (!c.at(Tk.Comma)) break
                    c.advance()
                }
                c.expect(Tk.Gt, "to close the type arguments")
                c.popNl()
                c.leave(1)
            }
            var hasCtor = false
            var ctorArgs = ArrayList<Expr>()
            if (c.at(Tk.LParen) && !c.nl()) {
                hasCtor = true
                ctorArgs = parser.exprs.parseCallArgs()
            }
            out.add(SuperTypeEntry(stName, sname.loc, targs, hasCtor, ctorArgs))
            if (!c.at(Tk.Comma)) break
            c.advance()
        }
    }

    internal fun parseInterface(mods: DeclMods): ClassDecl {
        c.expect(Tk.KwInterface, "")
        val name = c.expect(Tk.Ident, "(interface name)")
        val tps = if (c.at(Tk.Lt) && !c.nl()) parser.types.parseTypeParams() else ArrayList<TypeParam>()
        if (c.at(Tk.LParen)) c.fail("an interface cannot have a constructor")
        val supers = ArrayList<SuperTypeEntry>()
        if (!c.failed()) parseSupertypes(supers)
        val entries = ArrayList<EnumEntryDecl>()
        val members = ArrayList<ClassMember>()
        if (!c.failed() && c.at(Tk.LBrace)) parseClassBody(true, false, entries, members)
        val cd = ClassDecl(
            name.text, name.loc, tps, mods.isPrivate, true,
            false, false, mods.isSealed, false,
            ArrayList<CtorParam>(), supers, entries, members
        )
        cd.isInternal = mods.isInternal
        return cd
    }

    internal fun parseClass(mods: DeclMods): ClassDecl {
        c.expect(Tk.KwClass, "")
        val name = c.expect(Tk.Ident, "(class name)")
        val tps = if (c.at(Tk.Lt) && !c.nl()) {
            if (mods.isEnum) c.fail("enum classes cannot have type parameters")
            parser.types.parseTypeParams()
        } else ArrayList<TypeParam>()
        val params = ArrayList<CtorParam>()
        if (!c.failed() && c.at(Tk.LParen)) {
            c.advance()
            c.pushNl(true)
            while (!c.at(Tk.RParen) && !c.failed()) {
                var priv = false
                var intl = false
                if (c.at(Tk.Ident) && (c.cur().text == "private" || c.cur().text == "internal") &&
                    (c.peek(1).kind == Tk.KwVal || c.peek(1).kind == Tk.KwVar)) {
                    priv = c.cur().text == "private"
                    intl = !priv
                    c.advance()
                }
                var kind = CtorParamKind.Plain
                if (c.at(Tk.KwVal)) {
                    kind = CtorParamKind.Val
                    c.advance()
                } else if (c.at(Tk.KwVar)) {
                    kind = CtorParamKind.Var
                    c.advance()
                }
                val pname = c.expect(Tk.Ident, "(parameter name)")
                c.expect(Tk.Colon, "after parameter name")
                val pt = parser.types.parseType()
                val cp = CtorParam(kind, priv, pname.text, pname.loc, pt)
                cp.isInternal = intl
                params.add(cp)
                if (!c.at(Tk.Comma)) break
                c.advance()
            }
            c.expect(Tk.RParen, "to close the constructor parameters")
            c.popNl()
        }
        val supers = ArrayList<SuperTypeEntry>()
        if (!c.failed()) parseSupertypes(supers)
        val entries = ArrayList<EnumEntryDecl>()
        val members = ArrayList<ClassMember>()
        if (!c.failed() && c.at(Tk.LBrace)) parseClassBody(false, mods.isEnum, entries, members)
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

    // `error object Name` or `error class Name(val a: T, ...)`: a final class
    // under `Error` (docs/design/errors.md).
    internal fun parseErrorClass(mods: DeclMods): ClassDecl {
        val isObject = c.at(Tk.KwObject)
        c.advance()  // 'object' or 'class'
        val name = c.expect(Tk.Ident, "(error name)")
        val params = ArrayList<CtorParam>()
        if (!c.failed() && c.at(Tk.Lt) && !c.nl()) c.fail("errors cannot have type parameters")
        if (isObject) {
            if (!c.failed() && c.at(Tk.LParen) && !c.nl())
                c.fail("an 'error object' has no fields; declare an 'error class'")
        } else if (!c.failed()) {
            if (!c.at(Tk.LParen)) c.fail("an 'error class' needs a constructor; declare an 'error object' instead")
            else parseErrorFields(params)
        }
        if (!c.failed() && c.at(Tk.Colon)) c.fail("errors cannot inherit from classes or implement interfaces")
        if (!c.failed() && c.at(Tk.LBrace) && !c.cur().nlBefore) c.fail("errors cannot have a body yet")
        val cd = ClassDecl(
            name.text, name.loc, ArrayList<TypeParam>(), mods.isPrivate, false,
            false, false, false, false,
            params, ArrayList<SuperTypeEntry>(), ArrayList<EnumEntryDecl>(), ArrayList<ClassMember>()
        )
        cd.isInternal = mods.isInternal
        cd.isError = true
        cd.isErrorObject = isObject
        return cd
    }

    private fun parseErrorFields(params: ArrayList<CtorParam>) {
        c.advance()  // '('
        c.pushNl(true)
        while (!c.at(Tk.RParen) && !c.failed()) {
            var priv = false
            var intl = false
            if (c.at(Tk.Ident) && (c.cur().text == "private" || c.cur().text == "internal") &&
                c.peek(1).kind == Tk.KwVal) {
                priv = c.cur().text == "private"
                intl = !priv
                c.advance()
            }
            if (!c.at(Tk.KwVal)) {
                c.fail("the fields of an 'error class' are 'val' parameters")
                break
            }
            c.advance()
            val pname = c.expect(Tk.Ident, "(field name)")
            c.expect(Tk.Colon, "after field name")
            val pt = parser.types.parseType()
            val cp = CtorParam(CtorParamKind.Val, priv, pname.text, pname.loc, pt)
            cp.isInternal = intl
            params.add(cp)
            if (!c.at(Tk.Comma)) break
            c.advance()
        }
        c.expect(Tk.RParen, "to close the error's fields")
        c.popNl()
    }

    // `struct Name(val a: T, ...) { methods }`; the fields are the
    // constructor's parameters.
    internal fun parseStruct(mods: DeclMods): ClassDecl {
        c.advance()  // 'struct'
        val name = c.expect(Tk.Ident, "(struct name)")
        val explicit = mods.layout == "Explicit"
        val tps = if (c.at(Tk.Lt) && !c.nl()) parser.types.parseTypeParams() else ArrayList<TypeParam>()
        if (!c.failed() && explicit && !tps.isEmpty()) {
            c.fail(name.loc, "a generic struct cannot have an explicit layout: it is laid out per type argument")
        }
        for (tp in tps) {
            if (!c.failed() && tp.bound != null) c.fail(tp.loc, "a struct's type parameters cannot have bounds yet")
        }
        val params = ArrayList<CtorParam>()
        c.expect(Tk.LParen, "(the fields of a struct are its constructor parameters)")
        if (!c.failed()) {
            c.pushNl(true)
            while (!c.at(Tk.RParen) && !c.failed()) {
                var offset = -1
                if (c.at(Tk.At)) offset = parseFieldOffset()
                var priv = false
                var intl = false
                if (c.at(Tk.Ident) && (c.cur().text == "private" || c.cur().text == "internal") &&
                    (c.peek(1).kind == Tk.KwVal || c.peek(1).kind == Tk.KwVar)) {
                    priv = c.cur().text == "private"
                    intl = !priv
                    c.advance()
                }
                var kind = CtorParamKind.Val
                if (c.at(Tk.KwVar)) kind = CtorParamKind.Var
                else if (!c.at(Tk.KwVal)) c.fail("a struct field is declared with 'val' or 'var'")
                c.advance()
                val pname = c.expect(Tk.Ident, "(field name)")
                c.expect(Tk.Colon, "after field name")
                val pt = parser.types.parseType()
                if (!c.failed() && explicit && offset < 0) c.fail(pname.loc, "field '${pname.text}' needs '@FieldOffset(n)' " +
                    "in an explicit layout")
                if (!c.failed() && !explicit && offset >= 0) c.fail(pname.loc, "'@FieldOffset' needs " +
                    "'@StructLayout(LayoutKind.Explicit)' on the struct")
                val cp = CtorParam(kind, priv, pname.text, pname.loc, pt)
                cp.isInternal = intl
                cp.offset = offset
                params.add(cp)
                if (!c.at(Tk.Comma)) break
                c.advance()
            }
            c.expect(Tk.RParen, "to close the struct fields")
            c.popNl()
        }
        if (!c.failed() && c.at(Tk.Colon)) c.fail("a struct cannot have supertypes yet")
        val entries = ArrayList<EnumEntryDecl>()
        val members = ArrayList<ClassMember>()
        if (!c.failed() && c.at(Tk.LBrace)) parseClassBody(false, false, entries, members)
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
        c.advance()  // '@'
        val name = c.expect(Tk.Ident, "annotation name after '@'")
        if (!c.failed() && name.text != "FieldOffset") c.fail(name.loc, "only '@FieldOffset' is allowed on a struct field")
        c.expect(Tk.LParen, "after '@FieldOffset'")
        if (c.failed()) return -1
        if (!c.at(Tk.IntLit)) {
            c.fail("expected an integer literal in '@FieldOffset(n)'")
            return -1
        }
        val tok = c.cur()
        var value = -1
        if (tok.intValue in 0L..4095L && !tok.longSuffix && !tok.unsignedSuffix)
            value = tok.intValue.toInt()
        else c.fail("'@FieldOffset' must be an Int from 0 to 4095")
        c.advance()
        c.expect(Tk.RParen, "to close '@FieldOffset(...)'")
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
        c.expect(Tk.LBrace, "")
        c.pushNl(false)
        if (isEnum) {
            while (!c.at(Tk.RBrace) && !c.at(Tk.Semi) && !c.at(Tk.Eof) && !c.failed()) {
                val ename = c.expect(Tk.Ident, "(enum entry name)")
                val args = if (c.at(Tk.LParen) && !c.nl()) parser.exprs.parseCallArgs() else ArrayList<Expr>()
                entries.add(EnumEntryDecl(ename.text, ename.loc, args))
                if (c.at(Tk.Comma)) {
                    c.advance()
                    continue
                }
                if (c.at(Tk.Semi) || c.at(Tk.RBrace) || c.at(Tk.Eof)) break
                c.fail("expected ',', ';' or '}' after enum entry")
            }
            if (c.at(Tk.Semi)) c.advance()
        }
        while (!c.at(Tk.RBrace) && !c.at(Tk.Eof)) {
            if (c.at(Tk.Semi)) {
                c.advance()
                continue
            }
            val start = c.mark()
            c.clearFailure()
            val m = parseMember(inInterface)
            if (c.failed()) {
                c.syncStmt(start)
                continue
            }
            if (m != null) members.add(m)
            if (!c.at(Tk.Semi) && !c.at(Tk.RBrace) && !c.at(Tk.Eof) && !c.cur().nlBefore) {
                c.fail("unexpected ${c.describe(c.cur())}; use ';' or a newline to separate declarations")
                c.syncStmt(start)
            }
        }
        c.expect(Tk.RBrace, "to close the class body")
        c.popNl()
    }

    private fun parseMember(inInterface: Boolean): ClassMember? {
        val mods = parseDeclMods(c, false)
        if (c.failed()) return null
        if (c.at(Tk.KwFun)) {
            val fn = parser.decls.parseFun(mods, inInterface)
            return if (c.failed()) null else ClassMember(ClassMemberKind.Method, null, null, fn)
        }
        if (c.at(Tk.KwVal) || c.at(Tk.KwVar)) {
            if (inInterface) {
                c.fail("properties in interfaces are not supported yet")
                return null
            }
            val isVal = c.at(Tk.KwVal)
            c.advance()
            val name = c.expect(Tk.Ident, "(property name)")
            var tn: TypeNode? = null
            if (c.at(Tk.Colon)) {
                c.advance()
                tn = parser.types.parseType()
            }
            var initExpr: Expr? = null
            if (mods.isLateinit) {
                if (tn == null) c.fail("'lateinit' property '${name.text}' needs a type")
                else if (c.at(Tk.Assign) && !c.nl()) c.fail("'lateinit' property '${name.text}' cannot have an " +
                    "initializer")
                if (c.failed()) return null
            } else {
                if (!c.at(Tk.Assign) || c.nl()) {
                    c.fail("property '${name.text}' must be initialized")
                    return null
                }
                c.advance()
                initExpr = parser.exprs.parseExpr()
            }
            val prop = PropertyDecl(isVal, mods.isPrivate, name.text, name.loc, tn, initExpr)
            prop.isInternal = mods.isInternal
            prop.isInline = mods.isInline
            return if (c.failed()) null else ClassMember(ClassMemberKind.Property, prop, null, null)
        }
        if (c.at(Tk.Ident) && c.cur().text == "init" && c.peek(1).kind == Tk.LBrace) {
            if (inInterface) {
                c.fail("interfaces cannot have 'init' blocks")
                return null
            }
            c.advance()
            val blk = parser.stmts.parseBlock()
            return if (c.failed()) null else ClassMember(ClassMemberKind.Init, null, blk, null)
        }
        c.fail("expected a member declaration, found ${c.describe(c.cur())}")
        return null
    }
}
