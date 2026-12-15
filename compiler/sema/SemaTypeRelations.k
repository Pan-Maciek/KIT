// Relations between types: subtyping, boxing, joins, and the smart-cast facts
// that depend on them.

class TypeRelations(val checker: Checker) {
    private val prog: Program = checker.prog
    private val tc: TypeContext = checker.prog.types

    private fun isSubtypeClass(sub: ClassSym, sup: ClassSym): Boolean {
        if (sub === sup) return true
        var p = sub.parent
        while (p != null) {
            if (p === sup) return true
            p = p.parent
        }
        if (sup.isInterface) {
            for (iface in sub.allInterfaces) {
                if (iface === sup) return true
            }
        }
        return false
    }

    // Whether a struct converts to `t`, by boxing.
    fun isBoxType(t: SemType): Boolean {
        val b = tc.nonNull(t)
        if (b.isKind(SemTypeKind.Any)) return true
        return b is ClassType && b.cls === prog.valueTypeClass
    }

    // Whether a value of `from` converts to `to` by boxing it: a struct to `Any`
    // or `ValueType`, a primitive to `Any`; `P?` and `Int?` to the nullable ones.
    fun boxes(from: SemType, to: SemType): Boolean {
        if (from.nullable && !to.nullable) return false
        if (from.kind == SemTypeKind.Struct) return isBoxType(to)
        return from.isPrimitiveKind() && tc.nonNull(to).isKind(SemTypeKind.Any)
    }

    fun assignable(from: SemType, to: SemType): Boolean {
        if (from === to || from.isError() || from.isNothing() || to.isError()) return true
        if (from.isKind(SemTypeKind.Null)) return to.nullable
        if (from.nullable && !to.nullable) return false
        val fb = tc.nonNull(from)
        val tb = tc.nonNull(to)
        if (fb === tb) return true
        if (tb.isKind(SemTypeKind.Any)) return from.isRef()
        if (fb is ClassType && tb is ClassType) {
            // Sets of errors widen by inclusion; a set is under `Error` only.
            if (tb.errors != null) return errorsWithin(fb, tb)
            if (fb.errors != null) return tb.cls.isErrorRoot
            return isSubtypeClass(fb.cls, tb.cls)
        }
        // A fallible function value may be seen with a larger error set.
        if (fb is FuncType && tb is FuncType) {
            val fe = fb.errors
            val te = tb.errors
            return fe != null && te != null && fb.ret === tb.ret && fb.params == tb.params && errorsWithin(fe, te)
        }
        if (fb is ArrayType && tb is ArrayType) {
            return tb.arrayKind == ArrayKind.ReadOnly && fb.elem === tb.elem
        }
        if (fb is ParamType && !tb.isParam()) {
            val bound = fb.tp.bound
            if (bound != null) return assignable(bound, tb)
        }
        return false
    }

    // Whether a value of `from`, not assignable to `to`, converts to it by code
    // the lowering adds: a function to one that differs only in whether it
    // returns on the error channel (never at run time, one of them having no
    // errors).
    fun adapts(from: SemType, to: SemType): Boolean {
        if (from.nullable && !to.nullable) return false
        val fb = tc.nonNull(from)
        val tb = tc.nonNull(to)
        if (fb is FuncType && tb is FuncType) {
            if (fb.ret !== tb.ret || !(fb.params == tb.params)) return false
            val fe = fb.errors
            val te = tb.errors
            if (fe == null) return te != null
            return te == null && isEmptyErrorSet(fe)
        }
        return false
    }

    fun join(aIn: SemType, bIn: SemType): SemType? {
        var a = aIn
        var b = bIn
        if (a.isError() || b.isError()) return tc.errorT
        if (a.isNothing()) return b
        if (b.isNothing()) return a
        if (a === b) return a
        if (a.isKind(SemTypeKind.Null)) {
            val tmp = a
            a = b
            b = tmp
        }
        if (b.isKind(SemTypeKind.Null)) {
            if (a.isParam()) {
                return tc.nullable(a)
            }
            return if (a.isRef() || a.isPrimitiveKind() || a.kind == SemTypeKind.Struct) tc.nullable(a) else null
        }
        if (a.isParam() && tc.nonNull(a) === tc.nonNull(b)) {
            return if (a.nullable) a else b
        }
        if ((a.isPrimitiveKind() || a.kind == SemTypeKind.Struct) && tc.nonNull(a) === tc.nonNull(b)) {
            return tc.nullable(a)  // `Int` and `Int?`, `P` and `P?`
        }
        if (a.isRef() && b.isRef()) {
            val nul = a.nullable || b.nullable
            val ab = tc.nonNull(a)
            val bb = tc.nonNull(b)
            if (ab === bb) return if (nul) tc.nullable(ab) else ab
            if ((ab.isKind(SemTypeKind.Any) && b.isRef()) || (bb.isKind(SemTypeKind.Any) && a.isRef())) {
                return if (nul) tc.nullable(tc.anyT) else tc.anyT
            }
            if (ab is ArrayType && bb is ArrayType && ab.elem === bb.elem) {
                val view = tc.arrayOfKind(ab.elem, ArrayKind.ReadOnly)
                return if (nul) tc.nullable(view) else view
            }
            if (ab is ClassType && bb is ClassType) {
                if (ab.cls.isErrorType() && bb.cls.isErrorType()) {  // the union of the two sets
                    val members = errorMembers(ab)
                    members.addAll(errorMembers(bb))
                    val params = ArrayList<TypeParamSym>()
                    params.addAll(ab.errorParams)
                    params.addAll(bb.errorParams)
                    val u = if (ab.errors != null || bb.errors != null)
                        tc.erasedUnion(prog.errorClass!!, members, params)
                    else tc.errorUnion(prog.errorClass!!, members, params)
                    return if (nul) tc.nullable(u) else u
                }
                val ca = ab.cls
                val cb = bb.cls
                if (isSubtypeClass(ca, cb)) return if (nul) tc.nullable(bb) else bb
                if (isSubtypeClass(cb, ca)) return if (nul) tc.nullable(ab) else ab
                val ancestors = HashSet<ClassSym>()
                var p: ClassSym? = ca
                while (p != null && p !== prog.anyClass) {
                    ancestors.add(p)
                    p = p.parent
                }
                var q: ClassSym? = cb
                while (q != null) {
                    if (ancestors.contains(q)) {
                        val qt = q.type
                        return if (nul) tc.nullable(qt) else qt
                    }
                    q = q.parent
                }
                var commonIface: ClassSym? = null
                for (ia in ca.allInterfaces) {
                    if (ia !== prog.anyClass && isSubtypeClass(cb, ia)) {
                        val ci = commonIface
                        if (ci == null || isSubtypeClass(ia, ci)) commonIface = ia
                    }
                }
                val ci = commonIface
                if (ci != null) {
                    val cit = ci.type
                    return if (nul) tc.nullable(cit) else cit
                }
            }
        }
        return null
    }

    fun narrowFact(f: Facts, v: VarSym, narrowed: SemType) {
        if (v.boxed || narrowed.isError() || narrowed.isNothing()) return
        val curT = f.find(v) ?: v.type
        if (isErrorType(curT) && isErrorType(narrowed) && !narrowed.nullable) {
            // What both sets have: `is IoError` on `{ NotFound, Timeout }` leaves `NotFound`.
            val members = errorMembers(narrowed)
            var both = narrowed
            val cur = tc.nonNull(curT) as ClassType
            if (!cur.errorParams.isEmpty()) {
                // What a parameter stands for is not known: the test says what it is.
                if (members.size() == 1 && members[0].isErrorRoot) both = cur
            } else if (cur.errors != null || !cur.cls.isErrorRoot) {
                val kept = ArrayList<ClassSym>()
                for (m in errorMembers(curT)) if (errorCovers(narrowed, m)) kept.add(m)
                if (members.size() == 1 && members[0].isErrorRoot) both = tc.nonNull(curT)
                else if (kept.isEmpty()) return
                else both = tc.errorSet(prog.errorClass!!, kept)
            }
            if (both !== curT) f.set(v, both)
            return
        }
        if (narrowed !== curT && (assignable(narrowed, curT) || (!narrowed.nullable && boxes(narrowed, curT))))
            f.set(v, narrowed)
    }

    fun narrowNonNull(f: Facts, v: VarSym) {
        if (v.boxed) return
        val curT = f.find(v) ?: v.type
        if (curT.nullable && !curT.isKind(SemTypeKind.Null)) f.set(v, tc.nonNull(curT))
    }

    fun intersectFacts(a: Facts, b: Facts): Facts {
        val out = Facts()
        for (i in 0 until a.entries.size()) {
            val ea = a.entries[i]
            val tb = b.find(ea.v)
            if (tb != null) {
                val j = join(ea.t, tb)
                if (j != null && j !== ea.v.type) out.set(ea.v, j)
            }
        }
        return out
    }
}
