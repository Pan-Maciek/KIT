// Annotations and modifiers in front of a declaration.

import kit.core.*

class DeclMods {
    var isPrivate: Boolean = false
    // `protected`: visible in the declaring trait and in the classes that implement it.
    var isProtected: Boolean = false
    // `internal`: visible only inside the declaring module.
    var isInternal: Boolean = false
    var isExternal: Boolean = false
    var isEnum: Boolean = false
    var isSealed: Boolean = false
    var isOverride: Boolean = false
    var isFinal: Boolean = false
    var isOperator: Boolean = false
    var isLateinit: Boolean = false
    // `private inline val`: a class's array stored in the object itself (docs/design/inline-fields.md).
    var isInline: Boolean = false
    var bindingKind: BindingKind = BindingKind.Native
    var bindingName: String = ""
    // `@StructLayout(LayoutKind.X)`: "", "Sequential" or "Explicit".
    var layout: String = ""
    // `@Test`: a function `kit test` runs.
    var isTest: Boolean = false
    // `constructor fun` (`constructor` is a soft keyword: a modifier only in front of `fun`).
    var isConstructor: Boolean = false
    // `@FieldOffset(n)` on a struct's body field; -1 if absent.
    var fieldOffset: Int = -1
    // The first annotation or modifier.
    var startLoc: SourceLoc = noSpan()
}

private fun isSupportedMod(s: String): Boolean =
    s == "private" || s == "protected" || s == "internal" || s == "open" || s == "abstract" || s == "sealed" ||
    s == "enum" || s == "override" || s == "final" || s == "external" || s == "lateinit" || s == "operator" || s == "inline" ||
    s == "constructor"

private fun isUnsupportedMod(s: String): Boolean = when (s) {
    "data", "inner", "public",
    "const", "annotation", "value", "infix",
    "suspend", "tailrec", "companion", "vararg", "noinline", "crossinline",
    "expect", "actual" -> true
    else -> false
}

private fun nextStartsDecl(c: ParserCursor, ahead: Int): Boolean {
    val t = c.peek(ahead)
    val k = t.kind
    // `constructor` is a modifier only in front of `fun`.
    if (k == Tk.Ident && t.text == "constructor") return c.peek(ahead + 1).kind == Tk.KwFun
    if (k == Tk.KwClass || k == Tk.KwInterface || k == Tk.KwFun ||
        k == Tk.KwVal || k == Tk.KwVar || k == Tk.KwObject) return true
    if (k == Tk.Ident && (t.text == "type" || t.text == "struct" || t.text == "trait") &&
        c.peek(ahead + 1).kind == Tk.Ident)
        return true
    if (startsErrorDecl(c, ahead)) return true
    return k == Tk.Ident && isSupportedMod(t.text)
}

// Whether the tokens from `ahead` on are `error object`, `error class` or `error set Name`.
internal fun startsErrorDecl(c: ParserCursor, ahead: Int): Boolean {
    val t = c.peek(ahead)
    if (t.kind != Tk.Ident || t.text != "error") return false
    val next = c.peek(ahead + 1)
    if (next.kind == Tk.KwObject || next.kind == Tk.KwClass) return true
    return next.kind == Tk.Ident && next.text == "set" && c.peek(ahead + 2).kind == Tk.Ident
}

internal fun parseDeclMods(c: ParserCursor, allowExternal: Boolean): DeclMods {
    val mods = DeclMods()
    while (c.at(Tk.At) && !c.failed()) {
        if (!mods.startLoc.isValid()) mods.startLoc = c.cur().loc
        c.advance()
        val name = c.expect(Tk.Ident, "annotation name after '@'")
        if (c.failed()) return mods
        if (name.text == "Test") {
            if (!allowExternal) c.fail("'@Test' is only allowed on top-level functions")
            else if (mods.isTest) c.fail("duplicate '@Test' annotation")
            mods.isTest = true
            continue
        }
        if (name.text == "FieldOffset") {
            if (allowExternal) c.fail(name.loc, "'@FieldOffset' is only allowed on a struct field")
            c.expect(Tk.LParen, "after '@FieldOffset'")
            if (c.failed()) return mods
            if (!c.at(Tk.IntLit)) {
                c.fail("expected an integer literal in '@FieldOffset(n)'")
                return mods
            }
            val tok = c.cur()
            if (tok.intValue in 0L..4095L && !tok.longSuffix && !tok.unsignedSuffix)
                mods.fieldOffset = tok.intValue.toInt()
            else c.fail("'@FieldOffset' must be an Int from 0 to 4095")
            c.advance()
            c.expect(Tk.RParen, "to close '@FieldOffset(...)'")
            continue
        }
        if (name.text == "StructLayout") {
            c.expect(Tk.LParen, "after '@StructLayout'")
            if (c.failed()) return mods
            c.pushNl(true)
            val kind = c.expect(Tk.Ident, "('LayoutKind')")
            c.expect(Tk.Dot, "after 'LayoutKind'")
            val value = c.expect(Tk.Ident, "('Sequential' or 'Explicit')")
            if (!c.failed() && (kind.text != "LayoutKind" || (value.text != "Sequential" && value.text != "Explicit")))
                c.fail(kind.loc, "expected 'LayoutKind.Sequential' or 'LayoutKind.Explicit'")
            if (!c.failed()) mods.layout = value.text
            c.expect(Tk.RParen, "to close '@StructLayout(...)'")
            c.popNl()
            continue
        }
        if (!mods.bindingName.isEmpty()) {
            c.fail("duplicate or conflicting extern binding annotations")
            return mods
        }
        if (name.text == "C") mods.bindingKind = BindingKind.C
        else if (name.text == "Intrinsic") mods.bindingKind = BindingKind.Intrinsic
        else if (name.text != "Native") {
            c.fail("annotation '@${name.text}' is not supported yet")
            return mods
        }
        c.expect(Tk.LParen, "after '@${name.text}'")
        if (c.failed()) return mods
        c.pushNl(true)
        if (!c.at(Tk.StringLit)) {
            c.popNl()
            c.fail("""expected a string literal in '@${name.text}("...")'""")
            return mods
        }
        mods.bindingName = c.cur().strValue
        if (mods.bindingName.isEmpty()) c.fail("empty @${name.text} binding name")
        c.advance()
        c.expect(Tk.RParen, "to close '@${name.text}(...)'")
        c.popNl()
    }
    while (!c.failed()) {
        if (c.at(Tk.Ident) && isSupportedMod(c.cur().text) && nextStartsDecl(c, 1)) {
            val m = c.cur().text
            if (!mods.startLoc.isValid()) mods.startLoc = c.cur().loc
            if (m == "private") {
                if (mods.isPrivate) c.fail("duplicate 'private' modifier")
                else if (mods.isInternal) c.fail("'private' and 'internal' cannot be combined")
                else if (mods.isProtected) c.fail("'private' and 'protected' cannot be combined")
                mods.isPrivate = true
            } else if (m == "protected") {
                if (allowExternal) c.fail("'protected' is only allowed on members of a trait or class")
                else if (mods.isProtected) c.fail("duplicate 'protected' modifier")
                else if (mods.isPrivate || mods.isInternal) c.fail("'protected' cannot be combined with 'private' or " +
                    "'internal'")
                mods.isProtected = true
            } else if (m == "internal") {
                if (mods.isInternal) c.fail("duplicate 'internal' modifier")
                else if (mods.isPrivate) c.fail("'private' and 'internal' cannot be combined")
                else if (mods.isProtected) c.fail("'protected' cannot be combined with 'private' or 'internal'")
                mods.isInternal = true
            } else if (m == "open") {
                c.fail("'open' is not supported: classes are always final and methods cannot be overridden; " +
                    "use a 'trait'")
            } else if (m == "abstract") {
                c.fail("'abstract' is not supported: declare abstract members in a 'trait' instead")
            } else if (m == "sealed") {
                if (!allowExternal) c.fail("nested sealed types are not supported yet")
                if (mods.isSealed) c.fail("duplicate 'sealed' modifier")
                mods.isSealed = true
            } else if (m == "enum") {
                if (!allowExternal) c.fail("nested enum classes are not supported yet")
                if (mods.isEnum) c.fail("duplicate 'enum' modifier")
                mods.isEnum = true
            } else if (m == "override") {
                if (mods.isOverride) c.fail("duplicate 'override' modifier")
                mods.isOverride = true
            } else if (m == "final") {
                if (mods.isFinal) c.fail("duplicate 'final' modifier")
                mods.isFinal = true
            } else if (m == "operator") {
                if (mods.isOperator) c.fail("duplicate 'operator' modifier")
                val nk = c.peek(1).kind
                if (nk == Tk.KwClass || nk == Tk.KwInterface || nk == Tk.KwVal || nk == Tk.KwVar) {
                    c.fail("'operator' is only allowed on member functions")
                }
                mods.isOperator = true
            } else if (m == "lateinit") {
                if (mods.isLateinit) c.fail("duplicate 'lateinit' modifier")
                mods.isLateinit = true
            } else if (m == "inline") {
                if (mods.isInline) c.fail("duplicate 'inline' modifier")
                mods.isInline = true
            } else if (m == "external") {
                if (!allowExternal) c.fail("'external' is only allowed on top-level functions")
                if (mods.isExternal) c.fail("duplicate 'external' modifier")
                mods.isExternal = true
            } else if (m == "constructor") {
                if (allowExternal) c.fail("'constructor fun' is only allowed in a class or struct")
                if (mods.isConstructor) c.fail("duplicate 'constructor' modifier")
                mods.isConstructor = true
            }
            c.advance()
            continue
        }
        if (c.at(Tk.Ident) && isUnsupportedMod(c.cur().text)) {
            val nk = c.peek(1).kind
            if (nk == Tk.KwClass || nk == Tk.KwFun || nk == Tk.KwVal || nk == Tk.KwVar ||
                nk == Tk.KwInterface || nk == Tk.KwObject || nk == Tk.Ident) {
                c.fail("the '${c.cur().text}' modifier is not supported yet")
                return mods
            }
        }
        break
    }
    if (mods.fieldOffset >= 0 && !c.failed() && !(c.at(Tk.KwVal) || c.at(Tk.KwVar)))
        c.fail("'@FieldOffset' is only allowed on a struct field")
    if (mods.isTest && (mods.isExternal || !c.at(Tk.KwFun)))
        c.fail("'@Test' is only allowed on top-level functions with a body")
    // `allowExternal` marks the top level.
    if (mods.isLateinit && (allowExternal || !c.at(Tk.KwVar)))
        c.fail("'lateinit' is only allowed on 'var' properties in a class body")
    if (mods.isInline && (allowExternal || !c.at(Tk.KwVal)))
        c.fail("'inline' is only allowed on 'private val' properties in a class body")
    else if (mods.isInline && !mods.isPrivate)
        c.fail("an 'inline' property must be 'private'")
    return mods
}
