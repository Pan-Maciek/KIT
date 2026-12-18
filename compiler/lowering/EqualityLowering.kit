// Generated equals(Any) dispatchers and vtable implementation refs.

// Whether `ivs` is the slot of Any's `equals` (a trait since stage 2D).

import kit.collection.*
import kit.core.*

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

// The class that gives `c` its `operator fun equals`: `c` itself (classes are final). It carries the generated
// `equals(Any)`.
internal fun equalityIntroducer(c: ClassSym): ClassSym? = if (c.equality == null) null else c

private fun equalsDispatchName(c: ClassSym): String = "${c.irBase()}::__dispatchEquals"

private fun equalsDispatchRef(c: ClassSym): IrCallTarget {
    val parts = ArrayList<IrType>()
    parts.add(openIrTypeValue(c.type, c.typeParams))
    parts.add(IrRefType.any())
    return IrDeclTarget(IrQualName.simple(equalsDispatchName(c)), IrSignature(parts))
}

// `%r = <call of c's operator equals>(%this, %o)`.
private fun equalsCall(c: ClassSym, fn: FunSym): IrInstr {
    val args = ArrayList<String>()
    args.add("this")
    args.add("o")
    if (c.isInterface) {
        var so = c
        if ("__equals" !in c.vtableByName) {
            for (si in c.allInterfaces) if (so === c && "__equals" in si.vtableByName) so = si
        }
        return IrCall("r", irOp(Opcode.CallIface), irVirtualTarget(classIrRef(so), fn), args)
    }
    return IrCall("r", irOp(Opcode.Call), irCallTarget(fn), args)
}

// `equals(Any)` of `c`: false unless the argument is of the parameter type of
// its `operator fun equals`, which is then called.
internal fun equalsDispatch(c: ClassSym): IrFunction {
    val fn = c.equality!!
    val target = irTypeValueOf(fn.params[0].type).nonNull()
    val wf = IrFunction(equalsDispatchName(c), IrNamed("bool", false), BindingKind.None)
    val kind = if (c.decl.tuple != null) GeneratedKind.Tuple else GeneratedKind.EqualityDispatch
    wf.meta = IrMeta(classVisibility(c), kind, c.irBase(), "")
    wf.typeParams = irTypeParams(c.typeParams, c.typeParams.size())
    wf.params.add(IrReg("this", irTypeValueOf(c.type)))
    wf.params.add(IrReg("other", IrRefType.any()))
    wf.locals.add(IrReg("t", IrNamed("bool", false)))
    wf.locals.add(IrReg("o", target))
    wf.locals.add(IrReg("r", IrNamed("bool", false)))
    val entry = IrBlock("entry")
    entry.add(IrTypeOp("t", irOp(Opcode.IsType), "other", target))
    entry.add(IrBr("t", "same", "differ"))
    val same = IrBlock("same")
    same.add(IrTypeOp("o", irOp(Opcode.Cast), "other", target))
    same.add(equalsCall(c, fn))
    same.add(IrRet("r"))
    val differ = IrBlock("differ")
    differ.add(IrConst("r", irOp(Opcode.ConstBool), IrBoolImm(false)))
    differ.add(IrRet("r"))
    wf.blocks.add(entry)
    wf.blocks.add(same)
    wf.blocks.add(differ)
    return wf
}
