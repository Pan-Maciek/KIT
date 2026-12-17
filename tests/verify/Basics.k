// Operands, terminators, calls and returns.

import kit.collection.*

fun runBasics(s: Suite) {
    basicsValid(s)
    basicsOperandType(s)
    basicsCallArity(s)
    basicsComparisonIntoNonBool(s)
    basicsUnterminatedBlock(s)
    basicsTerminatorMidBlock(s)
    basicsEmptyBlock(s)
    basicsNonBoolBranch(s)
    basicsCallArgType(s)
    basicsCallResultType(s)
    basicsCallVoidResult(s)
    basicsReturnTypeMismatch(s)
    basicsVoidReturnsValue(s)
    basicsMissingReturnValue(s)
    basicsMovBetweenTypes(s)
    basicsConversionOperand(s)
    basicsBuilderCorruptImage(s)
    basicsUnknownEntry(s)
    basicsDuplicateGlobal(s)
    basicsWideGlobalType(s)
    basicsUnknownGlobalInit(s)
    basicsDuplicateStruct(s)
    basicsStructCycle(s)
    basicsStructSizeNotMultiple(s)
    basicsStructFieldPastSize(s)
    basicsStructBadEquals(s)
    basicsDuplicateClass(s)
    basicsClassSuperclass(s)
    basicsClassOverride(s)
    basicsClassVirtualMethod(s)
    basicsInterfaceSuperclass(s)
    basicsMissingInterfaceMethod(s)
    basicsBadImplReturn(s)
    basicsAbstractInstantiation(s)
    basicsTypeArgViolatesBound(s)
    basicsInvalidJmpTarget(s)
    basicsDuplicateSwitchKey(s)
    basicsNonIntSwitch(s)
    basicsCallArgMismatch(s)
    basicsCallIfaceOnClass(s)
    basicsFieldLoadStorage(s)
    basicsArrayStoreImmutable(s)
    basicsRefLocalDst(s)
    basicsClosureNewType(s)
    basicsCastDst(s)
    basicsGlobalLoadStorage(s)
}

private fun basicsValid(s: Suite) {
    val m = IrModule()
    val e = addBlock(addFun(m, "f", "i64", "a:i64", ""), "entry")
    e.add(binImm("a", "add.i64", "a", 1L))
    e.add(ret("a"))
    s.accepts("basics.valid", m)
}

private fun basicsOperandType(s: Suite) {
    val m = IrModule()
    val e = addBlock(addFun(m, "f", "i64", "a:i64", ""), "entry")
    e.add(binImm("a", "add.i32", "a", 1L))
    e.add(ret("a"))
    s.rejects("basics.operandTypeMismatch",
        "function 'f', block 'entry', `%a = add.i32 %a, 1`: destination %a has type i64, expected i32", m)
}

private fun basicsCallArity(s: Suite) {
    val m = IrModule()
    val g = addBlock(addFun(m, "g", "void", "a:i32; b:i32", ""), "entry")
    g.add(retVoid())
    val e = addBlock(addFun(m, "f", "void", "a:i32", ""), "entry")
    e.add(call("", "g", "i32; i32", "a"))
    e.add(retVoid())
    s.rejects("basics.callArity", "'g' expects 2 argument(s), got 1", m)
}

private fun basicsComparisonIntoNonBool(s: Suite) {
    val m = IrModule()
    val e = addBlock(addFun(m, "f", "i32", "a:i32", ""), "entry")
    e.add(binImm("a", "lt.i32", "a", 3L))
    e.add(ret("a"))
    s.rejects("basics.comparisonIntoNonBool", "destination %a has type i32, expected bool", m)
}

private fun basicsUnterminatedBlock(s: Suite) {
    val m = IrModule()
    val e = addBlock(addFun(m, "f", "i32", "a:i32", ""), "entry")
    e.add(binImm("a", "add.i32", "a", 1L))
    s.rejects("basics.unterminatedBlock", "block does not end in a terminator", m)
}

private fun basicsTerminatorMidBlock(s: Suite) {
    val m = IrModule()
    val e = addBlock(addFun(m, "f", "i32", "a:i32", ""), "entry")
    e.add(ret("a"))
    e.add(binImm("a", "add.i32", "a", 1L))
    e.add(ret("a"))
    s.rejects("basics.terminatorMidBlock", "terminator in the middle of a block", m)
}

private fun basicsEmptyBlock(s: Suite) {
    val m = IrModule()
    val f = addFun(m, "f", "void", "", "")
    addBlock(f, "entry")
    addBlock(f, "other").add(retVoid())
    s.rejects("basics.emptyBlock", "block 'entry': empty block", m)
}

private fun basicsNonBoolBranch(s: Suite) {
    val m = IrModule()
    val f = addFun(m, "f", "void", "a:i32", "")
    addBlock(f, "entry").add(IrBr("a", "x", "x"))
    addBlock(f, "x").add(retVoid())
    s.rejects("basics.nonBoolBranch", "branch condition %a has type i32, expected bool", m)
}

private fun basicsCallArgType(s: Suite) {
    val m = IrModule()
    val g = addBlock(addFun(m, "g", "i32", "x:f64", "r:i32"), "entry")
    g.add(ret("r"))
    val e = addBlock(addFun(m, "f", "i32", "a:i32", ""), "entry")
    e.add(call("a", "g", "f64", "a"))
    e.add(ret("a"))
    s.rejects("basics.callArgType", "argument 1 %a has type i32, expected f64", m)
}

private fun basicsCallResultType(s: Suite) {
    val m = IrModule()
    val g = addBlock(addFun(m, "g", "i64", "", "r:i64"), "entry")
    g.add(ret("r"))
    val e = addBlock(addFun(m, "f", "i32", "a:i32", ""), "entry")
    e.add(call("a", "g", "", ""))
    e.add(ret("a"))
    s.rejects("basics.callResultType", "call result %a has type i32, expected i64", m)
}

private fun basicsCallVoidResult(s: Suite) {
    val m = IrModule()
    addBlock(addFun(m, "g", "void", "", ""), "entry").add(retVoid())
    val e = addBlock(addFun(m, "f", "i32", "a:i32", ""), "entry")
    e.add(call("a", "g", "", ""))
    e.add(ret("a"))
    s.rejects("basics.callVoidResult", "'g' returns void", m)
}

private fun basicsReturnTypeMismatch(s: Suite) {
    val m = IrModule()
    val e = addBlock(addFun(m, "f", "i64", "a:i32", ""), "entry")
    e.add(ret("a"))
    s.rejects("basics.returnTypeMismatch", "return value %a has type i32, expected i64", m)
}

private fun basicsVoidReturnsValue(s: Suite) {
    val m = IrModule()
    val e = addBlock(addFun(m, "f", "void", "a:i32", ""), "entry")
    e.add(ret("a"))
    s.rejects("basics.voidReturnsValue", "void function cannot return a value", m)
}

private fun basicsMissingReturnValue(s: Suite) {
    val m = IrModule()
    val e = addBlock(addFun(m, "f", "i32", "a:i32", ""), "entry")
    e.add(retVoid())
    s.rejects("basics.missingReturnValue", "missing return value of type i32", m)
}

private fun basicsMovBetweenTypes(s: Suite) {
    val m = IrModule()
    val e = addBlock(addFun(m, "f", "void", "a:i32; b:f64", ""), "entry")
    e.add(mov("a", "b"))
    e.add(retVoid())
    s.rejects("basics.movBetweenTypes", "mov between different types (i32 <- f64)", m)
}

private fun basicsConversionOperand(s: Suite) {
    val m = IrModule()
    val e = addBlock(addFun(m, "f", "i64", "a:i32", "w:i64"), "entry")
    e.add(IrUnary("w", irOpInfo("i64.to.f64"), "a"))
    e.add(ret("w"))
    s.rejects("basics.conversionOperand", "destination %w has type i64, expected f64", m)
}

// The old builder test: a function whose add and jmp are corrupted after
// loading (the builder cannot express out-of-range operands), a duplicate `f`,
// and a call to an undeclared function in the duplicate.
private fun builderModule(): ImgImage {
    val m = IrModule()
    val f0 = addFun(m, "f", "void", "", "x:i32")
    val e0 = addBlock(f0, "entry")
    e0.add(bin("x", "add.i32", "x", "x"))
    e0.add(IrJmp("entry"))
    val f1 = addFun(m, "f", "void", "", "x:i32")
    val e1 = addBlock(f1, "entry")
    e1.add(call("", "nope", "", ""))
    e1.add(bin("x", "add.i32", "x", "x"))
    e1.add(IrJmp("entry"))
    val img = loadModule(m)
    // Second operand register index 77 (no such register).
    patchBuilderOperand(img, 0, 0, 0, 77)
    patchBuilderOperand(img, 1, 0, 1, 77)
    // Jump to block index 9 (no such block).
    patchBuilderTarget(img, 0, 0, 1, 9)
    patchBuilderTarget(img, 1, 0, 2, 9)
    return img
}

private fun patchBuilderOperand(img: ImgImage, fn: Int, block: Int, index: Int, reg: Int) {
    val old = img.functions[fn].blocks[block].instrs[index]
    patchInstr(img, fn, block, index, ImgInstr(old.op, old.mod, old.info, old.dst, old.a, reg, old.c, old.imm, old.immB))
}

private fun patchBuilderTarget(img: ImgImage, fn: Int, block: Int, index: Int, target: Int) {
    val old = img.functions[fn].blocks[block].instrs[index]
    patchInstr(img, fn, block, index, ImgInstr(old.op, old.mod, old.info, old.dst, old.a, target, old.c, old.imm, old.immB))
}

private fun basicsBuilderCorruptImage(s: Suite) {
    s.rejectsImage("basics.builderCorruptImage", "second operand register index 77 out of range", builderModule())
    s.also("target block index 9 out of range")
    s.also("duplicate function 'f'")
    s.also("unresolved call to 'nope'")
}

// --- rejections from compiler_image_verifier.cpp -------------------------------
private fun addStruct(m: IrModule, name: String, size: Int, align: Int): IrStruct {
    val st = IrStruct(name, size, align)
    m.structs.add(st)
    return st
}

private fun addStructField(st: IrStruct, name: String, type: String, offset: Int) {
    st.fields.add(IrStructField(name, ty(type), offset))
}

private fun addGlobal(m: IrModule, name: String, type: String) {
    m.globals.add(IrGlobal(name, ty(type), null))
}

private fun basicsUnknownEntry(s: Suite) {
    val m = IrModule()
    m.entry = declTarget("missing_entry", "")
    s.rejects("basics.unknownEntry", "unknown entry function 'missing_entry[]'", m)
}

private fun basicsDuplicateGlobal(s: Suite) {
    val m = IrModule()
    addGlobal(m, "g", "i32")
    addGlobal(m, "g", "i32")
    s.rejects("basics.duplicateGlobal", "duplicate global 'g'", m)
}

private fun basicsWideGlobalType(s: Suite) {
    val m = IrModule()
    addGlobal(m, "g", "struct<S>")
    s.rejects("basics.wideGlobalType", "global 'g' has type struct<S>", m)
}

private fun basicsUnknownGlobalInit(s: Suite) {
    val m = IrModule()
    m.globals.add(IrGlobal("g", ty("i32"), declTarget("nope", "")))
    s.rejects("basics.unknownGlobalInit", "unknown initializer function 'nope[]'", m)
}

private fun basicsDuplicateStruct(s: Suite) {
    val m = IrModule()
    addStructField(addStruct(m, "S", 4, 4), "x", "i32", 0)
    addStructField(addStruct(m, "S", 4, 4), "x", "i32", 0)
    s.rejects("basics.duplicateStruct", "duplicate struct 'S'", m)
}

private fun basicsStructCycle(s: Suite) {
    val m = IrModule()
    addStructField(addStruct(m, "A", 4, 4), "b", "struct<B>", 0)
    addStructField(addStruct(m, "B", 4, 4), "a", "struct<A>", 0)
    s.rejects("basics.structCycle", "cannot contain itself", m)
}

private fun basicsStructSizeNotMultiple(s: Suite) {
    val m = IrModule()
    addStructField(addStruct(m, "S", 6, 4), "x", "i32", 0)
    s.rejects("basics.structSizeNotMultiple", "is not a multiple of alignment", m)
}

private fun basicsStructFieldPastSize(s: Suite) {
    val m = IrModule()
    addStructField(addStruct(m, "S", 4, 4), "x", "i64", 0)
    s.rejects("basics.structFieldPastSize", "past the size 4", m)
}

private fun basicsStructBadEquals(s: Suite) {
    val m = IrModule()
    val f = addFun(m, "bad_eq", "bool", "a:i32", "r:bool")
    val e = addBlock(f, "entry")
    e.add(IrConst("r", irOpInfo("const.bool"), IrBoolImm(true)))
    e.add(ret("r"))
    val st = addStruct(m, "S", 4, 4)
    addStructField(st, "x", "i32", 0)
    st.equals = declTarget("bad_eq", "i32")
    s.rejects("basics.structBadEquals", "equals", m)
}

private fun basicsDuplicateClass(s: Suite) {
    val m = IrModule()
    addClass(m, "C", "")
    addClass(m, "C", "")
    s.rejects("basics.duplicateClass", "duplicate class 'C'", m)
}

// Classes are concrete and final: a superclass, an override and a method of its own are all rejected.
private fun basicsClassSuperclass(s: Suite) {
    val m = IrModule()
    addClass(m, "A", "B")
    addClass(m, "B", "")
    s.rejects("basics.classSuperclass", "class 'A' cannot have a superclass ('B'); use traits", m)
}

private fun basicsClassOverride(s: Suite) {
    val m = IrModule()
    val i = addInterface(m, "I")
    addVirtual(i, "foo", "", "void", "")
    val c = addClass(m, "C", "")
    c.overrides.add(IrOverride("I", "foo", IrSignature(noTypes()), declTarget("C.foo", "ref<C>")))
    s.rejects("basics.classOverride", "class 'C' cannot have overrides", m)
}

private fun basicsClassVirtualMethod(s: Suite) {
    val m = IrModule()
    val c = addClass(m, "C", "")
    addVirtual(c, "foo", "", "void", "C.foo")
    addBlock(addFun(m, "C.foo", "void", "self:ref<C>", ""), "entry").add(retVoid())
    s.rejects("basics.classVirtualMethod", "class 'C' cannot declare virtual methods; only a trait can", m)
}

private fun basicsInterfaceSuperclass(s: Suite) {
    val m = IrModule()
    val i = IrClass("I", true, false, IrQualName("A", noTypes()))
    m.classes.add(i)
    addClass(m, "A", "")
    s.rejects("basics.interfaceSuperclass", "interface 'I' cannot have a superclass ('A'); use traits", m)
}

private fun basicsMissingInterfaceMethod(s: Suite) {
    val m = IrModule()
    val i = addInterface(m, "I")
    addVirtual(i, "foo", "", "void", "")
    val c = addClass(m, "C", "")
    c.ifaceImpls.add(IrIfaceImpl(IrQualName("I", noTypes())))
    s.rejects("basics.missingInterfaceMethod", "is unimplemented on concrete class", m)
}

private fun basicsBadImplReturn(s: Suite) {
    val m = IrModule()
    val p = addInterface(m, "P")
    addVirtual(p, "foo", "", "i32", "")
    val c = addClass(m, "C", "")
    val ii = IrIfaceImpl(IrQualName("P", noTypes()))
    ii.entries.add(IrIfaceEntry("foo", IrSignature(noTypes()), declTarget("C.foo", "ref<C>")))
    c.ifaceImpls.add(ii)
    val cf = addBlock(addFun(m, "C.foo", "i64", "self:ref<C>", "r:i64"), "entry")
    cf.add(constInt("r", "const.i64", 2L))
    cf.add(ret("r"))
    s.rejects("basics.badImplReturn", "return", m)
}

private fun basicsAbstractInstantiation(s: Suite) {
    val m = IrModule()
    m.classes.add(IrClass("A", false, true, null))
    val e = addBlock(addFun(m, "f", "void", "", "a:ref<A>"), "entry")
    e.add(newObject("a", "A"))
    e.add(retVoid())
    s.rejects("basics.abstractInstantiation", "cannot instantiate abstract class 'A'", m)
}

private fun basicsTypeArgViolatesBound(s: Suite) {
    val m = IrModule()
    addClass(m, "Base", "")
    val box = addClass(m, "Box", "")
    box.typeParams.add(IrTypeParam("T", ty("ref<Base>"), false))
    addBlock(addFun(m, "f", "void", "", "b:ref<Box<String>>"), "entry").add(retVoid())
    s.rejects("basics.typeArgViolatesBound", "is not within its bound ref<Base>", m)
}

private fun basicsInvalidJmpTarget(s: Suite) {
    val m = IrModule()
    addBlock(addFun(m, "f", "void", "", ""), "entry").add(IrJmp("entry"))
    val img = loadModule(m)
    patchBuilderTarget(img, 0, 0, 0, 99)
    s.rejectsImage("basics.invalidJmpTarget", "target block index 99 out of range", img)
}

private fun basicsDuplicateSwitchKey(s: Suite) {
    val m = IrModule()
    val f = addFun(m, "f", "void", "a:i32", "")
    val cases = ArrayList<IrSwitchCase>()
    cases.add(IrSwitchCase(1, "a"))
    cases.add(IrSwitchCase(1, "a"))
    addBlock(f, "entry").add(IrSwitch("a", "default", cases))
    addBlock(f, "a").add(retVoid())
    addBlock(f, "default").add(retVoid())
    s.rejects("basics.duplicateSwitchKey", "duplicate switch case key 1", m)
}

private fun basicsNonIntSwitch(s: Suite) {
    val m = IrModule()
    val f = addFun(m, "f", "void", "a:f64", "")
    val cases = ArrayList<IrSwitchCase>()
    cases.add(IrSwitchCase(1, "default"))
    addBlock(f, "entry").add(IrSwitch("a", "default", cases))
    addBlock(f, "default").add(retVoid())
    s.rejects("basics.nonIntSwitch", "switch scrutinee %a has type f64", m)
}

private fun basicsCallArgMismatch(s: Suite) {
    val m = IrModule()
    addBlock(addFun(m, "g", "i32", "x:f64", "r:i32"), "entry").add(ret("r"))
    val e = addBlock(addFun(m, "f", "i32", "a:i32", ""), "entry")
    e.add(call("a", "g", "f64", "a"))
    e.add(ret("a"))
    s.rejects("basics.callArgMismatch", "argument 1 %a has type i32, expected f64", m)
}

private fun basicsCallIfaceOnClass(s: Suite) {
    val m = IrModule()
    addClass(m, "A", "")
    val e = addBlock(addFun(m, "f", "void", "a:ref<A>", ""), "entry")
    e.add(callMember("", "call.iface", "A", "m", "", "a"))
    e.add(retVoid())
    s.rejects("basics.callIfaceOnClass", "'call.iface' cannot target class 'A'", m)
}

private fun basicsFieldLoadStorage(s: Suite) {
    val m = IrModule()
    val a = addClass(m, "A", "")
    addField(a, "x", "i64")
    val e = addBlock(addFun(m, "f", "i32", "a:ref<A>", "r:i32"), "entry")
    e.add(fieldLoad("r", "field.load.i32", "a", "A", "x"))
    e.add(ret("r"))
    s.rejects("basics.fieldLoadStorage", "field A.x has type i64, but 'field.load.i32' accesses i32", m)
}

private fun basicsArrayStoreImmutable(s: Suite) {
    val m = IrModule()
    val e = addBlock(addFun(m, "f", "void", "a:ref<ImmutableArray<i32>>", "v:i32"), "entry")
    e.add(constInt("v", "const.i32", 1L))
    e.add(IrStore(irOpInfo("array.store.i32"), "a", IrOperand.imm(IrIntImm(0L)), "v"))
    e.add(retVoid())
    s.rejects("basics.arrayStoreImmutable", "expected a mutable array", m)
}

private fun basicsRefLocalDst(s: Suite) {
    val m = IrModule()
    addStructField(addStruct(m, "S", 4, 4), "x", "i32", 0)
    val e = addBlock(addFun(m, "f", "void", "s:struct<S>", "p:byref<i32>"), "entry")
    e.add(IrUnary("p", irOpInfo("ref.local"), "s"))
    e.add(retVoid())
    s.rejects("basics.refLocalDst", "expected byref<struct<S>>", m)
}

private fun basicsClosureNewType(s: Suite) {
    val m = IrModule()
    val body = addBlock(addFun(m, "body", "i32", "env:ref; x:i32", ""), "entry")
    body.add(ret("x"))
    val e = addBlock(addFun(m, "f", "void", "", "fn:ref<fn<(i64) -> i32>>"), "entry")
    e.add(IrCall("fn", irOpInfo("closure.new"), declTarget("body", "ref; i32"), ArrayList<String>()))
    e.add(retVoid())
    s.rejects("basics.closureNewType", "expected ref<fn<(i32) -> i32>>", m)
}

private fun basicsCastDst(s: Suite) {
    val m = IrModule()
    addClass(m, "A", "")
    val e = addBlock(addFun(m, "f", "i32", "a:ref<A>", "r:i32"), "entry")
    e.add(IrTypeOp("r", irOpInfo("cast"), "a", ty("ref<A>")))
    e.add(ret("r"))
    s.rejects("basics.castDst", "destination %r has type i32, expected ref<A>", m)
}

private fun basicsGlobalLoadStorage(s: Suite) {
    val m = IrModule()
    addGlobal(m, "g", "i64")
    val e = addBlock(addFun(m, "f", "i32", "", "r:i32"), "entry")
    e.add(IrGlobalLoad("r", irOpInfo("global.load.i32"), "g"))
    e.add(ret("r"))
    s.rejects("basics.globalLoadStorage", "global 'g' has type i64, but 'global.load.i32' accesses i32", m)
}
