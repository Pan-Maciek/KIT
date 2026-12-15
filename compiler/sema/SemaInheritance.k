// Supertypes, interface order, vtables, and what a class has to implement.

class Inheritance(val checker: Checker, private val instances: InstanceTable) {
    private val prog: Program = checker.prog

    internal fun resolveSupertypesFor(c: ClassSym) {
        if (c.supertypesResolved) return
        val saved = checker.suppress
        checker.suppress = if (c.isInstance()) 1 else 0
        resolveSupertypesInner(c)
        checker.suppress = saved
    }

    private fun resolveSupertypesInner(c: ClassSym) {
        c.supertypesResolved = true
        if (c.decl.isError) {
            c.parent = prog.errorClass
            c.superArgs = ArrayList<Expr>()
        }
        val savedEnv = checker.typeEnv
        checker.typeEnv = c.typeEnv
        val seenIfaces = HashSet<ClassSym>()
        for (st in c.decl.supertypes) {
            var sup: ClassSym? = null
            val stKey = checker.topKey(st.name, st.loc)
            val gtpl = checker.topLevel.genericClasses[stKey]
            if (gtpl != null) {
                checker.checkTopAccess(gtpl.loc.file, gtpl.isPrivate, gtpl.name, st.loc)
                if (st.typeArgs.size() != gtpl.typeParams.size()) {
                    checker.error(st.loc, typeArgCountError(if (gtpl.isInterface) "interface" else "class", gtpl.name,
                        gtpl.typeParams.size(), st.typeArgs.size()))
                    continue
                }
                val targs = ArrayList<SemType>()
                var ok = true
                for (ta in st.typeArgs) {
                    val at = checker.resolveType(ta)
                    if (!checker.checkTypeArgValid(at, ta.loc)) {
                        ok = false
                        break
                    }
                    targs.add(at)
                }
                if (!ok) continue
                sup = checker.instantiateClass(gtpl, targs, st.loc)
            } else {
                val found = checker.topLevel.classes[stKey]
                if (found != null) {
                    if (!st.typeArgs.isEmpty()) {
                        checker.error(st.loc, "type '${st.name}' does not take type arguments")
                        continue
                    }
                    checker.checkTopAccess(found.fileId, found.isPrivate, found.name, st.loc)
                    sup = found
                } else {
                    checker.error(st.loc, "unresolved supertype '${st.name}'")
                    continue
                }
            }
            if (sup == null) continue
            if (sup.isErrorType()) {
                checker.error(st.loc, "cannot inherit from error type '${sup.prettyName()}'; declare an 'error object' " +
                    "or an 'error class'")
                continue
            }
            if (sup === c) {
                checker.error(st.loc, "type '${c.prettyName()}' cannot inherit from itself")
                continue
            }
            if (sup.isInterface) {
                if (st.hasCtorCall) checker.error(st.loc, "interface '${sup.prettyName()}' does not have a constructor")
                if (seenIfaces.contains(sup)) {
                    checker.error(st.loc,
                        "type '${c.prettyName()}' lists interface '${sup.prettyName()}' more than once")
                    continue
                }
                seenIfaces.add(sup)
                c.interfaces.add(sup)
                if (sup.isSealed) addSealedSub(sup, c)
            } else {
                if (c.isInterface) {
                    checker.error(st.loc, "interface '${c.prettyName()}' cannot extend class '${sup.prettyName()}'")
                    continue
                }
                if (c.isEnum) {
                    checker.error(st.loc, "enum class '${c.prettyName()}' cannot extend class '${sup.prettyName()}'")
                    continue
                }
                if (c.parent != null) {
                    checker.error(st.loc, "class '${c.prettyName()}' cannot inherit from multiple classes")
                    continue
                }
                if (!sup.isInheritable()) {
                    checker.error(st.loc, "cannot inherit from final class '${sup.prettyName()}'")
                    continue
                }
                if (!st.hasCtorCall) checker.error(st.loc,
                    "superclass '${sup.prettyName()}' must be initialized with " +
                    "'()'")
                c.parent = sup
                c.superArgs = st.ctorArgs
                if (sup.isSealed) addSealedSub(sup, c)
            }
        }
        checker.typeEnv = savedEnv
    }

    private fun hasIfaceCycle(cur: ClassSym, target: ClassSym, seen: HashSet<ClassSym>): Boolean {
        if (cur === target) return true
        if (seen.contains(cur)) return false
        seen.add(cur)
        for (si in cur.interfaces) {
            if (hasIfaceCycle(si, target, seen)) return true
        }
        return false
    }

    internal fun resolveHierarchyOne(c: ClassSym) {
        if (c.hierarchyResolved) return
        val saved = checker.suppress
        checker.suppress = if (c.isInstance()) 1 else 0
        resolveHierarchyInner(c)
        checker.suppress = saved
    }

    private fun resolveHierarchyInner(c: ClassSym) {
        c.hierarchyResolved = true
        resolveSupertypesFor(c)
        val top = prog.anyClass
        if (top != null && !c.isInterface && !c.isStruct() && c !== top && c.parent == null) c.parent = top
        if (c.parent != null && c.parent === prog.valueTypeClass && !prog.isStdlib(c.fileId)) {
            checker.error(c.decl.loc, "only structs derive from 'ValueType'")
            c.parent = top
        }

        val par0 = c.parent
        if (par0 != null) {
            val seen = HashSet<ClassSym>()
            seen.add(c)
            var p: ClassSym? = par0
            while (p != null) {
                if (seen.contains(p)) {
                    checker.error(c.decl.loc, "inheritance cycle involving class '${c.prettyName()}'")
                    c.parent = null
                    c.superArgs = null
                    break
                }
                seen.add(p)
                p = p.parent
            }
        }
        if (c.isInterface) {
            var idx = 0
            while (idx < c.interfaces.size()) {
                val seen = HashSet<ClassSym>()
                if (hasIfaceCycle(c.interfaces[idx], c, seen)) {
                    checker.error(c.decl.loc, "inheritance cycle involving interface '${c.prettyName()}'")
                    c.interfaces.removeAt(idx)
                } else {
                    idx++
                }
            }
        }

        val par = c.parent
        if (par != null) resolveHierarchyOne(par)
        for (iface in c.interfaces) resolveHierarchyOne(iface)

        val seenAll = HashSet<ClassSym>()
        if (par != null) {
            for (iface in par.allInterfaces) {
                if (seenAll.add(iface)) {
                    c.allInterfaces.add(iface)
                }
            }
        }
        for (iface in c.interfaces) {
            if (seenAll.add(iface)) {
                c.allInterfaces.add(iface)
            }
            for (si in iface.allInterfaces) {
                if (seenAll.add(si)) {
                    c.allInterfaces.add(si)
                }
            }
        }

        orderInterfaces(c.allInterfaces)

        if (par != null) {
            for (p in c.props) {
                val inh = checker.findProp(par, p.name)
                if (inh != null) checker.error(p.loc, "property '${p.name}' hides property of superclass " +
                    "'${inh.owner.prettyName()}'")
            }
            for (vs in par.vtable) {
                val copy = VSlotSym(vs.name, vs.decl, vs.impl)
                c.vtable.add(copy)
                c.vtableByName[copy.name] = copy
            }
        }

        checker.overrides.nameMethods(c)

        for (fn in checker.members.declaredMethods(c)) {
            val md = fn.decl!!
            if (c.isInterface) {
                if (fn.isPrivate) checker.error(md.loc, "private methods in interfaces are not supported yet")
                if (fn.isFinal) checker.error(md.loc, "'final' is not allowed on interface methods")
                var superIm: FunSym? = null
                for (found in checker.overrides.overridden(c.allInterfaces, fn)) {
                    superIm = found
                    checker.overrides.checkSigMatch(fn, found, found.owner!!.prettyName())
                }
                if (superIm != null && !fn.isOverride) {
                    checker.error(md.loc, "'${fn.name}' hides member of super-interface and needs 'override'")
                }
                val any = prog.anyClass
                if (superIm == null && fn.isOverride && (any == null || !any.methodsByName.containsKey(fn.name))) {
                    checker.error(md.loc, "'${fn.name}' overrides nothing")
                }
                if (superIm == null) {
                    val slot = VSlotSym(fn.slotName, fn, fn)
                    c.vtable.add(slot)
                    c.vtableByName[fn.slotName] = slot
                }
                continue
            }

            if (fn.isAbstract && !c.isAbstract && !c.isSealed) {
                checker.error(md.loc, "abstract method '${fn.name}' cannot be declared in non-abstract class " +
                    "'${c.prettyName()}'")
            }
            if (fn.isOpen && !c.isInheritable()) {
                checker.error(md.loc, "'open' method '${fn.name}' has no effect in final class '${c.prettyName()}'")
            }
            if (fn.isPrivate && (fn.isOpen || fn.isAbstract || fn.isOverride)) {
                checker.error(md.loc, "method '${fn.name}' cannot be both 'private' and virtual/overriding")
            }
            if (fn.isFinal && !fn.isOverride) {
                checker.error(md.loc, "'final' is only allowed on 'override' methods")
            }

            var parentM = checker.overrides.overriddenInParents(c, fn)
            // A struct's parent is ValueType: `hashCode` and `toString` override Any's.
            val top = prog.anyClass
            if (c.isStruct() && top != null && (fn.name == "hashCode" || fn.name == "toString"))
                parentM = declaredSame(top, fn)
            val ifaceMs = checker.overrides.overridden(c.allInterfaces, fn)
            var overridesSomething = false
            if (parentM != null) {
                overridesSomething = true
                if (!parentM.isVirtual() || parentM.isFinal) {
                    checker.error(md.loc,
                        "cannot override final method '${parentM.owner!!.prettyName()}.${shownName(fn)}'")
                } else {
                    if (!fn.isOverride) checker.error(md.loc, "'${shownName(fn)}' needs 'override'")
                    checker.overrides.checkSigMatch(fn, parentM, parentM.owner!!.prettyName())
                }
            }
            for (im in ifaceMs) {
                overridesSomething = true
                if (!fn.isOverride) checker.error(md.loc,
                    "'${fn.name}' implements interface method and needs 'override'")
                checker.overrides.checkSigMatch(fn, im, im.owner!!.prettyName())
            }
            if (fn.isOverride && !overridesSomething) {
                var finalGeneric = false
                var p = c.parent
                while (p != null) {
                    if (p.genericMethods.containsKey(fn.name)) finalGeneric = true
                    p = p.parent
                }
                checker.error(md.loc,
                    if (finalGeneric) "cannot override final method '${fn.name}', or its type parameters " +
                    "or parameters differ" else "'${fn.name}' overrides nothing")
            }
            if (c.isStruct()) continue  // no virtual calls
            if (fn.isOverride && !fn.isFinal && c.isInheritable()) fn.isOpen = true

            val existing = c.vtableByName[fn.slotName]
            if (existing != null) {
                existing.impl = fn
            } else if (fn.isVirtual()) {
                val slot = VSlotSym(fn.slotName, fn, fn)
                c.vtable.add(slot)
                c.vtableByName[fn.slotName] = slot
            }
        }

        checker.overrides.resolveEquality(c)
        checkInheritedDefaults(c)

        if (!c.isInterface && !c.isAbstract && !c.isSealed) {
            // An instance may lack its own generic methods (declareSupertypeGenerics); its definition is checked.
            for (vs in c.vtable) {
                if (c.isInstance() && !vs.decl.ownTypeParams.isEmpty()) continue
                if (vs.impl.isAbstract) {
                    checker.error(c.decl.loc,
                        "class '${c.prettyName()}' does not implement abstract method '${vs.decl.name}'")
                }
            }
            for (iface in c.allInterfaces) {
                for (ivs in iface.vtable) {
                    if (c.isInstance() && !ivs.decl.ownTypeParams.isEmpty()) continue
                    val imp = findImplementation(c, ivs.decl)
                    if (imp == null || imp.isAbstract) {
                        checker.error(c.decl.loc, "class '${c.prettyName()}' does not implement " +
                            "'${iface.prettyName()}.${ivs.decl.name}'")
                    } else if (imp !== ivs.decl && imp.owner !== c) {  // inherited: not checked as an override
                        checker.errorChecks.checkOverride(imp, ivs.decl, iface.prettyName(), c.decl.loc)
                    }
                }
            }
        }
    }

    // Declares the virtual generic methods of the instances that declared
    // classes derive from. Only those need slots for them: a call on another
    // instance goes by its definition's. Declaring them for every instance
    // would not end (`map` on `List<T>` returns a `List<R>`, which has a `map`).
    private fun declareSupertypeGenerics() {
        val found = ArrayList<ClassSym>()
        val seen = HashSet<ClassSym>()
        for (c in prog.classes) findInstanceSupertypes(c, found, seen)
        for (s in found) {
            val savedEnv = checker.typeEnv
            val savedSuppress = checker.suppress
            checker.typeEnv = s.typeEnv
            checker.suppress = 1
            for (m in s.decl.members) {
                if (m.kind != ClassMemberKind.Method) continue
                val md = m.method!!
                if (!md.typeParams.isEmpty() && (s.isInterface || md.isOpen || md.isAbstract || md.isOverride))
                    s.virtualGenerics.add(checker.instantiation.declareGenericSig(md, s))
            }
            checker.typeEnv = savedEnv
            checker.suppress = savedSuppress
        }
    }

    private fun findInstanceSupertypes(c: ClassSym, found: ArrayList<ClassSym>, seen: HashSet<ClassSym>) {
        resolveSupertypesFor(c)
        val supers = ArrayList<ClassSym>()
        val par = c.parent
        if (par != null) supers.add(par)
        supers.addAll(c.interfaces)
        for (s in supers) {
            if (!seen.add(s)) continue
            if (s.isInstance()) found.add(s)
            findInstanceSupertypes(s, found, seen)
        }
    }

    internal fun resolveHierarchy() {
        checker.instantiation.deferHierarchy(true)
        var i = 0
        while (i < prog.classes.size()) {
            resolveSupertypesFor(prog.classes[i])
            i++
        }
        declareSupertypeGenerics()
        checker.instantiation.deferHierarchy(false)
        i = 0
        while (i < prog.classes.size()) {
            resolveHierarchyOne(prog.classes[i])
            i++
        }
        i = 0
        while (i < instances.classes.size()) {
            resolveSupertypesFor(instances.classes[i])
            resolveHierarchyOne(instances.classes[i])
            i++
        }
    }

    internal fun verifyInferredOverrideReturns() {
        for (c in prog.classes) {
            if (c.isInterface) continue
            for (vs in c.vtable) {
                val dr = vs.decl.ret
                val ir = vs.impl.ret
                if (vs.decl !== vs.impl && dr != null && ir != null && !dr.isError() && !ir.isError() &&
                    !sameTypeUnder(ir, vs.impl.ownTypeParams, dr, vs.decl.ownTypeParams)) {
                    checker.error(vs.impl.decl!!.loc, "return type of '${vs.impl.name}' is ${ir.name()}, expected " +
                        "${dr.name()}")
                }
            }
            for (iface in c.allInterfaces) {
                for (ivs in iface.vtable) {
                    val imp = findImplementation(c, ivs.decl)
                    if (imp != null && imp !== ivs.decl && imp.owner === c) {
                        val dr = ivs.decl.ret
                        val ir = imp.ret
                        if (dr != null && ir != null && !dr.isError() && !ir.isError() &&
                            !sameTypeUnder(ir, imp.ownTypeParams, dr, ivs.decl.ownTypeParams)) {
                            checker.error(imp.decl!!.loc, "return type of '${imp.name}' is ${ir.name()}, expected " +
                                "${dr.name()}")
                        }
                    }
                }
            }
        }
    }

    // Puts every interface before those it extends, so that a lookup by name meets the most derived one first.
    private fun orderInterfaces(ifaces: ArrayList<ClassSym>) {
        val pending = ArrayList<ClassSym>()
        pending.addAll(ifaces)
        for (k in 0 until ifaces.size()) {
            var next = 0
            for (i in 0 until pending.size()) {
                var extended = false
                for (other in pending) if (other.allInterfaces.contains(pending[i])) extended = true
                if (!extended) {
                    next = i
                    break
                }
            }
            ifaces.set(k, pending[next])
            pending.removeAt(next)
        }
    }

    // A class or interface that inherits different default methods from unrelated interfaces has to say which one it
    // means by overriding the method.
    private fun checkInheritedDefaults(c: ClassSym) {
        val def = c.genericDef
        if (def != null && c !== def) return  // reported for the declaration
        val seen = HashSet<String>()
        val any = prog.anyClass
        for (iface in c.allInterfaces) {
            for (ivs in iface.vtable) {
                if (ivs.name == "__equals" || (any != null && declaredSame(any, ivs.decl) != null)) continue
                var declared = false
                var cur: ClassSym? = c
                while (cur != null && cur !== any) {
                    if (declaredSame(cur, ivs.decl) != null) declared = true
                    cur = cur.parent
                }
                if (declared) continue
                val defaults = inheritedDefaults(c, ivs.decl)
                if (defaults.size() < 2 || !seen.add(checker.members.sigKey(checker.paramTypes(ivs.decl),
                    ivs.decl.ownTypeParams) + ivs.decl.name)) {
                    continue
                }
                val from = StringBuilder()
                for (m in defaults) {
                    if (from.length > 0) from.append(", ")
                    from.append("'${m.owner!!.prettyName()}'")
                }
                val kind = if (c.isInterface) "interface" else "class"
                checker.error(c.decl.loc, "$kind '${c.prettyName()}' inherits more than one implementation of " +
                    "'${ivs.decl.name}' (from ${from.toString()}); override it")
            }
        }
    }

    // The method of `c` (own, inherited or default) implementing `like`.
    private fun findImplementation(c: ClassSym, like: FunSym): FunSym? {
        var cur: ClassSym? = c
        while (cur != null) {
            val m = declaredSame(cur, like)
            if (m != null) return m
            cur = cur.parent
        }
        val defaults = inheritedDefaults(c, like)
        if (!defaults.isEmpty()) return defaults[0]
        for (iface in c.allInterfaces) {
            val m = declaredSame(iface, like)
            if (m != null) return m
        }
        return null
    }

    // Records `c` as a direct subclass of sealed class `sup`. A generic subclass is
    // also kept on the template, which instantiates it for other arguments later.
    private fun addSealedSub(sup: ClassSym, c: ClassSym) {
        sup.sealedSubclasses.add(c)
        val tpl = sup.genericDef
        if (tpl != null && c.isGenericDef()) tpl.sealedGenericSubs.add(c)
    }
}
