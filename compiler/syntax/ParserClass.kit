// Classes, interfaces, structs and enums: headers, supertypes and members.

// The braces of a class body.

import kit.collection.*
import kit.core.*

private class BodyBraces(val lbrace: SourceLoc, val rbrace: SourceLoc)

class ClassParser(private val parser: Parser) {
    private val c: ParserCursor = parser.cursor

    // The name of a declaration, "" if a syntax error left it without one.
    private fun declName(name: Token): String = if (name.kind == Tk.Ident) name.text else ""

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
            val entry = SuperTypeEntry(stName, sname.loc, targs, hasCtor, ctorArgs)
            if (c.at(Tk.Ident) && c.cur().text == "by" && !c.cur().nlBefore) {
                if (hasCtor) {
                    c.fail("'$stName' cannot both take arguments and be delegated: write '$stName(...)' or " +
                        "'$stName by field'")
                    return
                }
                c.advance()
                val field = c.expect(Tk.Ident, "(the field that '$stName' is delegated to)")
                if (c.failed()) return
                entry.delegate = field.text
                entry.delegateLoc = field.loc
            }
            out.add(entry)
            if (!c.at(Tk.Comma)) break
            c.advance()
        }
    }

    // `trait T(params) : Supers { ... }`.
    internal fun parseTrait(mods: DeclMods): ClassDecl {
        val kwLoc = c.cur().loc
        c.advance()  // 'trait'
        val name = c.expect(Tk.Ident, "(trait name)")
        val tps = if (c.at(Tk.Lt) && !c.nl()) parser.types.parseTypeParams() else ArrayList<TypeParam>()
        val params = ArrayList<CtorParam>()
        val members = ArrayList<ClassMember>()
        val hasParens = c.at(Tk.LParen)
        if (!c.failed() && c.at(Tk.LParen)) parseTraitParams(params, members, name.text)
        val supers = ArrayList<SuperTypeEntry>()
        if (!c.failed()) parseSupertypes(supers)
        val entries = ArrayList<EnumEntryDecl>()
        var body = BodyBraces(noSpan(), noSpan())
        if (!c.failed() && c.at(Tk.LBrace)) body = parseClassBody(true, false, name.text, entries, members)
        val cd = ClassDecl(
            declName(name), name.loc, tps, mods.isPrivate, mods.isSealed, false,
            params, supers, entries, members
        )
        cd.isInternal = mods.isInternal
        cd.isTrait = true
        cd.hasParens = hasParens
        noteExtent(cd, mods, kwLoc, body)
        return cd
    }

    // `(path: String, size: Int)`: the parameters of a trait, which only its field initializers and `init` blocks
    // see; the class that implements it passes them. `val x: T` / `var x: T` (optionally `private` or `internal`)
    // is the parameter `x` plus the stored field `val x: T = x` (the parameter shadows the field in its own
    // initializer), added to `members` ahead of the body's.
    private fun parseTraitParams(params: ArrayList<CtorParam>, members: ArrayList<ClassMember>, traitName: String) {
        c.advance()  // '('
        c.pushNl(true)
        while (!c.at(Tk.RParen) && !c.failed()) {
            val startLoc = c.cur().loc
            var priv = false
            var intl = false
            if (c.at(Tk.Ident) && (c.cur().text == "private" || c.cur().text == "internal") &&
                (c.peek(1).kind == Tk.KwVal || c.peek(1).kind == Tk.KwVar)) {
                priv = c.cur().text == "private"
                intl = !priv
                c.advance()
            }
            var isField = false
            var isVal = true
            if (c.at(Tk.KwVal)) {
                isField = true
                c.advance()
            } else if (c.at(Tk.KwVar)) {
                isField = true
                isVal = false
                c.advance()
            }
            val pname = c.expect(Tk.Ident, "(parameter name)")
            c.expect(Tk.Colon, "after parameter name")
            val pt = parser.types.parseType()
            if (pname.kind == Tk.Ident) {
                params.add(CtorParam(CtorParamKind.Plain, false, pname.text, pname.loc, pt))
                if (isField && !c.failed()) addTraitParamField(members, traitName, pname, pt, isVal, priv, intl, startLoc)
            }
            if (!c.at(Tk.Comma)) break
            c.advance()
        }
        c.expect(Tk.RParen, "to close the trait parameters")
        c.popNl()
    }

    // The member `val name: T = name` of a trait for its parameter `val name: T`, with the slots of a stored field.
    private fun addTraitParamField(
        members: ArrayList<ClassMember>, traitName: String, name: Token, tn: TypeNode, isVal: Boolean,
        priv: Boolean, intl: Boolean, startLoc: SourceLoc
    ) {
        val prop = PropertyDecl(isVal, priv, name.text, name.loc, tn, NameExpr(name.loc, name.text))
        prop.isInternal = intl
        prop.startLoc = startLoc
        prop.endLoc = c.peek(-1).loc
        val key = if (priv) "$traitName\$${name.text}" else name.text
        val ps = ArrayList<ParamDecl>()
        ps.add(ParamDecl("value", name.loc, tn))
        prop.getter = accessor("get", key, name.loc, ArrayList<ParamDecl>(), tn, null, false, true)
        prop.setter = accessor("set", key, name.loc, ps, null, null, false, true)
        members.add(ClassMember(ClassMemberKind.Property, prop, null, null))
        members.add(ClassMember(ClassMemberKind.Method, null, null, prop.getter))
        members.add(ClassMember(ClassMemberKind.Method, null, null, prop.setter))
    }

    internal fun parseClass(mods: DeclMods): ClassDecl {
        val kwLoc = c.expect(Tk.KwClass, "").loc
        val name = c.expect(Tk.Ident, "(class name)")
        val tps = if (c.at(Tk.Lt) && !c.nl()) {
            if (mods.isEnum) c.fail("enum classes cannot have type parameters")
            parser.types.parseTypeParams()
        } else ArrayList<TypeParam>()
        val params = ArrayList<CtorParam>()
        var hasParens = false
        if (!c.failed() && c.at(Tk.LParen)) {
            hasParens = true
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
                if (pname.kind == Tk.Ident) params.add(cp)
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
        var body = BodyBraces(noSpan(), noSpan())
        if (!c.failed() && c.at(Tk.LBrace)) body = parseClassBody(false, mods.isEnum, name.text, entries, members)
        val ctorFun = firstConstructorFun(members)
        if (ctorFun != null && !c.failed()) checkConstructorClass(name, hasParens, members)
        for (m in members) {
            val pd = m.prop
            if (pd != null && pd.offset >= 0 && !c.failed()) c.fail(pd.loc, "'@FieldOffset' is only allowed on a struct field")
        }
        if (mods.isEnum && !c.failed()) {
            addEnumToString(members, name.loc)
            addEnumHashCode(members, name.loc)
        }
        val cd = ClassDecl(
            declName(name), name.loc, tps, mods.isPrivate, false, mods.isEnum,
            params, supers, entries, members
        )
        cd.isInternal = mods.isInternal
        cd.hasConstructorFuns = ctorFun != null
        cd.hasParens = hasParens
        noteExtent(cd, mods, kwLoc, body)
        return cd
    }

    // `object Name [: Traits] [{ ... }]`: a class with one instance (docs/design/objects.md).
    internal fun parseObject(mods: DeclMods): ClassDecl {
        val kwLoc = c.expect(Tk.KwObject, "").loc
        val name = c.expect(Tk.Ident, "(object name)")
        if (!c.failed() && c.at(Tk.Lt) && !c.nl())
            c.fail("an object cannot have type parameters: it has one instance")
        if (!c.failed() && c.at(Tk.LParen) && !c.nl())
            c.fail("an object cannot have constructor parameters: it is never constructed")
        val supers = ArrayList<SuperTypeEntry>()
        if (!c.failed()) parseSupertypes(supers)
        val entries = ArrayList<EnumEntryDecl>()
        val members = ArrayList<ClassMember>()
        var body = BodyBraces(noSpan(), noSpan())
        if (!c.failed() && c.at(Tk.LBrace)) body = parseClassBody(false, false, name.text, entries, members)
        val ctorFun = firstConstructorFun(members)
        if (ctorFun != null && !c.failed())
            c.fail(ctorFun.loc, "an object cannot have 'constructor fun's: it is never constructed")
        for (m in members) {
            val pd = m.prop
            if (pd != null && pd.offset >= 0 && !c.failed()) c.fail(pd.loc, "'@FieldOffset' is only allowed on a struct field")
        }
        val cd = ClassDecl(
            declName(name), name.loc, ArrayList<TypeParam>(), mods.isPrivate, false, false,
            ArrayList<CtorParam>(), supers, entries, members
        )
        cd.isInternal = mods.isInternal
        cd.isObject = true
        noteExtent(cd, mods, kwLoc, body)
        return cd
    }

    // Where `cd` starts (at `mods`, else at its keyword) and the braces of its body, if it has one.
    private fun noteExtent(cd: ClassDecl, mods: DeclMods, kwLoc: SourceLoc, body: BodyBraces) {
        cd.startLoc = if (mods.startLoc.isValid()) mods.startLoc else kwLoc
        cd.hasBody = body.lbrace.isValid()
        cd.lbrace = body.lbrace
        cd.rbrace = body.rbrace
        cd.layout = mods.layout
    }

    private fun firstConstructorFun(members: ArrayList<ClassMember>): FunDecl? {
        for (m in members) {
            val f = m.method
            if (f != null && f.isConstructor) return f
        }
        return null
    }

    // A class with `constructor fun`s builds itself with object literals: it has no primary constructor and no
    // `init` blocks.
    private fun checkConstructorClass(name: Token, hasParens: Boolean, members: ArrayList<ClassMember>) {
        if (hasParens) {
            c.fail(name.loc, "'${name.text}' declares 'constructor fun's, so it cannot also have a primary " +
                "constructor '(...)': declare its fields in the body")
            return
        }
        for (m in members) {
            val blk = m.initBlock
            if (blk != null) {
                c.fail(blk.loc, "'${name.text}' declares 'constructor fun's, so it cannot have 'init' blocks: " +
                    "run the code in a constructor function")
                return
            }
        }
    }

    // `error object Name` or `error class Name(val a: T, ...)`: a final class
    // under `Error` (docs/design/errors.md).
    internal fun parseErrorClass(mods: DeclMods): ClassDecl {
        val kwLoc = c.peek(-1).loc  // 'error'
        val isObject = c.at(Tk.KwObject)
        c.advance()  // 'object' or 'class'
        val name = c.expect(Tk.Ident, "(error name)")
        val params = ArrayList<CtorParam>()
        val hasParens = !isObject && c.at(Tk.LParen)
        if (!c.failed() && c.at(Tk.Lt) && !c.nl()) c.fail("errors cannot have type parameters")
        if (isObject) {
            if (!c.failed() && c.at(Tk.LParen) && !c.nl())
                c.fail("an 'error object' has no fields; declare an 'error class'")
        } else if (!c.failed()) {
            if (!c.at(Tk.LParen)) c.fail("an 'error class' needs a constructor; declare an 'error object' instead")
            else parseErrorFields(params)
        }
        if (!c.failed() && c.at(Tk.Colon)) c.fail("errors cannot implement traits or inherit from classes")
        if (!c.failed() && c.at(Tk.LBrace) && !c.cur().nlBefore) c.fail("errors cannot have a body yet")
        val cd = ClassDecl(
            declName(name), name.loc, ArrayList<TypeParam>(), mods.isPrivate, false, false,
            params, ArrayList<SuperTypeEntry>(), ArrayList<EnumEntryDecl>(), ArrayList<ClassMember>()
        )
        cd.isInternal = mods.isInternal
        cd.isError = true
        cd.isErrorObject = isObject
        cd.isObject = isObject
        cd.hasParens = hasParens
        noteExtent(cd, mods, kwLoc, BodyBraces(noSpan(), noSpan()))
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
            if (pname.kind == Tk.Ident) params.add(cp)
            if (!c.at(Tk.Comma)) break
            c.advance()
        }
        c.expect(Tk.RParen, "to close the error's fields")
        c.popNl()
    }

    // `struct Name(val a: T, ...) { methods }`; the fields are the
    // constructor's parameters.
    internal fun parseStruct(mods: DeclMods): ClassDecl {
        val kwLoc = c.cur().loc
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
        val hasParens = c.at(Tk.LParen)
        if (!hasParens && !c.failed() && !c.at(Tk.LBrace) && !c.at(Tk.Colon))
            c.expect(Tk.LParen, "(the fields of a struct are its constructor parameters)")
        if (hasParens && !c.failed()) {
            c.advance()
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
                if (pname.kind == Tk.Ident) params.add(cp)
                if (!c.at(Tk.Comma)) break
                c.advance()
            }
            c.expect(Tk.RParen, "to close the struct fields")
            c.popNl()
        }
        val supers = ArrayList<SuperTypeEntry>()  // rejected by the checker: a struct cannot implement a trait yet
        if (!c.failed()) parseSupertypes(supers)
        val entries = ArrayList<EnumEntryDecl>()
        val members = ArrayList<ClassMember>()
        var body = BodyBraces(noSpan(), noSpan())
        if (!c.failed() && c.at(Tk.LBrace)) body = parseClassBody(false, false, name.text, entries, members)
        val ctorFun = firstConstructorFun(members)
        if (!c.failed()) liftStructFields(name, explicit, hasParens, ctorFun != null, params, members)
        val cd = ClassDecl(
            declName(name), name.loc, tps, mods.isPrivate, false, false,
            params, supers, entries, members
        )
        cd.isInternal = mods.isInternal
        cd.isStruct = true
        cd.explicitLayout = explicit
        cd.hasConstructorFuns = ctorFun != null
        cd.hasParens = hasParens
        noteExtent(cd, mods, kwLoc, body)
        return cd
    }

    // A struct with `constructor fun`s declares its fields in the body, `val x: Int` or `var x: Int` (with
    // `@FieldOffset(n)` in an explicit layout); they become its constructor parameters for the layout, as for a struct
    // with a primary constructor, which the checker does not give it.
    private fun liftStructFields(
        name: Token, explicit: Boolean, hasParens: Boolean, hasCtorFuns: Boolean, params: ArrayList<CtorParam>,
        members: ArrayList<ClassMember>
    ) {
        if (hasParens && hasCtorFuns) {
            c.fail(name.loc, "'${name.text}' declares 'constructor fun's, so it cannot also have a primary " +
                "constructor '(...)': declare its fields in the body")
            return
        }
        if (!hasParens && !hasCtorFuns) {
            c.fail(name.loc, "struct '${name.text}' needs a primary constructor '(val x: T, ...)' or 'constructor fun's")
            return
        }
        for (m in members) {
            val blk = m.initBlock
            if (blk != null && hasCtorFuns) {
                c.fail(blk.loc, "'${name.text}' declares 'constructor fun's, so it cannot have 'init' blocks: " +
                    "run the code in a constructor function")
                return
            }
        }
        val kept = ArrayList<ClassMember>()
        for (m in members) {
            val pd = m.prop
            if (pd == null || !pd.isLiteralField) {
                kept.add(m)
                continue
            }
            if (hasParens) {
                c.fail(pd.loc, "property '${pd.name}' must be initialized")
                return
            }
            if (pd.isInline) {
                c.fail(pd.loc, "an 'inline' property cannot be declared in a struct")
                return
            }
            if (explicit && pd.offset < 0) {
                c.fail(pd.loc, "field '${pd.name}' needs '@FieldOffset(n)' in an explicit layout")
                return
            }
            if (!explicit && pd.offset >= 0) {
                c.fail(pd.loc, "'@FieldOffset' needs '@StructLayout(LayoutKind.Explicit)' on the struct")
                return
            }
            val cp = CtorParam(if (pd.isVal) CtorParamKind.Val else CtorParamKind.Var, pd.isPrivate, pd.name, pd.loc, pd.typeNode!!)
            cp.isInternal = pd.isInternal
            cp.offset = pd.offset
            params.add(cp)
        }
        members.clear()
        members.addAll(kept)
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
            true, false, false, false, true, false, "")
        toString.isSynthetic = true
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
            true, false, false, false, true, false, "")
        hashCode.isSynthetic = true
        members.add(ClassMember(ClassMemberKind.Method, null, null, hashCode))
    }

    private fun parseClassBody(
        inInterface: Boolean,
        isEnum: Boolean,
        className: String,
        entries: ArrayList<EnumEntryDecl>,
        members: ArrayList<ClassMember>
    ): BodyBraces {
        val lbrace = c.cur().loc
        c.expect(Tk.LBrace, "")
        c.pushNl(false)
        if (isEnum) {
            while (!c.at(Tk.RBrace) && !c.at(Tk.Semi) && !c.at(Tk.Eof) && !c.failed()) {
                val ename = c.expect(Tk.Ident, "(enum entry name)")
                val args = if (c.at(Tk.LParen) && !c.nl()) parser.exprs.parseCallArgs() else ArrayList<Expr>()
                if (ename.kind == Tk.Ident) entries.add(EnumEntryDecl(ename.text, ename.loc, args))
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
            val m = parseMember(inInterface, className, members)
            if (c.failed()) {
                if (m != null) members.add(m)
                c.syncStmt(start)
                continue
            }
            if (m != null) members.add(m)
            if (!c.at(Tk.Semi) && !c.at(Tk.RBrace) && !c.at(Tk.Eof) && !c.cur().nlBefore) {
                c.fail("unexpected ${c.describe(c.cur())}; use ';' or a newline to separate declarations")
                c.syncStmt(start)
            }
        }
        val rbrace = c.cur().loc
        c.expect(Tk.RBrace, "to close the class body")
        c.popNl()
        return BodyBraces(lbrace, rbrace)
    }

    private fun startsAccessor(): Boolean =
        c.at(Tk.Ident) && (c.cur().text == "get" || c.cur().text == "set") && c.peek(1).kind == Tk.LParen

    // The accessor methods of a property are methods of the class named `get$x` and `set$x` (a trait's `private` or
    // `protected` field is `get$Trait$x`, so that two traits can both have one of the same name).
    private fun accessor(
        prefix: String, key: String, loc: SourceLoc, params: ArrayList<ParamDecl>, ret: TypeNode?, body: Expr?,
        exprBody: Boolean, isAbstract: Boolean
    ): FunDecl {
        val fd = FunDecl("$prefix\$$key", loc, ArrayList<TypeParam>(), params, ret, body, exprBody, false, false,
            isAbstract, false, false, "")
        fd.isAccessor = true
        return fd
    }

    // `get() = expr`, `get() { ... }`, `set(v) { ... }`: after the property's type.
    private fun parseAccessors(pd: PropertyDecl, key: String, tn: TypeNode) {
        while (startsAccessor() && !c.failed()) {
            val isGet = c.cur().text == "get"
            val at = c.cur().loc
            c.advance()
            c.advance()  // '('
            c.pushNl(true)
            var vname = ""
            if (!isGet) {
                vname = c.expect(Tk.Ident, "(the name of the new value)").text
                if (c.at(Tk.Colon)) c.fail("the parameter of 'set' takes the property's type: write 'set($vname)'")
            }
            c.expect(Tk.RParen, "after the accessor parameters")
            c.popNl()
            if (c.failed()) return
            if (isGet && pd.getter != null) c.fail(at, "'${pd.name}' has more than one 'get()'")
            if (!isGet && pd.setter != null) c.fail(at, "'${pd.name}' has more than one 'set(...)'")
            if (!isGet && pd.isVal) c.fail(at, "a 'val' cannot have 'set(...)'")
            if (c.failed()) return
            if (isGet) {
                if (c.at(Tk.Assign) && !c.nl()) {
                    c.advance()
                    pd.getter = accessor("get", key, pd.loc, ArrayList<ParamDecl>(), tn, parser.exprs.parseExpr(), true, false)
                    noteAccessor(pd.getter, at)
                } else if (c.at(Tk.LBrace)) {
                    pd.getter = accessor("get", key, pd.loc, ArrayList<ParamDecl>(), tn, parser.stmts.parseBlock(), false, false)
                    noteAccessor(pd.getter, at)
                } else {
                    c.fail("expected '=' or '{' after 'get()', found ${c.describe(c.cur())}")
                }
            } else {
                if (!c.at(Tk.LBrace)) {
                    c.fail("expected '{' after 'set($vname)', found ${c.describe(c.cur())}")
                    return
                }
                val ps = ArrayList<ParamDecl>()
                ps.add(ParamDecl(vname, at, tn))
                pd.setter = accessor("set", key, pd.loc, ps, null, parser.stmts.parseBlock(), false, false)
                noteAccessor(pd.setter, at)
            }
        }
    }

    // Just after the last token of the accessor that starts at `at`.
    private fun noteAccessor(fd: FunDecl?, at: SourceLoc) {
        if (fd == null) return
        fd.startLoc = at
        fd.endLoc = c.peek(-1).loc
    }

    // `val x[: T] by expr` / `var x[: T] by expr`, at the `by`: a field `$x$delegate` holding the delegate (a `var`:
    // a struct delegate is changed in place by its methods), and the computed property `x` that reads it with
    // `$x$delegate.getValue()` and, for a `var`, writes it with `$x$delegate.setValue(v)`. Without a type, the sema
    // takes the property's from `getValue()`.
    private fun parseDelegatedProperty(
        isVal: Boolean, mods: DeclMods, name: Token, tn: TypeNode?, inInterface: Boolean,
        members: ArrayList<ClassMember>, startLoc: SourceLoc
    ): ClassMember? {
        c.advance()  // 'by'
        if (inInterface) c.fail(name.loc, "a trait property cannot be delegated with 'by'")
        else if (mods.isLateinit) c.fail(name.loc, "a 'lateinit' property cannot be delegated with 'by'")
        else if (mods.isInline) c.fail(name.loc, "an 'inline' property cannot be delegated with 'by'")
        else if (mods.isProtected) c.fail(name.loc, "'protected' is only allowed in a trait")
        if (c.failed()) return null
        val delegateInit = parser.exprs.parseExpr()
        if (c.failed()) return null
        if (startsAccessor()) {
            c.fail("a delegated property cannot have 'get()' or 'set(...)': the delegate provides them")
            return null
        }
        val loc = name.loc
        val fieldName = "\$${name.text}\$delegate"
        val field = PropertyDecl(false, true, fieldName, loc, null, delegateInit)
        field.isDelegateField = true
        val prop = PropertyDecl(isVal, mods.isPrivate, name.text, loc, tn, null)
        prop.isInternal = mods.isInternal
        prop.isDelegated = true
        prop.delegateInit = delegateInit
        prop.startLoc = startLoc
        prop.endLoc = c.peek(-1).loc
        field.startLoc = startLoc
        field.endLoc = prop.endLoc
        val getBody = MemberCallExpr(loc, MemberExpr(loc, ThisExpr(loc), fieldName, loc, false), "getValue", loc,
            ArrayList<TypeNode>(), ArrayList<Expr>(), false, false)
        prop.getter = accessor("get", name.text, loc, ArrayList<ParamDecl>(), tn, getBody, true, false)
        if (!isVal) {
            val param = ParamDecl("value", loc, tn ?: TypeNode("Any", loc, ArrayList<TypeNode>(), false))
            param.inferred = tn == null
            val ps = ArrayList<ParamDecl>()
            ps.add(param)
            val args = ArrayList<Expr>()
            args.add(NameExpr(loc, "value"))
            val call = MemberCallExpr(loc, MemberExpr(loc, ThisExpr(loc), fieldName, loc, false), "setValue", loc,
                ArrayList<TypeNode>(), args, false, false)
            val stmts = ArrayList<Stmt>()
            stmts.add(ExprStmt(loc, call))
            prop.setter = accessor("set", name.text, loc, ps, null, BlockExpr(loc, stmts, loc), false, false)
        }
        members.add(ClassMember(ClassMemberKind.Property, field, null, null))
        members.add(ClassMember(ClassMemberKind.Property, prop, null, null))
        members.add(ClassMember(ClassMemberKind.Method, null, null, prop.getter))
        val st = prop.setter
        if (st != null) members.add(ClassMember(ClassMemberKind.Method, null, null, st))
        return null
    }

    // Adds a property (and its accessor methods) to `members` itself, and returns null; any other member is returned.
    private fun parseMember(inInterface: Boolean, className: String, members: ArrayList<ClassMember>): ClassMember? {
        val mods = parseDeclMods(c, false)
        if (c.failed()) return null
        if (c.at(Tk.KwObject)) {
            c.fail("nested objects are not supported yet: declare the object at the top level")
            return null
        }
        if (c.at(Tk.KwFun)) {
            if (mods.isConstructor && inInterface) {
                c.fail("a trait cannot have a 'constructor fun'")
                return null
            }
            val savedCtor = parser.ctorClass
            if (mods.isConstructor) parser.ctorClass = className
            val fn = parser.decls.parseFun(mods, inInterface)
            parser.ctorClass = savedCtor
            return if (fn.name.isEmpty()) null else ClassMember(ClassMemberKind.Method, null, null, fn)
        }
        if (c.at(Tk.KwVal) || c.at(Tk.KwVar)) {
            val isVal = c.at(Tk.KwVal)
            val startLoc = if (mods.startLoc.isValid()) mods.startLoc else c.cur().loc
            c.advance()
            val name = c.expect(Tk.Ident, "(property name)")
            var tn: TypeNode? = null
            if (c.at(Tk.Colon)) {
                c.advance()
                tn = parser.types.parseType()
            }
            if (c.at(Tk.Ident) && c.cur().text == "by" && !c.cur().nlBefore)
                return parseDelegatedProperty(isVal, mods, name, tn, inInterface, members, startLoc)
            var initExpr: Expr? = null
            var stored = true
            var literalField = false
            if (mods.isLateinit) {
                if (tn == null) c.fail("'lateinit' property '${name.text}' needs a type")
                else if (c.at(Tk.Assign) && !c.nl()) c.fail("'lateinit' property '${name.text}' cannot have an " +
                    "initializer")
                if (c.failed()) return null
            } else if (c.at(Tk.Assign) && !c.nl()) {
                c.advance()
                initExpr = parser.exprs.parseExpr()
                if (c.at(Tk.Ident) && c.cur().text == "by" && !c.cur().nlBefore) {
                    c.fail("property '${name.text}' cannot have both an initializer and 'by'")
                    return null
                }
            } else if (startsAccessor() || inInterface) {
                stored = false
            } else if (tn == null) {
                c.fail("property '${name.text}' must be initialized")
                return null
            } else {
                literalField = true  // an object literal of a `constructor fun` stores it; the checker rejects it otherwise
            }
            if (inInterface && stored && tn == null) {
                c.fail(name.loc, "the field '${name.text}' of a trait needs a type")
                return null
            }
            if (!stored && tn == null) {
                c.fail(name.loc, "property '${name.text}' needs a type: it is " +
                    (if (startsAccessor()) "computed" else "abstract"))
                return null
            }
            if (inInterface && mods.isInline) {
                c.fail(name.loc, "a trait cannot have an 'inline' property")
                return null
            }
            if (mods.isProtected && !inInterface) {
                c.fail(name.loc, "'protected' is only allowed in a trait")
                return null
            }
            val prop = PropertyDecl(isVal, mods.isPrivate, name.text, name.loc, tn, initExpr)
            prop.isInternal = mods.isInternal
            prop.isProtected = mods.isProtected
            prop.isInline = mods.isInline
            prop.isLateinit = mods.isLateinit
            prop.isLiteralField = literalField
            prop.offset = mods.fieldOffset
            val key = if (inInterface && (mods.isPrivate || mods.isProtected)) "$className\$${name.text}" else name.text
            if (!stored) {
                parseAccessors(prop, key, tn!!)
                if (c.failed()) return null
                if (prop.getter != null && prop.setter == null && !isVal) {
                    c.fail(name.loc, "a computed 'var' needs both 'get()' and 'set(v)'")
                    return null
                }
                if (prop.getter == null && prop.setter != null) {
                    c.fail(name.loc, "'set(v)' needs a 'get()'")
                    return null
                }
            }
            if (inInterface && (stored || prop.getter == null)) {
                // The slots of an abstract property, and of a field the classes that implement the trait store.
                val ps = ArrayList<ParamDecl>()
                ps.add(ParamDecl("value", name.loc, tn!!))
                prop.getter = accessor("get", key, name.loc, ArrayList<ParamDecl>(), tn, null, false, true)
                if (!isVal || stored) prop.setter = accessor("set", key, name.loc, ps, null, null, false, true)
            }
            if (c.failed()) return null
            prop.startLoc = startLoc
            prop.endLoc = c.peek(-1).loc
            members.add(ClassMember(ClassMemberKind.Property, prop, null, null))
            val g = prop.getter
            val st = prop.setter
            if (g != null) members.add(ClassMember(ClassMemberKind.Method, null, null, g))
            if (st != null) members.add(ClassMember(ClassMemberKind.Method, null, null, st))
            return null
        }
        if (c.at(Tk.Ident) && c.cur().text == "init" && c.peek(1).kind == Tk.LBrace) {
            c.advance()
            val blk = parser.stmts.parseBlock()
            return if (c.failed()) null else ClassMember(ClassMemberKind.Init, null, blk, null)
        }
        c.fail("expected a member declaration, found ${c.describe(c.cur())}")
        return null
    }
}
