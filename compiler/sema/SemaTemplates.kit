// String templates, and the string form of a value (also for `println`).

import kit.collection.*
import kit.core.*

class TemplateChecker(val body: BodyChecker) {
    private val checker: Checker = body.checker
    private val prog: Program = body.checker.prog
    private val tc: TypeContext = body.checker.prog.types

    internal fun checkTemplate(e: TemplateExpr): SemType {
        val strings = ArrayList<Expr>()
        var bad = false
        var nothing = false
        for (p in e.parts) {
            body.checkExpr(p)
            if (p.mutates) e.mutates = true
            val s = templateString(p, "used in a string template")
            if (s == null) {
                bad = true
                continue
            }
            if (s.type.isNothing()) nothing = true
            strings.add(s)
        }
        if (bad || strings.isEmpty()) return tc.errorT
        val concat = if (nothing) addChain(strings) else joinStrings(strings)
        e.concat = concat
        return concat.type
    }

    // `a + b + c ...`, left to right.
    private fun addChain(parts: ArrayList<Expr>): Expr {
        var concat = parts[0]
        for (i in 1..<parts.size()) {
            val s = parts[i]
            val add = BinaryExpr(s.loc, BinaryOp.Add, concat, s)
            add.type = if (concat.type.isNothing() || s.type.isNothing()) tc.nothingT else tc.stringT
            add.mutates = concat.mutates || s.mutates
            concat = add
        }
        return concat
    }

    // The String parts joined with as few allocations as std offers: neighbouring literals are one literal, then
    // `concatStrings(a, b, c[, d])` joins up to four parts in one allocation (`a + b` is already one).
    private fun joinStrings(parts: ArrayList<Expr>): Expr {
        val merged = ArrayList<Expr>()
        for (p in parts) {
            val last = if (merged.isEmpty()) null else merged[merged.size() - 1]
            if (p is StringLitExpr && last is StringLitExpr) {
                val lit = StringLitExpr(last.loc, last.value + p.value)
                lit.type = tc.stringT
                merged[merged.size() - 1] = lit
            } else {
                merged.add(p)
            }
        }
        if (merged.size() <= 2) return addChain(merged)
        var acc: Expr? = null
        var at = 0
        while (at < merged.size()) {
            val first = acc
            val room = if (first == null) 4 else 3
            val take = if (merged.size() - at < room) merged.size() - at else room
            val group = ArrayList<Expr>()
            if (first != null) group.add(first)
            for (k in 0..<take) group.add(merged[at + k])
            at += take
            acc = if (group.size() == 1) group[0] else if (group.size() == 2) addChain(group) else concatCall(group)
        }
        return acc!!
    }

    // `concatStrings3(a, b, c)` or `concatStrings4(a, b, c, d)` from std.
    private fun concatCall(parts: ArrayList<Expr>): Expr {
        var fn: FunSym? = null
        val name = "concatStrings" + stringOf(parts.size())
        val set = checker.topLevel.overloads["kit.core." + name] ?: checker.topLevel.overloads[name]
        if (set != null) {
            for (f in set) if (prog.isStdlib(f.fileId) && f.params.size() == parts.size()) fn = f
        }
        if (fn == null) return addChain(parts)
        val args = ArrayList<Expr>()
        var mutates = false
        for (p in parts) {
            args.add(p)
            if (p.mutates) mutates = true
        }
        val call = CallExpr(parts[0].loc, "concatStrings", ArrayList<TypeNode>(), args)
        call.target = CallDirect(fn, false)
        call.type = tc.stringT
        call.mutates = mutates
        return call
    }

    // The checked template part `p` as a String expression ("null" if null),
    // or null (after reporting) if its type has no string form.
    internal fun templateString(p: Expr, use: String): Expr? {
        val t = p.type
        if (t.isError()) return null
        if (t.isNothing()) return p
        if (t.isKind(SemTypeKind.Null)) return orNullText(p)
        val base = tc.nonNull(t)
        if (base.isKind(SemTypeKind.String)) return if (t.nullable) orNullText(p) else p
        if (t.isPrimitiveKind()) return conversionCall(p)  // std has `stringOf(Int?)` too
        // Arrays and function values have `Any`'s.
        val c = checker.classOf(base) ?: if (base is ArrayType || base is FuncType) prog.anyClass else null
        if (c != null) {
            val fn = checker.findByArity(c, "toString", 0)
            if (fn != null) return toStringCall(p, c, fn)
        }
        checker.error(startOf(p), "a value of type ${t.name()} cannot be $use: it has no " +
            "'toString()' method")
        return null
    }

    private fun orNullText(p: Expr): Expr {
        val text = StringLitExpr(p.loc, "null")
        text.type = tc.stringT
        val or = ElvisExpr(p.loc, p, text)
        or.type = tc.stringT
        or.mutates = p.mutates
        return or
    }

    // `stringOf(p)`: std overloads it for every primitive type.
    private fun conversionCall(p: Expr): Expr? {
        var fn: FunSym? = null
        val set = checker.topLevel.overloads["kit.core.stringOf"] ?: checker.topLevel.overloads["stringOf"]
        if (set != null) {
            for (f in set) if (prog.isStdlib(f.fileId) && f.params[0].type === p.type) fn = f
        }
        if (fn == null) {
            checker.error(startOf(p), "string templates need 'stringOf(${p.type.name()})' from std")
            return null
        }
        val args = ArrayList<Expr>()
        args.add(p)
        val call = CallExpr(p.loc, "stringOf", ArrayList<TypeNode>(), args)
        call.target = CallDirect(fn, false)
        call.type = tc.stringT
        call.mutates = p.mutates
        return call
    }

    private fun toStringCall(p: Expr, c: ClassSym, fn: FunSym): Expr? {
        body.names.checkFunAccess(fn, p.loc)
        val ret = body.ensureReturnType(fn, p.loc)
        if (ret.isError()) return null
        if (!fn.params.isEmpty() || !ret.isKind(SemTypeKind.String) || ret.nullable) {
            checker.error(startOf(p), "'toString' of ${c.prettyName()} must take no parameters and return String")
            return null
        }
        val nullable = p.type.nullable
        val call = MemberCallExpr(p.loc, p, "toString", p.loc, ArrayList<TypeNode>(), ArrayList<Expr>(), false,
            nullable)
        call.fn = fn
        call.dispatchOwner = c
        return safeString(call, nullable, true)
    }

    // A synthesized String member access, with "null" for a null receiver.
    private fun safeString(access: Expr, safe: Boolean, mutates: Boolean): Expr {
        access.mutates = mutates
        if (!safe) {
            access.type = tc.stringT
            return access
        }
        access.type = tc.nullable(tc.stringT)
        return orNullText(access)
    }
}
