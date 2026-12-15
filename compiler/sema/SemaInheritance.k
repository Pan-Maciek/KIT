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
            val root = prog.errorClass
            if (root != null && root.isInterface) {
                c.interfaces.add(root)  // a trait: no constructor to run
            } else {
                c.parent = root
                c.superArgs = ArrayList<Expr>()
            }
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
                if (st.typeArgs.size() > gtpl.typeParams.size() ||
                    st.typeArgs.size() < requiredTypeArgs(gtpl.typeParams)) {
                    checker.error(st.loc, typeArgCountError(if (gtpl.isInterface) "interface" else "class", gtpl.name,
                        gtpl.typeParams.size(), st.typeArgs.size()))
                    continue
                }
                val targs = ArrayList<SemType>()
                if (!checker.typeRes.resolveTypeArgs(gtpl.typeParams, st.typeArgs, targs)) continue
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
            if (c.isStruct()) {
                resolveSupertypesFor(sup)
                checker.error(st.loc, if (sup.isInterface && traitHasFields(sup, HashSet<ClassSym>()))
                    "struct '${c.prettyName()}' cannot implement trait '${sup.prettyName()}': it declares stored " +
                    "fields, and the fields of a struct are the parameters of its constructor"
                    else "a struct cannot implement a trait or extend a class yet")
                continue
            }
            if (sup.isInterface) {
                if (st.hasCtorCall) {
                    if (sup.decl.params.isEmpty()) checker.error(st.loc, if (sup.decl.isTrait) "trait '${sup.prettyName()}' " +
                        "does not take parameters" else "interface '${sup.prettyName()}' does not have a constructor")
                    else if (c.isInterface) checker.error(st.loc, "trait '${c.prettyName()}' cannot pass arguments to " +
                        "trait '${sup.prettyName()}': the class that implements them does")
                    else c.traitArgs[sup] = st.ctorArgs
                }
                if (seenIfaces.contains(sup)) {
                    checker.error(st.loc,
                        "type '${c.prettyName()}' lists interface '${sup.prettyName()}' more than once")
                    continue
                }
                seenIfaces.add(sup)
                c.interfaces.add(sup)
                val field = st.delegate
                if (field != null) {
                    if (c.isInterface) checker.error(st.loc, "trait '${c.prettyName()}' cannot delegate " +
                        "'${sup.prettyName()}' with 'by': only a class can")
                    else c.delegations.add(DelegationSym(sup, field, st.delegateLoc))
                }
                if (sup.isSealed) {
                    if (prog.moduleOf(c.fileId) != prog.moduleOf(sup.fileId)) {
                        checker.error(st.loc, "sealed trait '${sup.prettyName()}' can only be implemented in its own " +
                            "module (not in '${c.prettyName()}')")
                    }
                    addSealedSub(sup, c)
                }
            } else {
                if (st.delegate != null) {
                    checker.error(st.loc, "'${sup.prettyName()}' is a class: only a trait can be delegated with 'by'")
                    continue
                }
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
                if (!st.hasCtorCall && c.decl.tuple == null) checker.error(st.loc,
                    "superclass '${sup.prettyName()}' must be initialized with " +
                    "'()'")
                c.parent = sup
                c.superArgs = st.ctorArgs
                if (sup.isSealed) addSealedSub(sup, c)
            }
        }
        checker.typeEnv = savedEnv
    }

    // Whether trait `t`, or one it extends, declares a field that the classes that implement it store.
    private fun traitHasFields(t: ClassSym, seen: HashSet<ClassSym>): Boolean {
        if (!seen.add(t)) return false
        for (p in t.props) if (p.isTraitField) return true
        for (s in t.interfaces) if (traitHasFields(s, seen)) return true
        return false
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
        // `Any` is the root trait (or legacy root class) of every class and trait (a struct is boxed into one).
        if (top != null && c !== top) resolveHierarchyOne(top)
        if (top != null && !top.isInterface && !c.isInterface && !c.isStruct() && c !== top && c.parent == null) {
            c.parent = top
        }
        val vt = prog.valueTypeClass
        if (vt != null && !prog.isStdlib(c.fileId) && (c.parent === vt || c.interfaces.contains(vt))) {
            checker.error(c.decl.loc, "only structs derive from 'ValueType'")
            if (c.parent === vt) c.parent = if (top != null && !top.isInterface) top else null
            for (i in 0 until c.interfaces.size()) {
                if (c.interfaces[i] === vt) {
                    c.interfaces.removeAt(i)
                    break
                }
            }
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

        if (top != null && top.isInterface && c !== top && !c.isStruct() && seenAll.add(top)) c.allInterfaces.add(top)
        orderInterfaces(c.allInterfaces)
        if (!c.isInterface) {
            resolveDelegations(c)
            checkTraitParams(c, par)
        }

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
                if (fn.isFinal && !c.decl.isTrait) checker.error(md.loc, "'final' is not allowed on interface methods")
                else if (fn.isFinal && fn.isOverride) checker.error(md.loc, "a 'final' method of a trait cannot be an " +
                    "'override'")
                else if (fn.isFinal && md.body == null) checker.error(md.loc, "'final' method '${fn.name}' needs a body")
                if (fn.isProtected && fn.isFinal) checker.error(md.loc, "a 'protected' method of a trait is a hook to " +
                    "implement, so it cannot be 'final'")
                var superIm: FunSym? = null
                for (found in checker.overrides.overridden(c.allInterfaces, fn)) {
                    if (found.isFinal) {
                        checker.error(md.loc, "cannot override final method '${found.owner!!.prettyName()}.${fn.name}'")
                        continue
                    }
                    superIm = found
                    checker.overrides.checkSigMatch(fn, found, found.owner!!.prettyName())
                }
                if (superIm != null && !fn.isOverride && !md.isAccessor) {
                    checker.error(md.loc, "'${fn.name}' hides member of super-interface and needs 'override'")
                }
                val any = prog.anyClass
                if (superIm == null && fn.isOverride && (any == null || !any.methodsByName.containsKey(fn.name))) {
                    checker.error(md.loc, "'${fn.name}' overrides nothing")
                }
                if (superIm == null && !fn.isFinal) {  // a `final` method of a trait is called directly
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
                if (im.isFinal) {
                    checker.error(md.loc, "cannot override final method '${im.owner!!.prettyName()}.${fn.name}'")
                    continue
                }
                if (!fn.isOverride && !md.isAccessor) checker.error(md.loc,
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
        if (!c.isInterface) {
            synthesizeTraitMembers(c)
            synthesizeDelegates(c)
        }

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
                            "${slotText(iface, ivs.decl)}")
                    } else if (imp !== ivs.decl && imp.owner !== c) {  // inherited: not checked as an override
                        checker.errorChecks.checkOverride(imp, ivs.decl, iface.prettyName(), c.decl.loc, true)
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
                val what = if (ivs.decl.decl != null && ivs.decl.decl!!.isAccessor) "property '${ivs.decl.name.substring(4)}'"
                           else "'${ivs.decl.name}'"
                checker.error(c.decl.loc, "$kind '${c.prettyName()}' inherits more than one implementation of " +
                    "$what (from ${from.toString()}); override it")
            }
        }
    }

    // `T.name` of a method, or `property T.x` for the accessor of a property.
    private fun slotText(iface: ClassSym, fn: FunSym): String {
        val d = fn.decl
        if (d != null && d.isAccessor) {
            val key = fn.name.substring(4)
            val at = key.indexOf('$')
            return "property '${iface.prettyName()}.${if (at >= 0) key.substring(at + 1) else key}'" +
                (if (fn.name.startsWith("set")) " (a 'var': it needs a stored 'var' or 'set(v)')" else "")
        }
        return "'${iface.prettyName()}.${fn.name}'"
    }

    // The traits a class lists directly (or has no parent for) must get the arguments of those that take parameters.
    private fun checkTraitParams(c: ClassSym, par: ClassSym?) {
        for (t in c.allInterfaces) {
            if (t.decl.params.isEmpty() || c.traitArgs.containsKey(t) || c.isDelegated(t)) continue
            if (par != null && par.allInterfaces.contains(t)) continue
            checker.error(c.decl.loc, "class '${c.prettyName()}' must pass the parameters of trait '${t.prettyName()}': " +
                "list '${t.prettyName()}(...)' among its supertypes")
        }
    }

    // What a class that implements traits stores and provides for them: the fields they declare (each class that
    // implements the trait has its own), and the `get$x` and `set$x` of a trait's abstract property that a stored
    // property of the class (or its parent) of the same name and type implements.
    private fun synthesizeTraitMembers(c: ClassSym) {
        val def = c.genericDef
        if (def != null && c !== def) resolveHierarchyOne(def)
        val par = c.parent
        for (t in c.allInterfaces) {
            if ((par != null && par.allInterfaces.contains(t)) || c.isDelegated(t)) continue
            for (m in t.decl.members) {
                val pd = m.prop ?: continue
                val tp = t.propsByName[pd.name] ?: continue
                if (tp.isTraitField && tp.decl === pd) addTraitField(c, t, tp)
            }
        }
        for (t in c.allInterfaces) {
            for (ivs in t.vtable) {
                val d = ivs.decl.decl
                if (d == null || !d.isAccessor || !ivs.decl.isAbstract) continue
                if (c.isInstance() && !ivs.decl.ownTypeParams.isEmpty()) continue
                val imp = findImplementation(c, ivs.decl)
                if (imp == null || imp.isAbstract) synthesizeAccessor(c, t, ivs.decl)
            }
        }
    }

    // The class's own field for the field `tp` of trait `t`: named as the trait's accessors are (the plain name of a
    // public one, `Trait$x` of a private or protected one: two traits can both have a private `dirty`).
    private fun addTraitField(c: ClassSym, t: ClassSym, tp: PropSym) {
        val key = tp.decl!!.getter!!.name.substring(4)
        val other = c.propsByName[key]
        if (other != null) {
            val ft = other.fromTrait
            if (ft != null) checker.error(c.decl.loc, "class '${c.prettyName()}' inherits more than one property " +
                "'${tp.name}' (from '${ft.prettyName()}' and '${t.prettyName()}'); a public field of a trait needs " +
                "a name no other trait uses")
            else checker.error(other.loc, "property '${tp.name}' of class '${c.prettyName()}' conflicts with the " +
                "field of trait '${t.prettyName()}'")
            return
        }
        val inherited = if (c.parent != null) checker.findProp(c.parent!!, key) else null
        if (inherited != null && !inherited.isAccessor()) {
            checker.error(c.decl.loc, "class '${c.prettyName()}' inherits more than one property '${tp.name}'")
            return
        }
        val p = PropSym(key, tp.type, tp.isVal, tp.isPrivate, tp.loc, c, c.props.size(), tp.decl)
        p.fromTrait = t
        c.props.add(p)
        c.propsByName[key] = p
    }

    // `: T by field`: the field has to be a stored `val` of the class, of a non-null type that is a `T`. `T` and the traits
    // it extends are then forwarded to it (`delegatedVia`): the class stores none of their fields and passes none of their
    // parameters, since the delegate owns that state.
    private fun resolveDelegations(c: ClassSym) {
        for (d in c.delegations) {
            val t = d.trait
            val p = c.propsByName[d.field]
            if (p == null) {
                checker.error(d.loc, "'${d.field}' is not a property of '${c.prettyName()}': '${t.prettyName()}' is " +
                    "delegated to a 'val' of the class")
                continue
            }
            val ft = p.type
            if (p.isAccessor() || p.isInline() || p.isLateinit()) {
                checker.error(d.loc, "'${d.field}' is not a stored property: '${t.prettyName()}' is delegated to a 'val' " +
                    "of the class")
            } else if (!p.isVal) {
                checker.error(d.loc, "'${d.field}' is a 'var': '${t.prettyName()}' is delegated to a 'val', so that " +
                    "the delegate cannot be replaced")
            } else if (ft == null) {
                checker.error(d.loc, "'${d.field}' needs a declared type to be delegated to")
            } else if (ft.isError()) {
                continue
            } else if (ft.nullable) {
                checker.error(d.loc, "'${d.field}' has type ${ft.name()}: '${t.prettyName()}' is delegated to a non-null " +
                    "value")
            } else if (!checker.assignable(ft, t.type)) {
                checker.error(d.loc, "'${d.field}' has type ${ft.name()}, which is not a '${t.prettyName()}'")
            } else {
                d.prop = p
                addDelegated(c, t, p)
                for (s in t.allInterfaces) if (s !== prog.anyClass) addDelegated(c, s, p)
            }
        }
    }

    private fun addDelegated(c: ClassSym, t: ClassSym, p: PropSym) {
        var via = c.delegatedVia[t]
        if (via == null) {
            via = ArrayList<PropSym>()
            c.delegatedVia[t] = via
        }
        if (!via.contains(p)) via.add(p)
    }

    // The forwarders of a class that delegates traits: for every method and property accessor that a delegated trait lists
    // in its slots (`final` methods have none: they run on this class, and call what it overrides), the class implements
    // it by calling the same on the field. That includes the accessors of the trait's private and protected fields and its
    // `protected` hooks, so that a `final` method of the trait finds its state in the delegate. What the class declares
    // itself (or inherits from its superclass) wins.
    private fun synthesizeDelegates(c: ClassSym) {
        if (c.delegatedVia.isEmpty()) return
        val def = c.genericDef
        if (def != null && c !== def) resolveHierarchyOne(def)
        val made = ArrayList<FunSym>()
        for (t in c.allInterfaces) {
            val fields = c.delegatedVia[t] ?: continue
            for (ivs in t.vtable) {
                val d = ivs.decl
                if (ivs.name == "__equals") continue
                var prev: FunSym? = null
                for (m in made) if (m.name == d.name && sameParams(m, d)) prev = m
                if (prev == null) {
                    var declared = false
                    var cur: ClassSym? = c
                    while (cur != null) {
                        if (declaredSame(cur, d) != null) declared = true
                        cur = cur.parent
                    }
                    if (declared) continue
                }
                val what = if (d.decl != null && d.decl!!.isAccessor) "property '${accessorKey(d)}'" else "'${d.name}'"
                // The hidden members (a trait's private state, its `protected` hooks) cannot be overridden: they follow the
                // first delegate, and the public ones, which the class has to override, are the ones reported.
                if (fields.size() > 1 && !isHidden(d)) {
                    checker.error(c.decl.loc, "class '${c.prettyName()}' inherits $what of trait '${t.prettyName()}' from " +
                        "more than one delegate (${fieldNames(fields)}); override it")
                }
                if (prev != null) {
                    if (prev.delegateProp !== fields[0] || prev.delegateTarget!!.owner !== d.owner) {
                        checker.error(c.decl.loc, "class '${c.prettyName()}' inherits $what from more than one delegated " +
                            "trait ('${prev.delegateTarget!!.owner!!.prettyName()}' and '${t.prettyName()}'); override it")
                    }
                    continue
                }
                var clash: ClassSym? = null
                for (i in c.allInterfaces) if (i !== t && !c.isDelegated(i) && declaredSame(i, d) != null) clash = i
                if (clash != null) {
                    checker.error(c.decl.loc, "class '${c.prettyName()}' inherits $what from delegated trait " +
                        "'${t.prettyName()}' and from trait '${clash.prettyName()}'; override it")
                    continue
                }
                if (!d.ownTypeParams.isEmpty() || d.isFallible() || d.ret == null) {
                    val why = if (!d.ownTypeParams.isEmpty()) "it is generic" else if (d.ret == null)
                        "its return type is inferred" else "it can fail"
                    checker.error(c.decl.loc, "class '${c.prettyName()}' cannot delegate $what of '${t.prettyName()}' " +
                        "yet ($why): implement it in the class")
                    continue
                }
                made.add(forwarder(c, d, fields[0]))
            }
        }
    }

    // A member of a trait that code outside it and its implementors cannot name: a `protected` hook, or the accessor of a
    // `private` or `protected` field (`get$Trait$x`).
    private fun isHidden(d: FunSym): Boolean {
        val decl = d.decl
        return d.isProtected || (decl != null && decl.isAccessor && d.name.substring(4).indexOf('$') >= 0)
    }

    private fun fieldNames(fields: ArrayList<PropSym>): String {
        val sb = StringBuilder()
        for (f in fields) {
            if (sb.length > 0) sb.append(", ")
            sb.append("'${f.name}'")
        }
        return sb.toString()
    }

    // `x` of the accessor `get$x` or `set$x` (a trait's private field `T$x`: `x`).
    private fun accessorKey(d: FunSym): String {
        val key = d.name.substring(4)
        val at = key.indexOf('$')
        return if (at >= 0) key.substring(at + 1) else key
    }

    // The method of class `c` that calls `d` on its field `p`.
    private fun forwarder(c: ClassSym, d: FunSym, p: PropSym): FunSym {
        val fn = FunSym(
            prog.allocId(), d.name, "${c.irBase()}::${d.name}", null, c,
            false, false, false, false, false, false, true, false, c.fileId
        )
        fn.delegateProp = p
        fn.delegateTarget = d
        fn.isProtected = d.isProtected
        fn.slotName = d.slotName
        fn.thisVar = checker.newVar("this", c.type, true, c.decl.loc)
        fn.typeEnv = c.typeEnv
        for (a in d.params) fn.params.add(checker.newVar(a.name, a.type, true, a.loc))
        fn.ret = d.ret
        fn.state = CheckState.Done
        if (c.isInstance()) {  // a call of the definition's
            for (m in c.genericDef!!.methods) {
                val dt = m.delegateTarget
                if (dt != null && m.name == d.name && dt.definition() === d.definition()) fn.defFun = m
            }
            fn.isInstance = fn.defFun != null
        } else {
            prog.funs.add(fn)
        }
        c.methods.add(fn)
        if (!c.methodsByName.containsKey(fn.name)) c.methodsByName[fn.name] = fn
        return fn
    }

    // `get$x` or `set$x` of class `c` for the trait's accessor slot `d`, reading and writing a stored property.
    private fun synthesizeAccessor(c: ClassSym, t: ClassSym, d: FunSym) {
        val isGet = d.name.startsWith("get")
        val key = d.name.substring(4)
        var p: PropSym? = null
        var cur: ClassSym? = c
        while (cur != null && p == null) {
            p = cur.propsByName[key]
            cur = cur.parent
        }
        if (p == null || p.isAccessor() || p.isInline() || (p.isPrivate && p.fromTrait == null)) return
        val want = if (isGet) d.ret else d.params[0].type
        val have = p.type
        if (have == null) {
            checker.error(p.loc, "property '${p.name}' needs a declared type to implement '${t.prettyName()}.${p.name}'")
            return
        }
        if (want != null && !sameTypeUnder(have, ArrayList<TypeParamSym>(), want, ArrayList<TypeParamSym>())) {
            checker.error(p.loc, "property '${p.name}' has type ${have.name()}, but '${t.prettyName()}' needs " +
                want.name())
            return
        }
        if (!isGet && p.isVal && p.fromTrait == null) return  // not implemented: reported with the others
        val fn = FunSym(
            prog.allocId(), d.name, "${c.irBase()}::${d.name}", null, c,
            false, false, false, false, false, false, true, false, c.fileId
        )
        fn.accessorProp = p
        fn.thisVar = checker.newVar("this", c.type, true, c.decl.loc)
        fn.typeEnv = c.typeEnv
        if (isGet) fn.ret = have
        else {
            fn.ret = prog.types.unitT
            fn.params.add(checker.newVar("value", have, true, p.loc))
        }
        fn.state = CheckState.Done
        if (c.isInstance()) {
            fn.isInstance = true
            fn.defFun = c.genericDef!!.methodsByName[d.name]
        } else {
            prog.funs.add(fn)
        }
        c.methods.add(fn)
        if (!c.methodsByName.containsKey(fn.name)) c.methodsByName[fn.name] = fn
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
