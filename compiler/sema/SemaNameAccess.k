// Names and members: resolution of simple names, packages, enum entries and
// member reads, with their visibility and initialization rules.

import kit.core.*

class NameChecker(val body: BodyChecker) {
    private val checker: Checker = body.checker
    private val prog: Program = body.checker.prog
    private val tc: TypeContext = body.checker.prog.types
    private val scopes: BodyScopes = body.scopes

    internal fun checkMemberAccess(owner: ClassSym, isPrivate: Boolean, name: String, loc: SourceLoc) {
        if (!isPrivate) {
            val dm = prog.moduleOf(owner.fileId)
            if (dm != prog.moduleOf(loc.fileId) && (owner.decl.name, name) in checker.packageScope.internalMembers) {
                checker.error(loc, "cannot access '$name': it is internal in module '${prog.moduleNames[dm]}'")
            }
            return
        }
        val cc = scopes.curClass()
        if (cc === owner) return
        if (cc != null && owner.genericTemplate != null && cc.genericTemplate === owner.genericTemplate) return
        checker.error(loc, "cannot access '$name': it is private in '${owner.prettyName()}'")
    }

    // Where a property is visible: `private` in its class (or trait), `protected` also in the classes that implement
    // its trait.
    internal fun checkPropAccess(p: PropSym, loc: SourceLoc) {
        if (p.isProtected) {
            val cc = scopes.curClass()
            if (cc != null && cc.seesProtectedOf(p.owner)) return
            checker.error(loc, "cannot access '${p.name}': it is protected in '${p.owner.prettyName()}'")
            return
        }
        checkMemberAccess(p.owner, p.isPrivate, p.name, loc)
    }

    // The same for a method.
    internal fun checkFunAccess(fn: FunSym, loc: SourceLoc) {
        val owner = fn.owner
        if (fn.isProtected && owner != null) {
            val cc = scopes.curClass()
            if (cc != null && cc.seesProtectedOf(owner)) return
            checker.error(loc, "cannot access '${fn.name}': it is protected in '${owner.prettyName()}'")
            return
        }
        checkMemberAccess(owner!!, fn.isPrivate, fn.name, loc)
    }

    internal fun checkInitialized(p: PropSym, loc: SourceLoc) {
        val fn = scopes.fnState().fn
        if (p.isLateinit() || p.isAccessor() || p.fromTrait != null) return  // checked at run time, not stored, or a trait's: set first
        if (fn != null && fn.isCtor && p.owner === fn.owner && p.index >= scopes.fnState().ctorInitialized) {
            checker.error(loc, "property '${p.name}' must be initialized before it is used")
        }
    }

    internal fun checkInitialized(g: GlobalSym, loc: SourceLoc) {
        // Globals are initialized lazily per file: only a later property of
        // the same file is certainly unset here (other files run their own
        // initializer on first use; a cycle is a runtime error).
        if (scopes.fnState().fn == null && g.loc.fileId == loc.fileId &&
            g.index >= scopes.fnState().globalInitialized) {
            checker.error(loc, "property '${g.name}' must be initialized before it is used")
        }
    }

    internal fun checkName(n: NameExpr): SemType {
        val v = scopes.lookupLocal(n.name)
        if (v != null) {
            n.sym = v
            val narrowed = scopes.fnState().facts.find(v)
            return if (narrowed != null) narrowed else v.type
        }
        val cc = if (body.ctors.inConstructorFun()) null else scopes.curClass()  // a `constructor fun` has no `this`
        if (cc != null) {
            val prop = checker.findProp(cc, n.name)
            if (prop != null) {
                scopes.captureThis()
                n.prop = prop
                body.noteInlineRef(n, prop)
                checkPropAccess(prop, n.loc)
                checkInitialized(prop, n.loc)
                return body.ensureType(prop, n.loc)
            }
        }
        val nKey = checker.topKey(n.name, n.loc)
        val g = checker.topLevel.globals[nKey]
        if (g != null) {
            n.global = g
            checker.checkTopAccess(g.loc.fileId, g.isPrivate, g.name, n.loc)
            checkInitialized(g, n.loc)
            return body.ensureType(g, n.loc)
        }
        val cc2 = scopes.curClass()
        val ct = checker.topLevel.classes[nKey]
        val gct = checker.topLevel.genericClasses[nKey]
        if (ct != null && ct.isObject()) {
            checker.checkTopAccess(ct.fileId, ct.isPrivate, ct.name, n.loc)
            n.objectRef = ct
            return ct.type
        }
        if (nKey in checker.topLevel.funs || nKey in checker.topLevel.genericFuns ||
            (cc2 != null && (checker.findMethod(cc2, n.name) != null || n.name in cc2.genericMethods))) {
            checker.error(n.loc, "function '${n.name}' cannot be used as a value (call it with '()')")
        } else if (ct != null) {
            if (ct.isEnum)
                checker.error(n.loc, "enum class '${n.name}' cannot be used as a value (access an entry like " +
                    "'${n.name}.Entry')")
            else if (ct.isInterface)
                checker.error(n.loc, "trait '${n.name}' cannot be used as a value")
            else
                checker.error(n.loc, "class '${n.name}' cannot be used as a value (call its constructor with '()')")
        } else if (gct != null) {
            if (gct.isTrait)
                checker.error(n.loc, "trait '${n.name}' cannot be used as a value")
            else
                checker.error(n.loc, "class '${n.name}' cannot be used as a value (call its constructor with '()')")
        } else {
            checker.error(n.loc, "unresolved reference '${n.name}'")
        }
        return tc.errorT
    }

    internal fun safeResult(t: SemType, loc: SourceLoc): SemType {
        if (t.isError() || t.isUnit()) return t
        if (t.isNothing()) return tc.unitT
        return tc.nullable(t)
    }

    // `a.b` as a dotted chain of plain names, or "".
    internal fun dottedPath(e: Expr): String = when (e) {
        is NameExpr -> e.name
        is MemberExpr -> {
            if (e.safe) "" else {
                val r = dottedPath(e.receiver)
                if (r.isEmpty()) "" else "$r.${e.name}"
            }
        }
        else -> ""
    }

    private fun firstName(e: Expr): String = when (e) {
        is NameExpr -> e.name
        is MemberExpr -> firstName(e.receiver)
        else -> ""
    }

    // Whether `e` names a package (`a.b`): a dotted chain whose first name is
    // not a local, property or top-level declaration (those shadow packages).
    internal fun isPackageRef(e: Expr): Boolean {
        val path = dottedPath(e)
        if (path.isEmpty() || path !in checker.packageScope.packageNames) return false
        val first = firstName(e)
        if (scopes.lookupLocal(first) != null) return false
        val cc = scopes.curClass()
        if (cc != null && (first in cc.propsByName || checker.findMethod(cc, first) != null)) return false
        val k = checker.topKey(first, e.loc)
        return !(k in checker.topLevel.globals || k in checker.topLevel.classes ||
            k in checker.topLevel.funs ||
            k in checker.topLevel.genericClasses || k in checker.topLevel.genericFuns)
    }

    internal fun resolveEnumReceiver(recv: Expr): ClassSym? {
        if (recv is MemberExpr && isPackageRef(recv.receiver)) {
            val qc = checker.topLevel.classes["${dottedPath(recv.receiver)}.${recv.name}"]
            return if (qc != null && qc.isEnum) qc else null
        }
        if (recv !is NameExpr) return null
        if (scopes.lookupLocal(recv.name) != null) return null
        val cc = scopes.curClass()
        if (cc != null && recv.name in cc.propsByName) return null
        val rk = checker.topKey(recv.name, recv.loc)
        if (rk in checker.topLevel.globals) return null
        val c = checker.topLevel.classes[rk]
        if (c != null && c.isEnum) return c
        return null
    }

    // Whether `e` names the object whose initializer is being checked: it is `this` there.
    private fun isOwnObject(e: Expr): Boolean {
        val obj = objectOf(e) ?: return false
        val fn = scopes.fnState().fn
        return fn != null && fn.isCtor && fn.owner === obj
    }

    // An enum's entries are built one at a time, in order: inside its initializer only what is built can be named.
    private fun checkEnumReady(ec: ClassSym, ref: EnumRef, m: MemberExpr) {
        var bad = false
        if (body.enumArgsOf === ec) {
            bad = ref.isEntries() || ref.ordinal >= body.enumArgsOrdinal
        } else {
            val st = scopes.fnState()
            val fn = st.fn
            bad = st.lambda == null && fn != null && fn.isCtor && fn.owner === ec
        }
        if (bad) checker.error(m.nameLoc, "'${ec.name}.${m.name}' is not initialized yet: an enum's initializer can " +
            "only name entries declared before the one being built, in its arguments")
    }

    // `s.` with the name still missing (a syntax error): only the receiver is typed, for tools.
    private fun checkMemberReceiver(recv: Expr) {
        if (isPackageRef(recv)) return
        val ec = resolveEnumReceiver(recv)
        if (ec != null) {
            checker.checkTopAccess(ec.fileId, ec.isPrivate, ec.name, recv.loc)
            recv.type = ec.type
            return
        }
        val cref = body.ctors.resolveClassRef(recv)
        if (cref == null) {
            body.checkExpr(recv, null)
            return
        }
        val cls = cref.cls
        if (cls != null) recv.type = cls.type
    }

    internal fun checkMember(m: MemberExpr): SemType {
        if (m.name.isEmpty()) {
            checkMemberReceiver(m.receiver)
            return tc.errorT
        }
        if (!m.safe && isPackageRef(m.receiver)) {
            val q = NameExpr(m.nameLoc, "${dottedPath(m.receiver)}.${m.name}")
            m.qualified = q
            val qt = body.checkExpr(q, null)
            m.mutates = q.mutates
            return qt
        }
        val ec = resolveEnumReceiver(m.receiver)
        if (ec != null) {
            checker.checkTopAccess(ec.fileId, ec.isPrivate, ec.name, m.receiver.loc)
            m.receiver.type = ec.type
            if (m.safe) {
                checker.error(m.nameLoc, "safe access '?.' cannot be used on enum class '${ec.name}'")
                return tc.errorT
            }
            if (m.name == "entries") {
                m.enumRef = EnumRef(ec, -1, ec.decl.loc)
                checkEnumReady(ec, m.enumRef!!, m)
                return tc.arrayOfKind(ec.type, ArrayKind.Immutable)
            }
            val eg = ec.enumEntriesByName[m.name]
            if (eg != null) {
                m.enumRef = eg
                checkEnumReady(ec, eg, m)
                return ec.type
            }
            checker.error(m.nameLoc, "unresolved enum entry '${m.name}' on '${ec.name}'")
            return tc.errorT
        }
        val rt = body.checkExpr(m.receiver)
        m.mutates = m.receiver.mutates
        if (rt.isError()) return tc.errorT
        if (rt.isNothing()) return tc.nothingT
        if (!m.safe && rt.nullable) {
            body.nullableReceiverError(m.nameLoc, rt)
            return tc.errorT
        }
        val base = tc.nonNull(rt)
        if (!base.isRef() && !rt.nullable) m.safe = false
        var t: SemType? = null
        val c = checker.classOf(base)
        if (m.name == "length" && c != null && c === prog.stringClass) {
            // The byte count lives in the object (the class has no property for it).
            m.builtin = Builtin.StringLength
            t = tc.intT
        } else if (c != null) {
            val prop = checker.findProp(c, m.name)
            if (prop != null) {
                m.prop = prop
                body.noteInlineRef(m, prop)
                checkPropAccess(prop, m.nameLoc)
                val recv = m.receiver
                if (recv is ThisExpr || isOwnObject(recv)) checkInitialized(prop, m.nameLoc)
                t = body.ensureType(prop, m.nameLoc)
            } else if (checker.findMethod(c, m.name) != null) {
                checker.error(m.nameLoc, "'${m.name}' is a method; call it with '()'")
                return tc.errorT
            }
        } else if (base.isKind(SemTypeKind.Char) && m.name == "code") {
            m.builtin = Builtin.CharCode
            t = tc.intT
        } else if (base.isKind(SemTypeKind.String) && m.name == "length") {
            m.builtin = Builtin.StringLength
            t = tc.intT
        } else if (base.isKind(SemTypeKind.Array) && (m.name == "size" || m.name == "lastIndex")) {
            m.builtin = if (m.name == "size") Builtin.ArraySize else Builtin.ArrayLastIndex
            body.allowInlineRef(m.receiver)
            t = tc.intT
        } else if (base.isKind(SemTypeKind.Array) && m.name == "indices") {
            checker.error(m.nameLoc, "'indices' can only be used as a 'for' loop iterable (for now)")
            return tc.errorT
        }
        if (t == null) {
            checker.error(m.nameLoc, "unresolved reference '${m.name}' on ${rt.name()}")
            return tc.errorT
        }
        return if (m.safe) safeResult(t, m.nameLoc) else t
    }
}
