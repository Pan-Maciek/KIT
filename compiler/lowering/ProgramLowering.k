// Program-wide lowering: module declarations, globals, classes, and functions.

// The IR class used for captured mutable locals (`__kit_cell<T>`; prefixed by
// the module in a separate compilation).
internal fun cellClassName(program: Program): String {
    val emit = program.emitModule ?: return "__kit_cell"
    return "${program.irPrefixOfModule(emit)}__kit_cell"
}

internal fun byrefIr(t: SemType): IrType = IrByrefType(irTypeValueOf(t))

fun lowerProgram(program: Program): IrModule {
    val reach = Reachability(program)
    reach.run()

    val mod = IrModule()
    addModuleLines(program, mod)
    // A module-qualified `main` (`[demo-app]main`) is named as the entry.
    var fallibleMain: FunSym? = null
    var entryName = ""
    for (f in program.funs) {
        if (f.owner != null || f.name != "main" || f.isInstance || !program.emits(f.fileId)) continue
        if (f.irName != "main") mod.entry = irFunctionTarget(f)
        if (f.isFallible()) {  // the body moves aside for a wrapper of the same name
            fallibleMain = f
            entryName = f.irName
            f.irName = "${entryName}.__body"
        }
    }
    if (reach.usesCell) {
        val cell = IrClass(cellClassName(program), false, false, null)
        cell.fields.add(IrField("v", IrParamType("T", false), false))
        // Public: unprefixed, it serves every module lowered together.
        cell.typeParams.add(IrTypeParam("T", null, false))
        cell.meta = IrMeta(Visibility.Public, GeneratedKind.Cell, "", "")
        mod.classes.add(cell)
    }
    val emittedGlobals = ArrayList<GlobalSym>()
    val irGlobal = { g: GlobalSym ->
        val t = g.type!!
        val stored = if (inGlobalCell(t)) program.types.arrayOf(t) else t
        val ig = IrGlobal(g.ir(), irTypeValueOf(stored), IrDeclTarget(IrQualName(globalInitName(program, g), ArrayList<IrType>()), IrSignature(ArrayList<IrType>())))
        ig.meta = globalMeta(program, g)
        ig
    }
    // Order: enum singletons, then enum entries arrays, then user globals.
    for (g in program.globals) {
        if (g.enumOwner != null && !g.isEnumEntriesArray && reach.has(g) && program.emits(g.loc.file)) {
            mod.globals.add(irGlobal(g))
            emittedGlobals.add(g)
        }
    }
    for (g in program.globals) {
        if (g.isEnumEntriesArray && reach.has(g) && program.emits(g.loc.file)) {
            mod.globals.add(irGlobal(g))
            emittedGlobals.add(g)
        }
    }
    for (g in program.globals) {
        if (g.enumOwner == null && reach.has(g) && program.emits(g.loc.file)) {
            mod.globals.add(irGlobal(g))
            emittedGlobals.add(g)
        }
    }

    val generatedFns = ArrayList<IrFunction>()
    for (c in program.classes) {
        if (!reach.has(c) || !program.emits(c)) continue
        if (c.isStruct()) {
            // Laid out per instantiation: no size, alignment or offsets.
            val generic = c.isGenericDef() && !c.runtimeTypeArgs().isEmpty()
            val st = IrStruct(c.irBase(), if (generic) 0 else c.structSize, if (generic) 0 else c.structAlign)
            st.meta = classMeta(program, c)
            st.typeParams = irTypeParams(c.typeParams, 0)
            for (p in c.props) {
                if (p.isAccessor()) continue  // computed: not stored
                val sf = IrStructField(p.name, irTypeValueOf(p.type!!), if (generic) 0 else c.structOffsets[p.index])
                sf.meta = IrMeta(propVisibility(p), GeneratedKind.Source, "", "")
                st.fields.add(sf)
            }
            lowerValueTypeMethods(program, c, st, generatedFns)
            mod.classes.add(boxClass(program, c, generatedFns))
            mod.structs.add(st)
            continue
        }
        val par = c.parent
        val ic = IrClass(c.irBase(), c.isInterface, !c.isInterface && (c.isAbstract || c.isSealed),
            if (par != null) irClassName(par) else null)
        ic.meta = classMeta(program, c)
        ic.typeParams = irTypeParams(c.typeParams, 0)
        if (c.isInterface) {
            for (si in c.interfaces) ic.superInterfaces.add(irClassName(si))
        }
        for (p in c.props) {
            if (p.isAccessor()) continue  // a trait's property, or a computed one: not stored
            val t = p.type!!
            val st = irTypeValueOf(if (p.isLateinit()) program.types.nullable(t) else t)
            // A trait's `val` is written by the trait's setter slot, which the verifier cannot tell from other code.
            val field = IrField(p.name, st, p.isVal && p.fromTrait == null)
            field.inlineArray = p.isInline()
            field.meta = IrMeta(propVisibility(p), GeneratedKind.Source, "", "")
            ic.fields.add(field)
        }
        // Slots before the parent's count are inherited: only the ones this class reimplements are listed
        // (`override`); the others are declared (`virtual`).
        val inherited = if (par != null) par.vtable.size() else 0
        for (k in 0 until c.vtable.size()) {
            val vs = c.vtable[k]
            val imp = vtableImplRef(program, c, vs)
            if (k < inherited) {
                if (implText(imp) != implText(vtableImplRef(program, par!!, par.vtable[k]))) {
                    ic.overrides.add(IrOverride(irDeclaringClass(vs.decl), vs.decl.definition().name, irVirtualSignature(vs.decl), imp))
                    if (isEqualsDispatchSlot(program, c, vs) && equalityIntroducer(c) === c) generatedFns.add(equalsDispatch(c))
                }
                continue
            }
            val ps = ArrayList<IrType>()
            for (p in vs.decl.params) ps.add(irTypeValueOf(p.type))
            val vm = IrVMethod(vs.decl.name, ps, irTypeValueOf(vs.decl.ret!!), imp)
            vm.fallible = vs.decl.isFallible()
            vm.meta = IrMeta(funVisibility(vs.decl), GeneratedKind.Source, "", "")
            vm.typeParams = irTypeParams(vs.decl.ownTypeParams, 0)
            ic.vdecls.add(vm)
            if (isEqualsDispatchSlot(program, c, vs) && equalityIntroducer(c) === c) generatedFns.add(equalsDispatch(c))
        }
        // Only the entries that differ from what the linker fills in are listed: the parent's implementation of the
        // same interface instantiation, else the interface's own default.
        if (!c.isInterface) {
            for (iface in c.allInterfaces) {
                val ii = IrIfaceImpl(irClassName(iface))
                val inheritedFrom = if (par != null && par.allInterfaces.contains(iface)) par else null
                for (ivs in iface.vtable) {
                    val imp = ifaceImplFor(program, c, ivs)
                    val implicit = if (inheritedFrom != null) ifaceImplFor(program, inheritedFrom, ivs)
                                   else ifaceImplRef(ivs.impl)
                    if (implText(imp) != implText(implicit)) {
                        ii.entries.add(IrIfaceEntry(ivs.decl.definition().name, irVirtualSignature(ivs.decl), imp))
                    }
                    if (isAnyEqualsSlot(program, ivs) && c.equality != null && equalityIntroducer(c) === c) {
                        generatedFns.add(equalsDispatch(c))
                    }
                }
                ic.ifaceImpls.add(ii)
            }
        }
        mod.classes.add(ic)
    }

    for (c in program.primitiveClassList) {
        if (reach.boxes(c) && program.emits(c.fileId)) mod.classes.add(primitiveBox(program, c, generatedFns))
    }

    val extraFns = ArrayList<IrFunction>()
    // Lazy initialization (docs/design/modules.md): one initializer per source file
    // for its top-level properties, one per enum class for its entries; the
    // runtime runs it on the first access to one of its globals.
    val initNames = ArrayList<String>()
    val initGroups = ArrayList<ArrayList<GlobalSym>>()
    for (g in emittedGlobals) {
        val name = globalInitName(program, g)
        var k = 0
        while (k < initNames.size() && initNames[k] != name) k++
        if (k == initNames.size()) {
            initNames.add(name)
            initGroups.add(ArrayList<GlobalSym>())
        }
        initGroups[k].add(g)
    }
    for (k in 0 until initNames.size()) {
        val init = FnLowerer(
            program, null, initNames[k], "void", initNames[k], SuffixCounter(0), extraFns, ArrayList<TypeParamSym>()
        ).runInit(initGroups[k])
        init.meta = IrMeta(Visibility.Internal, GeneratedKind.GlobalInit, "", "")
        mod.functions.add(init)
    }

    for (fn in program.funs) {
        val own = fn.owner
        if (!reach.has(fn) || !(if (own != null) program.emits(own) else program.emits(fn.fileId))) continue
        if (fn.isAbstract) continue
        if (fn.isCtor && own != null && (own.isAbstract || own.isSealed || own.isInterface)) continue
        if (fn.isExternal) {
            val ef = IrFunction(fn.irName, irTypeValueOf(fn.ret!!), true)
            for (p in fn.params) ef.params.add(IrReg(p.name, irTypeValueOf(p.type)))
            ef.meta = funMeta(program, fn)
            val decl = fn.decl
            if (decl != null) ef.native = decl.nativeName
            mod.functions.add(ef)
            continue
        }
        val lf = FnLowerer(
            program, fn, fn.irName, irTypeOf(fn.ret!!), fn.irName, SuffixCounter(0), extraFns, funAllTypeParams(fn)
        ).run()
        lf.typeParams = funTypeParams(fn)
        lf.meta = funMeta(program, fn)
        mod.functions.add(lf)
    }
    val body = fallibleMain
    if (body != null && reach.has(body)) {
        val entry = FnLowerer(
            program, null, entryName, irTypeOf(body.ret!!), entryName, SuffixCounter(0), extraFns,
            ArrayList<TypeParamSym>()
        ).runEntry(body)
        entry.meta = funMeta(program, body)
        mod.functions.add(entry)
    }
    mod.functions.addAll(extraFns)
    mod.functions.addAll(generatedFns)

    return mod
}

// The lazy initializer of global `g`: `<Enum>::__init` for enum entries,
// else `[module]__init.<file id>` for the top-level properties of its file.
fun globalInitName(program: Program, g: GlobalSym): String {
    val eo = g.enumOwner
    if (eo != null) return "${eo.irBase()}::__init"
    val errorClass = g.errorObject
    if (errorClass != null) return "${errorClass.irBase()}::__init"  // apart from the file's properties
    return "${program.irPrefixOfFile(g.loc.file)}__init.${g.loc.file}"
}

// The type parameters of a function's IR header: a method of a generic
// class has its class's as `this` parameters (a constructor as plain ones),
// then its own.
private fun funTypeParams(fn: FunSym): ArrayList<IrTypeParam> {
    val own = fn.owner
    if (own == null || !own.isGenericDef()) return irTypeParams(fn.ownTypeParams, 0)
    val tps = ArrayList<TypeParamSym>()
    tps.addAll(own.typeParams)
    tps.addAll(fn.ownTypeParams)
    // A generic struct's methods take their receiver's arguments explicitly: no virtual dispatch binds them.
    return irTypeParams(tps, if (fn.isCtor || own.isStruct()) 0 else own.typeParams.size())
}

internal fun byrefIrText(t: SemType): String = byrefIr(t).render()
