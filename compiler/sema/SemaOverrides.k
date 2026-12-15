internal fun shownName(fn: FunSym): String = if (fn.name == "__equals") "equals" else fn.name

// Override signatures, `operator fun equals`, and method slot and IR names.

class OverrideRules(val checker: Checker) {
    private val prog: Program = checker.prog
    private val tc: TypeContext = checker.prog.types

    internal fun checkSigMatch(subFn: FunSym, baseFn: FunSym, baseName: String) {
        if (subFn.params.size() != baseFn.params.size()) {
            checker.error(subFn.decl!!.loc, "'${subFn.name}' overrides '$baseName.${baseFn.name}' with a different " +
                "parameter count")
            return
        }
        val own = subFn.ownTypeParams
        val theirs = baseFn.ownTypeParams
        if (own.size() != theirs.size()) {
            checker.error(subFn.decl!!.loc, "'${subFn.name}' overrides '$baseName.${baseFn.name}' with a different " +
                "number of type parameters")
            return
        }
        for (i in 0 until own.size()) {
            if (own[i].isError != theirs[i].isError) {
                checker.error(subFn.decl!!.loc, "type parameter '${own[i].name}' of '${subFn.name}' and " +
                    "'${theirs[i].name}' of '$baseName.${baseFn.name}' must both be error parameters or neither")
                return
            }
            val a = own[i].bound
            val b = theirs[i].bound
            val same = if (a == null || b == null) a == null && b == null else sameTypeUnder(a, own, b, theirs)
            if (!same) {
                checker.error(subFn.decl!!.loc,
                    "type parameter '${own[i].name}' of '${subFn.name}' needs the bound of " +
                    "'${theirs[i].name}' in '$baseName.${baseFn.name}'")
            }
        }
        for (i in 0 until subFn.params.size()) {
            val want = baseFn.params[i].type
            if (!sameTypeUnder(subFn.params[i].type, own, want, theirs)) {
                checker.error(subFn.params[i].loc, if (isErasedSet(want)) "'${baseName}.${baseFn.name}' takes the " +
                    "error set of a type argument here, which a concrete error type cannot override yet"
                    else "parameter type mismatch in override '${shownName(subFn)}'")
            }
        }
        checker.errorChecks.checkOverride(subFn, baseFn, baseName, subFn.decl!!.loc, false)
        val sr = subFn.ret
        val br = baseFn.ret
        if (sr == null && br != null) {
            subFn.ret = checker.instantiation.subst(br, theirs, subFn.ownTypeArgs, subFn.decl!!.loc)
        } else if (sr != null && br != null && !sameTypeUnder(sr, own, br, theirs)) {
            checker.error(subFn.decl!!.loc, if (isErasedSet(br)) "'${baseName}.${baseFn.name}' returns the error set " +
                "of a type argument, which a concrete error type cannot override yet"
                else "return type of '${subFn.name}' is ${sr.name()}, expected ${br.name()}")
        }
    }

    // Whether `t` is a set given for an error parameter that could be written as
    // one error's class.
    private fun isErasedSet(t: SemType): Boolean {
        if (t !is ClassType || !t.errorParams.isEmpty()) return false
        val es = t.errors
        return es != null && es.size() == 1
    }

    // How `==` compares non-null references of types `lb` and `rb`; null: by
    // reference, or by content for two Strings.
    fun equalityOf(lb: SemType, rb: SemType): Equality? {
        if (lb.isKind(SemTypeKind.String) && rb.isKind(SemTypeKind.String)) return null
        val lc = checker.classOf(lb)
        if (lc != null && lc.isErrorType()) return null  // errors cannot declare `equals`
        val q = if (lc != null) lc.equality else null
        if (q != null) return Equality(q, lc, !checker.assignable(rb, q.params[0].type))
        // The object may be of a class that declares `equals`.
        val open = lc != null && (lc === prog.anyClass || lc.isInterface || lc.isInheritable())
        return if (open) Equality(null, null, false) else null
    }

    // `c.equality`, and the rules for `operator fun equals`: at most one per
    // hierarchy, taking the declaring type, together with `hashCode()`.
    internal fun resolveEquality(c: ClassSym) {
        var base: FunSym? = null
        val par = c.parent
        if (par != null) base = par.equality
        for (iface in c.interfaces) {
            val q = iface.equality ?: continue
            val b = base
            if (b == null) {
                base = q
            } else if (b.params[0].type !== q.params[0].type) {
                checker.error(c.decl.loc, "'${c.prettyName()}' inherits more than one 'operator fun equals'")
            }
        }
        c.equality = base
        val plain = c.methodsByName["equals"]
        if (plain != null && !plain.synthetic && c !== prog.anyClass) {
            checker.error(plain.decl!!.loc, "declare 'operator fun equals' instead; 'equals(Any)' is generated")
        }
        val own = c.methodsByName["__equals"]
        var equalsCount = 0
        for (m in c.methods) if (m.name == "__equals") equalsCount++
        if (equalsCount > 1) checker.error(c.decl.loc,
            "'${c.prettyName()}' declares more than one 'operator fun equals'")
        if (own == null) {
            // Inherited from an interface: Any's identity hash would not match it.
            val top = prog.anyClass
            if (base != null && top != null && !c.isInterface && !c.isAbstract && !c.isSealed) {
                val h = checker.findByArity(c, "hashCode", 0)
                if (h != null && h.owner === top) {
                    checker.error(c.decl.loc, "'${c.prettyName()}' has 'operator fun equals' and needs 'hashCode()'")
                }
            }
            return
        }
        val d = own.decl!!
        if (c.isEnum) checker.error(d.loc, "enum classes cannot declare 'operator fun equals'")
        if (own.isPrivate) checker.error(d.loc, "'operator fun equals' cannot be private")
        val ret = own.ret
        if (own.params.size() != 1 || ret == null || ret !== tc.boolT) {
            checker.error(d.loc, "'operator fun equals' takes one parameter and must declare ': Boolean'")
            return
        }
        if (base == null && own.params[0].type !== c.type) {
            checker.error(own.params[0].loc, "the parameter of 'operator fun equals' must have type ${c.type.name()}")
            return
        }
        val h = checker.members.declaredByArity(c, "hashCode", 0)
        val hr = if (h != null) h.ret else null
        // An override keeps the inherited hashCode() unless it declares its own.
        if (base == null && (h == null || h.synthetic || !h.params.isEmpty() || h.isPrivate || hr == null ||
            hr !== tc.ulongT)) {
            checker.error(d.loc, "'${c.prettyName()}' declares 'operator fun equals' and needs 'fun hashCode(): ULong'")
        }
        c.equality = own
    }

    internal fun overriddenInParents(c: ClassSym, fn: FunSym): FunSym? {
        var p = c.parent
        while (p != null) {
            val m = declaredSame(p, fn)
            if (m != null) return m
            p = p.parent
        }
        // `override` with other parameter types: if there is only one
        // candidate, report how it differs.
        if (!fn.isOverride) return null
        for (iface in c.allInterfaces) if (declaredSame(iface, fn) != null) return null
        var only: FunSym? = null
        var count = 0
        p = c.parent
        while (p != null) {
            for (m in checker.members.slotMethods(p)) {
                if (m.name != fn.name) continue
                if (only == null) only = m
                if (!sameParams(m, only!!)) count++
            }
            p = p.parent
        }
        return if (count == 0) only else null
    }

    // The interface methods `fn` overrides.
    internal fun overridden(ifaces: ArrayList<ClassSym>, fn: FunSym): ArrayList<FunSym> {
        val out = ArrayList<FunSym>()
        for (iface in ifaces) {
            val m = declaredSame(iface, fn)
            if (m != null) out.add(m)
        }
        if (!out.isEmpty() || !fn.isOverride) return out
        val owner = fn.owner!!
        var p = owner.parent
        while (p != null) {
            if (declaredSame(p, fn) != null) return out
            p = p.parent
        }
        for (iface in ifaces) {
            var count = 0
            for (m in iface.methods) if (m.name == fn.name) count++
            if (count == 1) out.add(iface.methodsByName[fn.name]!!)
        }
        return out
    }

    // Sets the slot and IR names of `c`'s own methods; supertypes are named.
    internal fun nameMethods(c: ClassSym) {
        val def = c.genericDef
        if (def != null && c !== def) {
            checker.inheritance.resolveHierarchyOne(def)
            for (fn in checker.members.declaredMethods(c)) {
                val d = fn.decl!!.sym!!
                fn.slotName = d.slotName
                fn.irName = d.irName
            }
            return
        }
        val all = checker.members.declaredMethods(c)
        for (fn in all) {
            // The method whose slot `fn` takes over: a superclass's, or for an
            // interface a super-interface's. (A class maps interface slots to
            // functions by itself, so their names need not match.)
            var base: FunSym? = null
            var inherited = false
            var p = c.parent
            while (p != null) {
                if (base == null) base = declaredSame(p, fn)
                if (p.methodsByName.containsKey(fn.name) || p.genericMethods.containsKey(fn.name)) inherited = true
                p = p.parent
            }
            for (iface in c.allInterfaces) {
                if (c.isInterface && base == null) base = declaredSame(iface, fn)
                for (m in checker.members.slotMethods(iface)) if (m.name == fn.name && (c.isInterface ||
                    !sameParams(m, fn)))
                    inherited = true
            }
            var own = 0
            for (other in all) if (other.name == fn.name) own++
            val mangled = "${fn.name}\$${checker.members.sigKey(checker.paramTypes(fn), fn.ownTypeParams)}"
            if (base != null && (fn.ownTypeParams.isEmpty() || fn.isGenericVirtual())) {
                fn.slotName = base.slotName
            } else if (own > 1 || inherited) {
                fn.slotName = mangled
                // A new overload gets a new slot, even if the key, which numbers each class's own type parameters,
                // equals that of an inherited one (`Mid<U>.put(U)` under `Box<T>.put(T)`).
                if (c.vtableByName.containsKey(mangled)) fn.slotName = "${mangled}@${c.irBase()}"
            }
            // IR declarations share their source name; references select the
            // declaration by its open signature (structured linking L1).
            // `slotName` remains an internal key until linker-assigned slots (L3).
            fn.irName = "${c.irBase()}::${fn.name}"
        }
    }
}
