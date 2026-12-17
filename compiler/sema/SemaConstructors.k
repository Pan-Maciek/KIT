// `constructor fun`s and object literals (docs/design/object-construction.md): how `Foo(...)`, `Foo.of(...)` and
// `Box<Int>.of(...)` find the constructor function they call, and how `Person { name = n, age }` is checked.

// What a call's receiver names: a class (an instance for a generic one with its arguments written), or a generic class
// whose arguments are still to be found (`Box.of(1)`); `bad` after an error was reported.

import kit.collection.*
import kit.core.*

type ClassRef = (cls: ClassSym?, tpl: ClassDecl?, bad: Boolean)

class ConstructorChecker(val body: BodyChecker) {
    private val checker: Checker = body.checker
    private val prog: Program = body.checker.prog
    private val tc: TypeContext = body.checker.prog.types
    private val scopes: BodyScopes = body.scopes

    // Whether the code being checked is in a `constructor fun` (which has no `this` and no members in scope).
    internal fun inConstructorFun(): Boolean {
        val fn = scopes.fnState().fn
        return fn != null && fn.isConstructorFun
    }

    // --- Calls ---

    // The class (or generic class) an expression in front of `.name(...)` names, or null if it is a value.
    internal fun resolveClassRef(recv: Expr): ClassRef? {
        if (recv is TypeRefExpr) {
            val t = checker.resolveType(recv.typeNode)
            if (t.isError()) return (null, null, true)
            val c = checker.classOf(tc.nonNull(t))
            if (c == null || recv.typeNode.nullable || t is ParamType) {
                checker.error(recv.loc, "'${t.name()}' has no constructor functions")
                return (null, null, true)
            }
            if (c.isInterface || c.isEnum || c.isObject()) {
                checker.error(recv.loc, "'${t.name()}' has no constructor functions")
                return (null, null, true)
            }
            return (c, null, false)
        }
        if (recv is NameExpr) {
            if (scopes.peekLocal(recv.name) != null) return null
            val cc = scopes.curClass()
            if (cc != null && !inConstructorFun() && checker.findProp(cc, recv.name) != null) return null
            return classNamed(checker.topKey(recv.name, recv.loc), recv.loc)
        }
        if (recv is MemberExpr && !recv.safe && body.names.isPackageRef(recv.receiver)) {
            return classNamed("${body.names.dottedPath(recv.receiver)}.${recv.name}", recv.loc)
        }
        return null
    }

    private fun classNamed(key: String, loc: SourceLoc): ClassRef? {
        if (key in checker.topLevel.globals) return null
        val c = checker.topLevel.classes[key]
        if (c != null) {
            if (c.isInterface || c.isEnum || c.isObject()) return null
            checker.checkTopAccess(c.fileId, c.isPrivate, c.name, loc)
            return (c, null, false)
        }
        val g = checker.topLevel.genericClasses[key]
        if (g != null && !g.isTrait) {
            checker.checkTopAccess(g.loc.fileId, g.isPrivate, g.name, loc)
            return (null, g, false)
        }
        return null
    }

    private fun noConstructorError(c: ClassSym, name: String, loc: SourceLoc) {
        if (name == "new") {
            checker.error(loc, "class '${c.prettyName()}' has no 'new' constructor; use one of its named constructors")
        } else if (checker.findMethod(c, name) != null) {
            checker.error(loc, "method '$name' on '${c.prettyName()}' requires a receiver")
        } else {
            checker.error(loc, "'${c.prettyName()}' has no constructor function '$name'")
        }
    }

    // The overload of constructor function `name` that a call with `args` refers to (on the instance, if generic), or
    // null after an error was reported. When `argsChecked` is false the caller still checks the arguments.
    private fun chooseCtorFun(
        ref: ClassRef, name: String, typeArgs: ArrayList<TypeNode>, args: ArrayList<Expr>, loc: SourceLoc,
        expected: SemType?
    ): ChosenOverload? {
        val tpl = ref.tpl
        if (tpl != null) return chooseGenericCtorFun(tpl, name, typeArgs, args, loc, expected)
        val c = ref.cls!!
        if (!typeArgs.isEmpty()) {
            for (a in args) body.checkExpr(a)
            checker.error(loc, "'$name' does not take type arguments")
            return null
        }
        return chooseIn(c, name, args, loc)
    }

    private fun chooseIn(c: ClassSym, name: String, args: ArrayList<Expr>, loc: SourceLoc): ChosenOverload? {
        val set = c.ctorFunsByName[name]
        if (set == null || set.isEmpty()) {
            for (a in args) body.checkExpr(a)
            noConstructorError(c, name, loc)
            return null
        }
        if (set.size() == 1) return (set[0], false)  // its access is checked by the caller
        val ms = ArrayList<Overload>()
        for (f in set) ms.add(Overload(f, checker.paramTypes(f), c))
        return body.genericCall.chooseOverload(body, name, loc, ArrayList<TypeNode>(), args, ms, null)
    }

    private fun chooseGenericCtorFun(
        tpl: ClassDecl, name: String, typeArgs: ArrayList<TypeNode>, args: ArrayList<Expr>, loc: SourceLoc,
        expected: SemType?
    ): ChosenOverload? {
        val def = tpl.sym!!
        val defs = def.ctorFunsByName[name]
        if (defs == null || defs.isEmpty()) {
            for (a in args) body.checkExpr(a)
            noConstructorError(def, name, loc)
            return null
        }
        var pick: FunSym? = null
        var count = 0
        for (f in defs) if (f.params.size() == args.size()) {
            pick = f
            count++
        }
        val pnodes = ArrayList<TypeNode>()
        if (count == 1) {
            for (p in pick!!.decl!!.params) pnodes.add(p.typeNode)
        } else {
            pick = null
            if (typeArgs.size() < requiredTypeArgs(tpl.typeParams)) {
                for (a in args) body.checkExpr(a)
                if (count == 0) checker.error(loc, "no overload of '$name' takes these arguments")
                else checker.error(loc, "'$name' is overloaded: write the type arguments of '${tpl.name}', as in " +
                    "'${tpl.name}<...>.$name(...)'")
                return null
            }
        }
        val tr = body.genericCall.resolveOrInferTypeArgs(body, name, loc, tpl.typeParams, pnodes, null, tpl, typeArgs,
            args, expected, null, null)
        val targs = tr.args ?: return null
        val inst = checker.instantiateClass(tpl, targs, loc) ?: return null
        if (pick == null) return chooseIn(inst, name, args, loc)
        val set = inst.ctorFunsByName[name]
        if (set != null) for (f in set) if (f.decl === pick.decl) return (f, tr.argsChecked)
        for (a in args) if (!tr.argsChecked) body.checkExpr(a)
        checker.error(loc, "no overload of '$name' takes these arguments")
        return null
    }

    // The type of a call of `fn`, with its arguments checked here or by `chooseOverload`.
    private fun finishCall(loc: SourceLoc, args: ArrayList<Expr>, fn: FunSym, argsChecked: Boolean): SemType {
        val res = if (argsChecked) body.calls.checkCheckedArgs(loc, args, fn.params, fn.name, tc.unitT)
                  else body.calls.checkArgsList(loc, args, fn.params, fn.name, tc.unitT)
        val ret = body.ensureReturnType(fn, loc)
        if (res.isError() || res.isNothing()) return res
        return ret
    }

    // `Foo(...)` of a class that has `constructor fun`s and no primary constructor: it calls `new`.
    internal fun checkNewCall(c: CallExpr, ref: ClassRef, expected: SemType?): SemType {
        val r = chooseCtorFun(ref, "new", c.typeArgs, c.args, c.loc, expected) ?: return tc.errorT
        body.names.checkFunAccess(r.fn, c.loc)
        c.target = CallDirect(r.fn, false)
        val t = finishCall(c.loc, c.args, r.fn, r.argsChecked)
        for (a in c.args) if (a.mutates) c.mutates = true
        return t
    }

    // `Foo.of(...)`, `Box<Int>.of(...)`, `pkg.Foo.of(...)`: a call of a constructor function on its type.
    internal fun checkStaticCall(m: MemberCallExpr, ref: ClassRef, expected: SemType?): SemType {
        m.isStaticCall = true
        m.dispatchOwner = null
        if (ref.bad) {
            for (a in m.args) body.checkExpr(a)
            return tc.errorT
        }
        if (m.safe) {
            for (a in m.args) body.checkExpr(a)
            checker.error(m.nameLoc, "a safe call '?.' cannot be made on a type")
            return tc.errorT
        }
        val r = chooseCtorFun(ref, m.name, m.typeArgs, m.args, m.nameLoc, expected) ?: return tc.errorT
        val fn = r.fn
        body.names.checkFunAccess(fn, m.nameLoc)
        m.fn = fn
        m.receiver.type = fn.owner!!.type
        val t = finishCall(m.nameLoc, m.args, fn, r.argsChecked)
        for (a in m.args) if (a.mutates) m.mutates = true
        return t
    }

    // --- Object literals ---

    internal fun checkObjectLit(e: ObjectLitExpr, expected: SemType?): SemType {
        val fn = scopes.fnState().fn
        val own = if (fn != null && fn.isConstructorFun) fn.owner else null
        if (own == null) {
            checkFieldValues(e)
            checker.error(e.loc, "an object literal '${e.typeName} { ... }' can only be written in a 'constructor fun' " +
                "of '${e.typeName}'")
            return tc.errorT
        }
        var c: ClassSym = own
        val tpl = own.genericTemplate
        if (!e.typeArgs.isEmpty()) {
            if (tpl == null) {
                checkFieldValues(e)
                checker.error(e.loc, "'${e.typeName}' does not take type arguments")
                return tc.errorT
            }
            if (e.typeArgs.size() > tpl.typeParams.size() || e.typeArgs.size() < requiredTypeArgs(tpl.typeParams)) {
                checkFieldValues(e)
                checker.error(e.loc, typeArgCountError("class", tpl.name, tpl.typeParams.size(), e.typeArgs.size()))
                return tc.errorT
            }
            val targs = ArrayList<SemType>()
            if (!checker.typeRes.resolveTypeArgs(tpl.typeParams, e.typeArgs, targs)) {
                checkFieldValues(e)
                return tc.errorT
            }
            val inst = checker.instantiateClass(tpl, targs, e.loc)
            if (inst == null) {
                checkFieldValues(e)
                return tc.errorT
            }
            c = inst
        } else if (tpl != null && expected != null) {
            val ec = checker.classOf(tc.nonNull(expected))
            if (ec != null && ec.genericTemplate === tpl) c = ec
        }
        e.cls = c
        val def = c.genericDef ?: c
        body.checkDefaults(def)
        val seen = HashSet<String>()
        var bad = false
        for (fi in e.fields) {
            val prop = c.propsByName[fi.name]
            if (prop == null || prop.isAccessor() || prop.getter != null) {
                if (fi.value != null) checkFieldValue(fi, null)
                if (prop == null) checker.error(fi.nameLoc, "'${c.prettyName()}' has no field '${fi.name}'")
                else checker.error(fi.nameLoc, "'${fi.name}' is computed, not a field: an object literal sets stored " +
                    "fields only")
                bad = true
                continue
            }
            if (!seen.add(fi.name)) {
                checkFieldValue(fi, null)
                checker.error(fi.nameLoc, "the field '${fi.name}' is set more than once in the object literal")
                bad = true
                continue
            }
            fi.prop = prop
            val pt = body.ensureType(prop, fi.nameLoc)
            if (prop.isInline()) {
                if (!checkInlineValue(e, fi, prop, pt)) bad = true
                continue
            }
            if (!checkFieldValue(fi, pt)) bad = true
            val v = fi.expr
            if (v != null && v.mutates) e.mutates = true
        }
        for (p in c.props) {
            if (p.fromTrait != null || p.isAccessor() || p.isLateinit() || p.name in seen) continue
            val d = p.decl
            if (d == null || d.isLiteralField) {
                checker.error(e.loc, "the object literal does not set the field '${p.name}' of '${c.prettyName()}'")
                bad = true
            }
        }
        collectDefaults(e, c, seen)
        e.type = c.type
        return if (bad) tc.errorT else c.type
    }

    // The fields the literal leaves out that have an initializer: the traits' (those they extend first), then the
    // class's own, in the order written.
    private fun collectDefaults(e: ObjectLitExpr, c: ClassSym, seen: HashSet<String>) {
        var ti = c.allInterfaces.size() - 1
        while (ti >= 0) {
            val t = c.allInterfaces[ti]
            ti--
            if (c.isDelegated(t)) continue
            for (p in c.props) {
                if (p.fromTrait !== t || p.name in seen) continue
                val d = p.decl ?: continue
                val init = d.init ?: continue
                e.defaultProps.add(p)
                e.defaultInits.add(init)
            }
        }
        for (m in c.decl.members) {
            if (m.kind != ClassMemberKind.Property) continue
            val pd = m.prop!!
            var prop: PropSym? = null
            for (p in c.props) if (p.decl === pd && p.fromTrait == null) prop = p
            val p = prop ?: continue
            if (p.name in seen || p.isInline() || p.isAccessor()) continue
            val init = pd.init ?: continue
            e.defaultProps.add(p)
            e.defaultInits.add(init)
        }
    }

    // Checks a field's value after an error so that its own errors are reported too.
    private fun checkFieldValues(e: ObjectLitExpr) {
        for (fi in e.fields) checkFieldValue(fi, null)
    }

    // The value of `name = value` (or the shorthand), converted to the field type `pt`; false after an error.
    private fun checkFieldValue(fi: FieldInit, pt: SemType?): Boolean {
        var v = fi.value
        if (v == null) {
            if (scopes.peekLocal(fi.name) == null) {
                checker.error(fi.nameLoc, "the shorthand '{ ${fi.name} }' needs a local variable or parameter named " +
                    "'${fi.name}'")
                return false
            }
            v = NameExpr(fi.nameLoc, fi.name)
        }
        fi.expr = v
        val t = body.checkExpr(v, pt)
        if (pt == null) return false
        if (t.isUnit()) {
            checker.error(startOf(v), "a Unit value cannot be stored in the field '${fi.name}'")
            return false
        }
        if (t.isError()) return false
        return body.require(v, pt)
    }

    // The value of a `private inline val` field: `Array<T>(n)`, `Array<T>(n) { i -> ... }`,
    // `ImmutableArray.copyOf(src, from, len)` or `ImmutableArray.copyConcat(a, b)`.
    private fun checkInlineValue(e: ObjectLitExpr, fi: FieldInit, prop: PropSym, pt: SemType): Boolean {
        val v = fi.value
        if (v == null) {
            checker.error(fi.nameLoc, "the 'inline' field '${fi.name}' needs a value such as 'Array<T>(n)'")
            return false
        }
        fi.expr = v
        if (e.inlineField != null) {
            checker.error(fi.nameLoc, "a class can have only one 'inline' property")
            body.checkExpr(v)
            return false
        }
        val at = pt as? ArrayType
        if (at == null) {
            body.checkExpr(v)
            return false
        }
        e.inlineField = fi
        if (v is MemberCallExpr && (v.name == "copyOf" || v.name == "copyConcat")) return checkCopyForm(e, v, at)
        val t = body.checkExpr(v, pt)
        if (t.isError()) return false
        if (v !is CallExpr ||
            (v.builtinKind() != Builtin.NewArray && v.builtinKind() != Builtin.ArrayInit) ||
            (v.callee != "Array" && v.callee != "ImmutableArray")) {
            checker.error(startOf(v), "the value of an 'inline' field must be 'Array<T>(n)', 'Array<T>(n) { i -> ... }'," +
                " 'ImmutableArray<T>.copyOf(src, from, len)' or 'ImmutableArray<T>.copyConcat(a, b)'")
            return false
        }
        if (!body.require(v, pt)) return false
        e.inlineKind = if (v.builtinKind() == Builtin.ArrayInit) InlineInit.SizedInit else InlineInit.Sized
        e.inlineArgs.add(v.args[0])
        if (e.inlineKind == InlineInit.SizedInit) e.inlineArgs.add(v.args[1])
        if (v.mutates) e.mutates = true
        return true
    }

    private fun checkCopyForm(e: ObjectLitExpr, v: MemberCallExpr, at: ArrayType): Boolean {
        val r = v.receiver
        var written: ArrayList<TypeNode>? = null
        if (r is NameExpr && r.name == "ImmutableArray" && scopes.peekLocal(r.name) == null) written = v.typeArgs
        else if (r is TypeRefExpr && r.typeNode.name == "ImmutableArray" && !r.typeNode.nullable) written = r.typeNode.args
        if (written == null || (r is TypeRefExpr && !v.typeArgs.isEmpty())) {
            for (a in v.args) body.checkExpr(a)
            checker.error(v.nameLoc, "'${v.name}' is only available as 'ImmutableArray<T>.${v.name}(...)'")
            return false
        }
        v.isStaticCall = true
        v.type = at
        r.type = at
        var ok = true
        if (at.arrayKind != ArrayKind.Immutable) {
            checker.error(v.nameLoc, "'${v.name}' makes an ImmutableArray, but the field has type ${at.name()}")
            ok = false
        }
        if (written.size() > 1) {
            checker.error(v.nameLoc, "'ImmutableArray' takes one type argument")
            ok = false
        } else if (written.size() == 1) {
            val w = checker.resolveType(written[0])
            if (!w.isError() && w !== at.elem) {
                checker.error(written[0].loc, "the field holds ${at.elem.name()}, not ${w.name()}")
                ok = false
            }
        }
        val isCopy = v.name == "copyOf"
        val want = if (isCopy) 3 else 2
        if (v.args.size() != want) {
            for (a in v.args) body.checkExpr(a)
            checker.error(v.nameLoc, "'${v.name}' expects $want arguments, got ${v.args.size()}")
            return false
        }
        for (i in 0 until want) {
            val a = v.args[i]
            val isSource = !isCopy || i == 0
            if (isSource) {
                if (!checkSource(a, at.elem)) ok = false
            } else {
                val t = body.checkExpr(a, tc.intT)
                if (t.isError() || !body.require(a, tc.intT)) ok = false
            }
            if (a.mutates) e.mutates = true
            e.inlineArgs.add(a)
        }
        e.inlineKind = if (isCopy) InlineInit.CopyOf else InlineInit.CopyConcat
        return ok
    }

    // An array to copy from: any array of the element type, or the private inline array of another object.
    private fun checkSource(a: Expr, elem: SemType): Boolean {
        val t = body.checkExpr(a)
        if (a is MemberExpr) {
            val p = a.prop
            if (p != null && p.isInline()) body.allowInlineRef(a)
        }
        if (t.isError()) return false
        val want = tc.arrayOfKind(elem, ArrayKind.ReadOnly)
        if (!checker.assignable(t, want)) {
            checker.error(startOf(a), "type mismatch: expected ${want.name()}, found ${t.name()}")
            return false
        }
        return true
    }
}
