// Program-wide lowering: module declarations, globals, classes, and functions.

// The IR class used for captured mutable locals (`__kit_cell<T>`; prefixed by
// the module in a separate compilation).

import kit.collection.*

import kit.core.*

internal fun cellClassName(program: Program): String {
    val emit = program.emitModule ?: return "__kit_cell"
    return "${program.irPrefixOfModule(emit)}__kit_cell"
}

internal fun byrefIr(t: SemType): IrType = IrByrefType(irTypeValueOf(t))

fun lowerProgram(program: Program): IrModule {
    val reach = Reachability(program)
    reach.run()

    val mod = IrModule()
    for (file in program.files) mod.sources.add(IrSource(file.source, file.displayName))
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
    for (g in program.globals) {
        if (!reach.has(g) || !program.emits(g.loc.fileId)) continue
        val t = g.type!!
        val stored = if (inGlobalCell(t)) program.types.arrayOf(t) else t
        val ig = IrGlobal(g.ir(), irTypeValueOf(stored), IrDeclTarget(IrQualName.simple(globalInitName(program, g)), IrSignature(ArrayList<IrType>())))
        ig.meta = globalMeta(program, g)
        mod.globals.add(ig)
        emittedGlobals.add(g)
    }

    // The initializers of immortal classes first: how a singleton's uses `this` decides which of its fields can be
    // `readonly`.
    val extraFns = ArrayList<IrFunction>()
    val immortalInits = HashMap<ClassSym, ImmortalInit>()
    val immortalFns = ArrayList<IrFunction>()
    for (c in program.classes) {
        if (!reach.has(c) || !program.emits(c) || !needsImmortalInit(c)) continue
        val init = lowerImmortalInit(program, c, extraFns)
        immortalInits[c] = init
        immortalFns.add(init.fn)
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
        // Every class is final: no parent, no class vtable slots or overrides. Traits (IR interfaces) still list
        // their virtual slots and supertraits.
        val ic = IrClass(c.irBase(), c.isInterface, false, null)
        ic.meta = classMeta(program, c)
        ic.typeParams = irTypeParams(c.typeParams, 0)
        if (c.isInterface) {
            for (si in c.interfaces) ic.superInterfaces.add(LowerNames.ofClass(si))
        }
        var earlyEscape = false
        if (c.isImmortal()) {
            ic.immortalCount = c.immortalCount()
            val init = immortalInits[c]
            if (init != null) {
                ic.immortalInit = init.target
                earlyEscape = init.earlyEscape
            }
        }
        for (p in c.props) {
            if (p.isAccessor()) continue  // a trait's property, or a computed one: not stored
            val t = p.type!!
            val st = irTypeValueOf(if (p.isLateinit()) program.types.nullable(t) else t)
            // A trait's `val` is written by the trait's setter slot, which the verifier cannot tell from other code.
            val field = IrField(p.name, st, p.isVal && p.fromTrait == null && !earlyEscape)
            field.inlineArray = p.isInline()
            field.meta = IrMeta(propVisibility(p), GeneratedKind.Source, "", "")
            ic.fields.add(field)
        }
        if (c.isInterface) {
            for (vs in c.vtable) {
                val ps = ArrayList<IrType>()
                for (p in vs.decl.params) ps.add(irTypeValueOf(p.type))
                val vm = IrVMethod(vs.decl.name, ps, irTypeValueOf(vs.decl.ret!!), ifaceImplRef(vs.impl))
                vm.fallible = vs.decl.isFallible()
                vm.meta = IrMeta(funVisibility(vs.decl), GeneratedKind.Source, "", "")
                vm.typeParams = irTypeParams(vs.decl.ownTypeParams, 0)
                ic.vdecls.add(vm)
            }
        } else {
            // Only entries that differ from the trait's own default are listed.
            for (iface in c.allInterfaces) {
                val ii = IrIfaceImpl(LowerNames.ofClass(iface))
                for (ivs in iface.vtable) {
                    val imp = ifaceImplFor(program, c, ivs)
                    if (implText(imp) != implText(ifaceImplRef(ivs.impl))) {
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

    mod.functions.addAll(immortalFns)
    // Lazy initialization (docs/design/modules.md): one initializer per source file
    // for its top-level properties; the runtime runs it on the first access to
    // one of its globals.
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
        // An immortal class is never constructed: its initializer is lowered above.
        if (fn.isCtor && (own!!.isEnum || own.isObject())) continue
        if (fn.isExternal) {
            val decl = fn.decl!!
            val ef = IrFunction(fn.irName, irTypeValueOf(fn.ret!!), decl.bindingKind)
            for (p in fn.params) ef.params.add(IrReg(p.name, irTypeValueOf(p.type)))
            ef.meta = funMeta(program, fn)
            ef.bindingName = decl.bindingName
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

// The lazy initializer of global `g`: `[module]__init.<file id>` for the top-level properties of its file.
fun globalInitName(program: Program, g: GlobalSym): String =
    "${program.irPrefixOfFile(g.loc.fileId)}__init.${g.loc.fileId}"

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
    return irTypeParams(tps, if (fn.isCtor || fn.isConstructorFun || own.isStruct()) 0 else own.typeParams.size())
}

internal fun byrefIrText(t: SemType): String = byrefIr(t).render()
