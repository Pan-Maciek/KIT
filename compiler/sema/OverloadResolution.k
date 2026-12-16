// Candidate matching and specificity. Argument checking stays in BodyChecker.

import kit.collection.*
import kit.core.*

class OverloadResolution(val checker: Checker) {
    private val tc: TypeContext = checker.prog.types

    // Whether a parameter of type `pattern` accepts `actual`; `own` are the
    // type parameters being inferred, with their bindings in `bind`.
    private fun accepts(
        pattern: SemType, actual: SemType, own: ArrayList<TypeParamSym>,
        bind: HashMap<TypeParamSym, SemType>, top: Boolean
    ): Boolean {
        if (actual.isError() || actual.isNothing()) return true
        if (top && (checker.boxes(actual, pattern) || checker.adapts(actual, pattern))) return true
        if (pattern is ParamType) {
            var mine = false
            for (tp in own) if (tp === pattern.tp) mine = true
            if (mine) {
                if (actual.isKind(SemTypeKind.Null)) return true
                val a = if (pattern.nullable) tc.nonNull(actual) else actual
                if (!a.hasValue()) return false
                val prior = bind[pattern.tp]
                if (prior != null) return a === prior || (top && checker.assignable(a, prior))
                bind[pattern.tp] = a
                val bound = pattern.tp.bound
                return bound == null || accepts(bound, a, own, bind, true)
            }
        }
        if (!mentions(pattern, own)) return if (top) checker.assignable(actual, pattern) else actual === pattern
        if (actual.nullable && !pattern.nullable) return false
        val a = tc.nonNull(actual)
        if (pattern is ArrayType) {
            if (a !is ArrayType) return false
            val view = top && pattern.arrayKind == ArrayKind.ReadOnly
            return (view || a.arrayKind == pattern.arrayKind) && accepts(pattern.elem, a.elem, own, bind, false)
        }
        if (pattern is FuncType) {
            if (a !is FuncType || a.params.size() != pattern.params.size()) return false
            val pe = pattern.errors
            val ae = a.errors
            if (pe == null) {
                if (ae != null && !(top && isEmptyErrorSet(ae))) return false
            } else if (ae == null) {
                if (!top) return false  // else: adapted
            } else if (!mentionsErrors(pe, own) && !checker.assignable(ae, pe)) {
                return false
            }
            for (i in 0 until a.params.size())
                if (!accepts(pattern.params[i], a.params[i], own, bind, false)) return false
            return accepts(pattern.ret, a.ret, own, bind, false)
        }
        if (pattern is StructType) {
            // A generic struct matches an instance of itself, argument by argument.
            val ac = (a as? StructType)?.cls ?: return false
            val def = pattern.cls.genericDef
            if (def == null || ac.genericDef !== def) return false
            for (i in 0 until ac.typeArgs.size())
                if (!accepts(pattern.cls.typeArgs[i], ac.typeArgs[i], own, bind, false)) return false
            return true
        }
        if (pattern is ClassType) {
            // An error set that mentions an error parameter takes any error set.
            if (mentionsErrors(pattern, own)) return isErrorType(a)
            val ac = checker.classOf(a) ?: return false
            val supers = checker.superClasses(ac)
            for (s in supers) {
                val sd = s.genericDef
                if (sd == null || sd !== pattern.cls.genericDef) continue
                for (i in 0 until s.typeArgs.size())
                    if (!accepts(pattern.cls.typeArgs[i], s.typeArgs[i], own, bind, false)) return false
                return true
            }
        }
        return false
    }

    private fun mentionsErrors(t: SemType, own: ArrayList<TypeParamSym>): Boolean {
        if (t !is ClassType) return false
        for (p in t.errorParams) for (tp in own) if (tp === p) return true
        return false
    }

    fun mentions(t: SemType, own: ArrayList<TypeParamSym>): Boolean {
        if (own.isEmpty()) return false
        if (t is ParamType) {
            for (tp in own) if (tp === t.tp) return true
        } else if (t is ArrayType) {
            return mentions(t.elem, own)
        } else if (t is ClassType) {
            if (mentionsErrors(t, own)) return true
            for (a in t.cls.typeArgs) if (mentions(a, own)) return true
        } else if (t is StructType) {
            for (a in t.cls.typeArgs) if (mentions(a, own)) return true
        } else if (t is FuncType) {
            for (p in t.params) if (mentions(p, own)) return true
            val e = t.errors
            if (e != null && mentionsErrors(e, own)) return true
            return mentions(t.ret, own)
        }
        return false
    }

    fun applicable(o: Overload, args: ArrayList<Expr>, done: ArrayList<Boolean>): Boolean {
        val own = o.fn.ownTypeParams
        val bind = HashMap<TypeParamSym, SemType>()
        for (i in 0 until args.size()) {
            val a = args[i]
            if (done[i]) {
                if (!accepts(o.params[i], a.type, own, bind, true)) return false
            } else {
                // A lambda not checked yet.
                val p = tc.nonNull(o.params[i])
                if (p is FuncType) {
                    val lam = a as LambdaExpr
                    if (lam.hasArrow && lam.params.size() != p.params.size()) return false
                } else if (!p.isParam() && !p.isKind(SemTypeKind.Any)) {
                    return false
                }
            }
        }
        return true
    }

    // Whether `b` accepts everything `a`'s parameters are declared to take.
    fun fits(a: Overload, b: Overload): Boolean {
        val bind = HashMap<TypeParamSym, SemType>()
        for (i in 0 until a.params.size())
            if (!accepts(b.params[i], a.params[i], b.fn.ownTypeParams, bind, true)) return false
        return true
    }

    fun signatureText(o: Overload): String {
        val sb = StringBuilder()
        sb.append(o.fn.name)
        sb.append("(")
        for (i in 0 until o.params.size()) {
            if (i > 0) sb.append(", ")
            sb.append(o.params[i].name())
        }
        sb.append(")")
        return sb.toString()
    }

    fun signatureList(os: ArrayList<Overload>): String {
        val sb = StringBuilder()
        for (i in 0 until os.size()) {
            if (i > 0) sb.append(", ")
            sb.append(signatureText(os[i]))
        }
        return sb.toString()
    }
}
