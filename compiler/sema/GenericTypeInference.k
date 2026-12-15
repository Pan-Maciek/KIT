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
            val rn = tn.retType!!
            val en = rn.errors
            if (en != null && typeNodeHasUnresolved(en, tpNames, inferred)) return true
            return typeNodeHasUnresolved(rn, tpNames, inferred)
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

    // Matches the errors `actual` of a function value (null: it cannot fail)
    // against the error set `pat` of a function type in a signature.
    private fun unifyErrorPattern(
        pat: TypeNode, actual: SemType?, tpNames: HashSet<String>, ownerEnv: HashMap<String, SemType>?,
        inferred: HashMap<String, SemType>
    ) {
        val root = checker.prog.errorClass!!
        val set = actual ?: tc.emptyErrorSet(root)
        if (!isErrorType(set)) return
        if (!pat.isErrorSet) {
            unifyTypePattern(pat, set, tpNames, ownerEnv, inferred)
            return
        }
        // `{ E, Timeout }`: the parameter takes what the rest of the set does not.
        val mine = ArrayList<String>()
        val covered = ArrayList<SemType>()
        for (m in pat.args) {
            if (m.args.isEmpty() && tpNames.contains(m.name)) {
                mine.add(m.name)
                val bound = inferred[m.name]
                if (bound != null && isErrorType(bound)) covered.add(bound)
            } else {
                val t = resolvePatternHint(m, ownerEnv, inferred)
                if (t != null && isErrorType(t)) covered.add(t)
            }
        }
        if (mine.isEmpty()) return
        var target = mine[0]
        for (n in mine) if (!inferred.containsKey(n)) {
            target = n
            break
        }
        val members = ArrayList<ClassSym>()
        val params = ArrayList<TypeParamSym>()
        for (c in errorMembers(set)) {
            var taken = false
            for (k in covered) if (errorCovers(k, c)) taken = true
            if (!taken) members.add(c)
        }
        for (p in (set as ClassType).errorParams) {
            var taken = false
            for (k in covered) for (q in (k as ClassType).errorParams) if (q === p) taken = true
            if (!taken) params.add(p)
        }
        val rest = tc.erasedUnion(root, members, params)
        val prev = inferred[target]
        if (prev == null) inferred[target] = rest
        else inferred[target] = checker.join(prev, rest) ?: prev
    }

    fun unifyTypePattern(
        pat: TypeNode, actual: SemType?, tpNames: HashSet<String>, ownerEnv: HashMap<String, SemType>?,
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
                    unifyTypePattern(pat.args[i], ap[i], tpNames, ownerEnv, inferred)
                }
                val rn = pat.retType!!
                unifyTypePattern(rn, base.ret, tpNames, ownerEnv, inferred)
                val en = rn.errors
                if (en != null) unifyErrorPattern(en, base.errors, tpNames, ownerEnv, inferred)
            }
            return
        }
        val patKind = arrayKindOf(pat.name)
        if (patKind != null && pat.args.size() == 1 && base is ArrayType &&
            (patKind == ArrayKind.ReadOnly || patKind == base.arrayKind)) {
            unifyTypePattern(pat.args[0], base.elem, tpNames, ownerEnv, inferred)
            return
        }
        if (base is StructType && !pat.args.isEmpty()) {  // no supertypes: only the struct itself
            tryMatchClassPat(base.cls, pat, tpNames, ownerEnv, inferred)
            return
        }
        if (base is ClassType && !pat.args.isEmpty()) {
            val cls = base.cls
            val shape = cls.decl.tuple
            if (shape != null && !shape.named && pat.name.startsWith("__tuple.") &&
                pat.args.size() == cls.typeArgs.size()) {
                for (i in 0 until pat.args.size()) unifyTypePattern(pat.args[i], cls.typeArgs[i], tpNames, ownerEnv, inferred)
                return
            }
            if (tryMatchClassPat(cls, pat, tpNames, ownerEnv, inferred)) return
            var p = cls.parent
            while (p != null) {
                if (tryMatchClassPat(p, pat, tpNames, ownerEnv, inferred)) return
                p = p.parent
            }
            for (iface in cls.allInterfaces) {
                if (tryMatchClassPat(iface, pat, tpNames, ownerEnv, inferred)) return
            }
        }
    }

    private fun tryMatchClassPat(
        c: ClassSym, pat: TypeNode, tpNames: HashSet<String>, ownerEnv: HashMap<String, SemType>?,
        inferred: HashMap<String, SemType>
    ): Boolean {
        val gt = c.genericTemplate
        if (gt != null && gt.name == pat.name && pat.args.size() <= c.typeArgs.size()) {
            for (i in 0 until pat.args.size()) {
                unifyTypePattern(pat.args[i], c.typeArgs[i], tpNames, ownerEnv, inferred)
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
            if (stKey == expTpl.name && st.typeArgs.size() <= expCls.typeArgs.size()) {
                for (i in 0 until st.typeArgs.size()) {
                    unifyTypePattern(st.typeArgs[i], expCls.typeArgs[i], tpNames, null, inferred)
                }
                return
            }
            val supTpl = checker.topLevel.genericClasses[stKey]
            if (supTpl != null && st.typeArgs.size() <= supTpl.typeParams.size()) {
                val supTps = HashSet<String>()
                for (tp in supTpl.typeParams) supTps.add(tp.name)
                val supInf = HashMap<String, SemType>()
                matchExpectedClassSupertypes(supTpl, expCls, supTps, supInf, depth + 1)
                for (i in 0 until st.typeArgs.size()) {
                    val v = supInf[supTpl.typeParams[i].name]
                    if (v != null) unifyTypePattern(st.typeArgs[i], v, tpNames, null, inferred)
                }
            }
        }
    }
}
