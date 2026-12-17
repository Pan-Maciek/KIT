// Verifier cases for immortal classes (`immortal N [init F]`, `const.obj`, `const.entries`; docs/internals/ir.md
// "Immortal classes").

import kit.collection.*
import kit.core.*

fun runImmortals(s: Suite) {
    immortalAccepts(s)
    immortalClassShapes(s)
    immortalInitSignatures(s)
    immortalNew(s)
    immortalOperands(s)
    immortalReadonly(s)
    immortalEnumStores(s)
    immortalInitCalls(s)
}

private fun addImmortal(m: IrModule, name: String, count: Int, init: String, param: String): IrClass {
    val c = addClass(m, name, "")
    c.immortalCount = count
    if (!init.isEmpty()) c.immortalInit = declTarget(init, param)
    return c
}

// Zero: ready at load time. One: a singleton with a readonly field. Op: three instances with a readonly field.
// Plain: a normal class.
private fun immortalModule(): IrModule {
    val m = IrModule()
    addImmortal(m, "Zero", 1, "", "")
    val one = addImmortal(m, "One", 1, "One::__init", "ref<One>")
    addReadonlyField(one, "x", "i32")
    addField(one, "y", "i32")
    val op = addImmortal(m, "Op", 3, "Op::__init", "ref<ImmutableArray<Op>>")
    addReadonlyField(op, "ordinal", "i32")
    addClass(m, "Plain", "")
    return m
}

private fun oneInit(m: IrModule, locals: String, body: ArrayList<IrInstr>) {
    val e = addBlock(addFun(m, "One::__init", "void", "this:ref<One>", locals), "entry")
    for (i in 0 until body.size()) e.add(body[i])
    e.add(retVoid())
}

private fun opInit(m: IrModule, locals: String, body: ArrayList<IrInstr>) {
    val e = addBlock(addFun(m, "Op::__init", "void", "entries:ref<ImmutableArray<Op>>", locals), "entry")
    for (i in 0 until body.size()) e.add(body[i])
    e.add(retVoid())
}

private fun storeX(obj: String): IrInstr = fieldStore("field.store.i32", obj, "One", "x", "v")

private fun plainOneBody(): ArrayList<IrInstr> {
    val b = ArrayList<IrInstr>()
    b.add(constInt("v", "const.i32", 1L))
    b.add(storeX("this"))
    return b
}

// Both initializers in their plainest valid form.
private fun addInits(m: IrModule) {
    oneInit(m, "v:i32", plainOneBody())
    opInit(m, "", ArrayList<IrInstr>())
}

private fun immortalAccepts(s: Suite) {
    val m = immortalModule()
    addInits(m)
    addInterface(m, "Any")
    val e = addBlock(addFun(m, "f", "i32", "",
        "z:ref<Zero>; o:ref<One?>; a:ref<Op>; es:ref<ImmutableArray<Op>>; ro:ref<ReadOnlyArray<Op>>; any:ref<Any>; n:i32"), "entry")
    e.add(IrConstObj("z", IrQualName("Zero", noTypes()), 0))
    e.add(IrConstObj("o", IrQualName("One", noTypes()), 0))
    e.add(IrConstObj("a", IrQualName("Op", noTypes()), 2))
    e.add(IrConstEntries("es", IrQualName("Op", noTypes())))
    e.add(IrConstEntries("ro", IrQualName("Op", noTypes())))
    e.add(IrConstEntries("any", IrQualName("Op", noTypes())))
    e.add(IrUnary("n", irOpInfo("array.len"), "es"))
    e.add(ret("n"))
    s.accepts("immortal.accepts", m)
}

private fun immortalClassShapes(s: Suite) {
    var m = IrModule()
    val i = addInterface(m, "I")
    i.immortalCount = 1
    s.rejects("immortal.interface", "immortal class 'I' must be a concrete class", m)

    m = IrModule()
    val g = addImmortal(m, "G", 1, "", "")
    g.typeParams.add(IrTypeParam("T", null, false))
    s.rejects("immortal.generic", "immortal class 'G' cannot be generic", m)

    m = IrModule()
    val b = addImmortal(m, "B", 1, "", "")
    val arr = IrField("data", ty("ref<Array<i32>>"), false)
    arr.inlineArray = true
    b.fields.add(arr)
    s.rejects("immortal.inlineArray", "immortal class 'B' cannot have an inline array", m)

    m = IrModule()
    addInterface(m, "Any")
    val x = addImmortal(m, "X", 1, "", "")
    addField(x, "v", "i32")
    x.boxOf = ty("i32")
    x.boxField = "v"
    x.ifaceImpls.add(IrIfaceImpl(IrQualName("Any", noTypes())))
    s.rejects("immortal.box", "immortal class 'X' cannot be a box", m)
}

private fun badInit(s: Suite, name: String, count: Int, params: String, ret: String, needle: String) {
    val m = IrModule()
    val types = if (params.isEmpty()) "" else params.substring(params.indexOf(":") + 1, params.length)
    addImmortal(m, "C", count, "C::__init", types)
    val f = addFun(m, "C::__init", ret, params, "r:i32")
    val e = addBlock(f, "entry")
    if (ret == "void") e.add(retVoid()) else e.add(IrRet("r"))
    s.rejects("immortal.$name", needle, m)
}

private fun immortalInitSignatures(s: Suite) {
    val m = IrModule()
    addImmortal(m, "C", 1, "nope", "ref<C>")
    s.rejects("immortal.unknownInit", "unknown initializer function 'nope", m)

    badInit(s, "initNoParam", 1, "", "void", "must be a non-generic function taking ref<C>")
    badInit(s, "initNullableParam", 1, "this:ref<C?>", "void", "must be a non-generic function taking ref<C>")
    badInit(s, "initResult", 1, "this:ref<C>", "i32", "must be a non-generic function taking ref<C>")
    badInit(s, "enumInitTakesInstance", 2, "this:ref<C>", "void", "taking ref<ImmutableArray<C>>")
    badInit(s, "singletonInitTakesArray", 1, "es:ref<ImmutableArray<C>>", "void", "taking ref<C>")
}

private fun immortalOne(s: Suite, name: String, regs: String, instr: IrInstr, needle: String) {
    val m = immortalModule()
    addInits(m)
    val e = addBlock(addFun(m, "f", "void", "", regs), "entry")
    e.add(instr)
    e.add(retVoid())
    s.rejects("immortal.$name", needle, m)
}

private fun immortalNew(s: Suite) {
    immortalOne(s, "new", "o:ref<One>", newObject("o", "One"), "cannot instantiate immortal class 'One'")
    immortalOne(s, "newEnum", "o:ref<Op>", newObject("o", "Op"), "cannot instantiate immortal class 'Op'")
    immortalOne(s, "newInline", "o:ref<Zero>; n:i32", IrUnary("o", irOpInfo("new.inline"), "n"), "expected a class with an inline array")
}

private fun immortalOperands(s: Suite) {
    immortalOne(s, "objOfPlain", "o:ref<Plain>", IrConstObj("o", IrQualName("Plain", noTypes()), 0),
        "'const.obj' needs an immortal class")
    immortalOne(s, "entriesOfPlain", "o:ref<ImmutableArray<Plain>>", IrConstEntries("o", IrQualName("Plain", noTypes())),
        "'const.entries' needs an immortal class")
    immortalOne(s, "indexOutOfRange", "o:ref<Op>", IrConstObj("o", IrQualName("Op", noTypes()), 3),
        "of instance 3, but 'Op' has 3")
    val args = ArrayList<IrType>()
    args.add(ty("i32"))
    immortalOne(s, "typeArgs", "o:ref<Zero>", IrConstObj("o", IrQualName("Zero", args), 0), "it takes 0")
    immortalOne(s, "objDestination", "o:ref<One>", IrConstObj("o", IrQualName("Zero", noTypes()), 0), "expected ref<Zero>")
    immortalOne(s, "entriesDestination", "o:ref<Array<Op>>", IrConstEntries("o", IrQualName("Op", noTypes())),
        "expected ref<ImmutableArray<Op>>")
}

private fun oneCase(s: Suite, name: String, locals: String, body: ArrayList<IrInstr>, needle: String) {
    val m = immortalModule()
    oneInit(m, locals, body)
    opInit(m, "", ArrayList<IrInstr>())
    s.rejects("immortal.$name", needle, m)
}

private fun immortalReadonly(s: Suite) {
    oneCase(s, "readonlyMissing", "", ArrayList<IrInstr>(), "is returned from its initializer before its readonly field(s) are stored: x")

    var b = plainOneBody()
    b.add(storeX("this"))
    oneCase(s, "readonlyTwice", "v:i32", b, "may already have been stored")

    b = ArrayList<IrInstr>()
    b.add(mov("t", "this"))
    b.add(constInt("v", "const.i32", 1L))
    b.add(storeX("this"))
    oneCase(s, "readonlyEscapes", "v:i32; t:ref<One>", b, "escapes before its readonly field(s) are stored: x")

    b = plainOneBody()
    b.add(mov("t", "this"))
    b.add(storeX("t"))
    oneCase(s, "readonlyAlias", "v:i32; t:ref<One>", b, "field One.x is readonly")

    b = ArrayList<IrInstr>()
    b.add(IrConstObj("this", IrQualName("One", noTypes()), 0))
    oneCase(s, "receiverAssigned", "v:i32", b, "cannot assign its receiver")

    var m = immortalModule()
    addInits(m)
    var e = addBlock(addFun(m, "poke", "void", "o:ref<One>", "v:i32"), "entry")
    e.add(constInt("v", "const.i32", 2L))
    e.add(storeX("o"))
    e.add(retVoid())
    s.rejects("immortal.readonlyOutsideInit", "field One.x is readonly", m)

    m = immortalModule()
    addInits(m)
    e = addBlock(addFun(m, "poke", "void", "", "o:ref<One>; v:i32"), "entry")
    e.add(constInt("v", "const.i32", 2L))
    e.add(IrConstObj("o", IrQualName("One", noTypes()), 0))
    e.add(storeX("o"))
    e.add(retVoid())
    s.rejects("immortal.readonlyOnConstObj", "field One.x is readonly", m)
}

private fun entryStore(): IrInstr = fieldStore("field.store.i32", "e", "Op", "ordinal", "v")

private fun immortalEnumStores(s: Suite) {
    var m = immortalModule()
    oneInit(m, "v:i32", plainOneBody())
    var b = ArrayList<IrInstr>()
    b.add(constInt("v", "const.i32", 0L))
    b.add(IrBinary("e", irOpInfo("array.load.ref"), "entries", IrOperand.imm(IrIntImm(0L))))
    b.add(entryStore())
    opInit(m, "e:ref<Op>; v:i32", b)
    s.accepts("immortal.enumEntryStore", m)

    m = immortalModule()
    oneInit(m, "v:i32", plainOneBody())
    b = ArrayList<IrInstr>()
    b.add(constInt("v", "const.i32", 0L))
    b.add(IrConstObj("e", IrQualName("Op", noTypes()), 0))
    b.add(entryStore())
    opInit(m, "e:ref<Op>; v:i32", b)
    s.rejects("immortal.enumStoreNotAnEntry", "field Op.ordinal is readonly", m)
}

private fun immortalInitCalls(s: Suite) {
    val m = immortalModule()
    addInits(m)
    val e = addBlock(addFun(m, "f", "void", "o:ref<One>", ""), "entry")
    e.add(call("", "One::__init", "ref<One>", "o"))
    e.add(retVoid())
    s.rejects("immortal.initCalled", "only the runtime calls it", m)
}
