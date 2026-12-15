// Generated equals(Any) dispatchers and vtable implementation refs.

// Whether `vs` is Any's `equals`, which a class with an `operator fun equals` replaces by a generated dispatcher.
internal fun isEqualsDispatchSlot(program: Program, c: ClassSym, vs: VSlotSym): Boolean {
    val any = program.anyClass
    return any != null && !c.isInterface && c !== any && vs.name == "equals" && vs.impl.owner === any
}

// Whether `ivs` is the slot of Any's `equals` (a trait since stage 2D).
internal fun isAnyEqualsSlot(program: Program, ivs: VSlotSym): Boolean {
    val any = program.anyClass
    return any != null && any.isInterface && ivs.name == "equals" && ivs.decl.owner === any
}

// The implementation of the interface slot `ivs` in class `c`: Any's `equals` of a class with an `operator fun equals` is
// its generated `equals(Any)`; the others are what the class finds.
internal fun ifaceImplFor(program: Program, c: ClassSym, ivs: VSlotSym): IrCallTarget? {
    if (isAnyEqualsSlot(program, ivs) && !c.isInterface) {
        val intro = equalityIntroducer(c)
        if (intro != null) return equalsDispatchRef(intro)
    }
    return ifaceImplRef(findIfaceImpl(c, ivs))
}

internal fun ifaceImplRef(imp: FunSym?): IrCallTarget? = if (imp != null && !imp.isAbstract) irFunctionTarget(imp) else null

// The spelling of an implementation, "" for none; slots are compared by it.
internal fun implText(t: IrCallTarget?): String = if (t == null) "" else t.render()

// The implementation of slot `vs` in class `c` as the IR names it: "" if abstract. An interface's is its default.
internal fun vtableImplRef(program: Program, c: ClassSym, vs: VSlotSym): IrCallTarget? {
    if (vs.impl.isAbstract) return null
    if (isEqualsDispatchSlot(program, c, vs)) {
        val intro = equalityIntroducer(c)
        if (intro != null) return equalsDispatchRef(intro)
    }
    return irFunctionTarget(vs.impl)
}

// The class that gives `c` its `operator fun equals`: the topmost one in its
// superclass chain that has one. It carries the generated `equals(Any)`.
internal fun equalityIntroducer(c: ClassSym): ClassSym? {
    if (c.equality == null) return null
    var cur = c
    while (true) {
        val par = cur.parent ?: return cur
        if (par.equality == null) return cur
        cur = par
    }
}

private fun equalsDispatchName(c: ClassSym): String = "${c.irBase()}::__dispatchEquals"

private fun equalsDispatchRef(c: ClassSym): IrCallTarget {
    val parts = ArrayList<IrType>()
    parts.add(openIrTypeValue(c.type, c.typeParams))
    parts.add(irAnyType())
    return IrDeclTarget(IrQualName(equalsDispatchName(c), ArrayList<IrType>()), IrSignature(parts))
}

// `%r = <call of c's operator equals>(%this, %o)`.
private fun equalsCall(c: ClassSym, fn: FunSym): IrInstr {
    val args = ArrayList<String>()
    args.add("this")
    args.add("o")
    if (c.isInterface) {
        var so = c
        if (!c.vtableByName.containsKey("__equals")) {
            for (si in c.allInterfaces) if (so === c && si.vtableByName.containsKey("__equals")) so = si
        }
        return IrCall("r", "call.iface", irVirtualTarget(classIrRef(so), fn), args)
    }
    val slot = c.vtableByName["__equals"]
    if (slot != null && c.isInheritable()) {
        return IrCall("r", "call.virt", irVirtualTarget(classIrRef(declaringAncestor(c, slot.decl)), slot.decl), args)
    }
    val target = if (slot != null) slot.impl else fn
    return IrCall("r", "call", irCallTarget(target), args)
}

// `equals(Any)` of `c`: false unless the argument is of the parameter type of
// its `operator fun equals`, which is then called.
internal fun equalsDispatch(c: ClassSym): IrFunction {
    val fn = c.equality!!
    val target = irNonNullValue(irTypeValueOf(fn.params[0].type))
    val wf = IrFunction(equalsDispatchName(c), IrNamed("bool", false), false)
    val kind = if (c.decl.tuple != null) GeneratedKind.Tuple else GeneratedKind.EqualityDispatch
    wf.meta = IrMeta(classVisibility(c), kind, c.irBase(), "")
    wf.typeParams = irTypeParams(c.typeParams, c.typeParams.size())
    wf.params.add(IrReg("this", irTypeValueOf(c.type)))
    wf.params.add(IrReg("other", irAnyType()))
    wf.locals.add(IrReg("t", IrNamed("bool", false)))
    wf.locals.add(IrReg("o", target))
    wf.locals.add(IrReg("r", IrNamed("bool", false)))
    val entry = IrBlock("entry")
    entry.add(IrTypeOp("t", "is.type", "other", target))
    entry.add(IrBr("t", "same", "differ"))
    val same = IrBlock("same")
    same.add(IrTypeOp("o", "cast", "other", target))
    same.add(equalsCall(c, fn))
    same.add(IrRet("r"))
    val differ = IrBlock("differ")
    differ.add(IrConst("r", "const.bool", IrBoolImm(false)))
    differ.add(IrRet("r"))
    wf.blocks.add(entry)
    wf.blocks.add(same)
    wf.blocks.add(differ)
    return wf
}
