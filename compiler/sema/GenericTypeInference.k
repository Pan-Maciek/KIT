// Type-argument inference from type patterns in signatures and expected types.

class GenericTypeInference(val checker: Checker) {
    private val tc: TypeContext = checker.prog.types

    fun typeNodeUsesParams(tn: TypeNode, tpNames: HashSet<String>): Boolean {
        if (tn.isFunc) {
            for (a in tn.args) if (typeNodeUsesParams(a, tpNames)) return true
            return typeNodeUsesParams(tn.retType!!, tpNames)
        }
        if (tn.args.isEmpty() && tpNames.contains(tn.name)) return true
        for (a in tn.args) if (typeNodeUsesParams(a, tpNames)) return true
        return false
    }

    fun typeNodeHasUnresolved(
        tn: TypeNode, tpNames: HashSet<String>, inferred: HashMap<String, SemType>
    ): Boolean {
        if (tn.isFunc) {
            for (a in tn.args) if (typeNodeHasUnresolved(a, tpNames, inferred)) return true
            return typeNodeHasUnresolved(tn.retType!!, tpNames, inferred)
        }
        if (tn.args.isEmpty() && tpNames.contains(tn.name) && !inferred.containsKey(tn.name)) return true
        for (a in tn.args) if (typeNodeHasUnresolved(a, tpNames, inferred)) return true
        return false
    }

    fun resolvePatternHint(
        tn: TypeNode, ownerEnv: HashMap<String, SemType>?, inferred: HashMap<String, SemType>
    ): SemType? {
        val env = HashMap<String, SemType>()
        if (ownerEnv != null) {
            val ks = ownerEnv.keys()
            for (k in ks) {
                val v = ownerEnv[k]
                if (v != null) env[k] = v
            }
        }
        val iks = inferred.keys()
        for (k in iks) {
            val v = inferred[k]
            if (v != null) env[k] = v
        }
        val savedEnv = checker.typeEnv
        val savedSuppress = checker.suppress
        checker.typeEnv = env
        checker.suppress++
        val t = checker.resolveType(tn)
        checker.suppress = savedSuppress
        checker.typeEnv = savedEnv
        return if (t.isError()) null else t
    }

    fun unifyTypePattern(
        pat: TypeNode, actual: SemType?, tpNames: HashSet<String>,
        inferred: HashMap<String, SemType>
    ) {
        if (actual == null || actual.isError() || actual.isNothing()) return
        if (!pat.isFunc && pat.args.isEmpty() && tpNames.contains(pat.name)) {
            if (actual.isKind(SemTypeKind.Null)) return
            val cand = if (pat.nullable) tc.nonNull(actual) else actual
            val prev = inferred[pat.name]
            if (prev == null) {
                inferred[pat.name] = cand
            } else {
                val j = checker.join(prev, cand)
                if (j != null) inferred[pat.name] = j
            }
            return
        }
        val base = tc.nonNull(actual)
        if (pat.isFunc && base is FuncType) {
            val ap = base.params
            if (pat.args.size() == ap.size()) {
                for (i in 0 until ap.size()) {
                    unifyTypePattern(pat.args[i], ap[i], tpNames, inferred)
                }
                unifyTypePattern(pat.retType!!, base.ret, tpNames, inferred)
            }
            return
        }
        val patKind = arrayKindOf(pat.name)
        if (patKind != null && pat.args.size() == 1 && base is ArrayType &&
            (patKind == ArrayKind.ReadOnly || patKind == base.arrayKind)) {
            unifyTypePattern(pat.args[0], base.elem, tpNames, inferred)
            return
        }
        if (base is StructType && !pat.args.isEmpty()) {  // no supertypes: only the struct itself
            tryMatchClassPat(base.cls, pat, tpNames, inferred)
            return
        }
        if (base is ClassType && !pat.args.isEmpty()) {
            val cls = base.cls
            val shape = cls.decl.tuple
            if (shape != null && !shape.named && pat.name.startsWith("__tuple.") &&
                pat.args.size() == cls.typeArgs.size()) {
                for (i in 0 until pat.args.size()) unifyTypePattern(pat.args[i], cls.typeArgs[i], tpNames, inferred)
                return
            }
            if (tryMatchClassPat(cls, pat, tpNames, inferred)) return
            var p = cls.parent
            while (p != null) {
                if (tryMatchClassPat(p, pat, tpNames, inferred)) return
                p = p.parent
            }
            for (iface in cls.allInterfaces) {
                if (tryMatchClassPat(iface, pat, tpNames, inferred)) return
            }
        }
    }

    private fun tryMatchClassPat(
        c: ClassSym, pat: TypeNode, tpNames: HashSet<String>,
        inferred: HashMap<String, SemType>
    ): Boolean {
        val gt = c.genericTemplate
        if (gt != null && gt.name == pat.name && c.typeArgs.size() == pat.args.size()) {
            for (i in 0 until pat.args.size()) {
                unifyTypePattern(pat.args[i], c.typeArgs[i], tpNames, inferred)
            }
            return true
        }
        return false
    }

    fun matchExpectedClassSupertypes(
        tpl: ClassDecl, expCls: ClassSym, tpNames: HashSet<String>,
        inferred: HashMap<String, SemType>, depth: Int
    ) {
        val expTpl = expCls.genericTemplate ?: return
        if (depth > 16) return
        if (expTpl === tpl) {
            for (i in 0 until tpl.typeParams.size()) {
                if (i < expCls.typeArgs.size() && !inferred.containsKey(tpl.typeParams[i].name)) {
                    inferred[tpl.typeParams[i].name] = expCls.typeArgs[i]
                }
            }
            return
        }
        for (st in tpl.supertypes) {
            val stKey = checker.topKey(st.name, st.loc)
            if (stKey == expTpl.name && st.typeArgs.size() == expCls.typeArgs.size()) {
                for (i in 0 until st.typeArgs.size()) {
                    unifyTypePattern(st.typeArgs[i], expCls.typeArgs[i], tpNames, inferred)
                }
                return
            }
            val supTpl = checker.topLevel.genericClasses[stKey]
            if (supTpl != null && st.typeArgs.size() == supTpl.typeParams.size()) {
                val supTps = HashSet<String>()
                for (tp in supTpl.typeParams) supTps.add(tp.name)
                val supInf = HashMap<String, SemType>()
                matchExpectedClassSupertypes(supTpl, expCls, supTps, supInf, depth + 1)
                for (i in 0 until supTpl.typeParams.size()) {
                    val v = supInf[supTpl.typeParams[i].name]
                    if (v != null) unifyTypePattern(st.typeArgs[i], v, tpNames, inferred)
                }
            }
        }
    }
}
