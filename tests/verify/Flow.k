// Verifier cases for integer types, array kinds, readonly fields, trap, invalid
// modifiers, constant pool indices and switch (translated from the old C++
// ir_verifier tests). Raw-instruction corruptions are made on the decoded image.

import kit.collection.*
import kit.core.*

fun runFlow(s: Suite) {
    flowIntegerTypesValid(s)
    flowIntegerTypesMovCharI32(s)
    flowIntegerTypesMovI32U32(s)
    flowIntegerTypesConstChar(s)
    flowIntegerTypesMovI8U8(s)
    flowIntegerTypesArrayStoreChar(s)
    flowIntegerTypesArrayLoadI8(s)
    flowIntegerTypesArrayNewU8(s)

    flowArrayKindsValid(s)
    flowArrayStoreImmutable(s)
    flowArrayStoreReadonly(s)
    flowArrayNewImmutable(s)
    flowArrayFreezeReadonly(s)
    flowArrayFreezeImmutableSource(s)
    flowArrayFreezeIntoSelf(s)
    flowMovArrayFromImmutable(s)
    flowMovImmutableFromArray(s)
    flowMovArrayFromReadonly(s)
    flowMovReadonlyWidth(s)

    flowReadonlyStoreInConstructorAccepted(s)
    flowReadonlyStoreOutsideConstructor(s)
    flowReadonlyStoreToOtherObjectParam(s)
    flowReadonlyStoreToOtherObjectMov(s)

    flowCtorFreshAccepted(s)
    flowCtorBranchesAccepted(s)
    flowCtorLoopReallocAccepted(s)
    flowCtorEscapeBeforeStores(s)
    flowCtorEscapeOneBranch(s)
    flowCtorDuplicateStore(s)
    flowCtorDuplicateStoreInLoop(s)
    flowCtorStoreAfterEscape(s)
    flowCtorStoreThroughAlias(s)
    flowCtorStoreOnParameter(s)
    flowCtorStoreOnMixedRegister(s)
    flowCtorStoreBeforeAllocation(s)
    flowCtorSelfEscape(s)
    flowCtorManyFields(s)
    flowCtorEscapeInHandler(s)
    flowCtorEscapeInTryCall(s)
    flowCtorInlineFillAccepted(s)
    flowCtorInlineStoreAfterEscape(s)
    flowCtorInlineStoreOnParameter(s)

    flowTrapValid(s)
    flowTrapMidBlock(s)
    flowTrapHasDestination(s)
    flowTrapStringIndex(s)

    flowInvalidModifierAdd(s)
    flowInvalidModifierConst(s)

    flowConstPoolConstI64(s)
    flowConstPoolConstF64(s)
    flowConstPoolAddI64(s)
    flowConstPoolAddU64(s)
    flowConstPoolLtF64(s)

    flowSwitchScrutineeI32(s)
    flowSwitchScrutineeU32(s)
    flowSwitchScrutineeChar(s)
    flowSwitchScrutineeI8(s)
    flowSwitchScrutineeU8(s)
    flowSwitchScrutineeI16(s)
    flowSwitchScrutineeU16(s)
    flowSwitchEmptyCases(s)
    flowSwitchDuplicateKey(s)
    flowSwitchScrutineeF64(s)
    flowSwitchScrutineeRef(s)
    flowSwitchScrutineeBool(s)
    flowSwitchScrutineeTypeParam(s)
    flowSwitchDefiniteAssignment(s)
    flowSwitchStructural(s)
}

// ---- helpers ----------------------------------------------------------------

// A function's image instruction with one field replaced.
private fun flowWithDst(i: ImgInstr, dst: Int): ImgInstr =
    ImgInstr(i.op, i.mod, i.info, dst, i.a, i.b, i.c, i.imm, i.immB)

private fun flowWithMod(i: ImgInstr, mod: TypeKind): ImgInstr =
    ImgInstr(i.op, mod, i.info, i.dst, i.a, i.b, i.c, i.imm, i.immB)

private fun flowWithImm(i: ImgInstr, imm: Int): ImgInstr =
    ImgInstr(i.op, i.mod, i.info, i.dst, i.a, i.b, i.c, imm, i.immB)

// Entry block of a void function with no parameters and the given registers.
private fun flowVoidEntry(m: IrModule, regsText: String): IrBlock =
    addBlock(addFun(m, "f", "void", "", regsText), "entry")

// ---- integer types ----------------------------------------------------------

private fun flowIntegerTypesValid(s: Suite) {
    val m = IrModule()
    val e = flowVoidEntry(m, "c:char; i:i32; u:u32; b:u8; s:i16")
    e.add(mov("i", "c"))
    e.add(mov("u", "c"))
    e.add(mov("s", "b"))
    e.add(bin("i", "add.i32", "c", "b"))
    e.add(retVoid())
    s.accepts("flow.integerTypesValid", m)
}

private fun flowIntegerTypesMovCharI32(s: Suite) {
    val m = IrModule()
    val e = flowVoidEntry(m, "c:char; i:i32")
    e.add(mov("c", "i"))
    e.add(retVoid())
    s.rejects("flow.integerTypesMovCharI32", "mov between different types", m)
}

private fun flowIntegerTypesMovI32U32(s: Suite) {
    val m = IrModule()
    val e = flowVoidEntry(m, "i:i32; u:u32")
    e.add(mov("i", "u"))
    e.add(retVoid())
    s.rejects("flow.integerTypesMovI32U32", "mov between different types", m)
}

private fun flowIntegerTypesConstChar(s: Suite) {
    val m = IrModule()
    val e = flowVoidEntry(m, "c:char")
    e.add(constInt("c", "const.i32", 1L))
    e.add(retVoid())
    s.rejects("flow.integerTypesConstChar", "expected i32", m)
}

private fun flowIntegerTypesMovI8U8(s: Suite) {
    val m = IrModule()
    val e = flowVoidEntry(m, "b:i8; u:u8")
    e.add(mov("b", "u"))
    e.add(retVoid())
    s.rejects("flow.integerTypesMovI8U8", "mov between different types", m)
}

private fun flowIntegerTypesArrayStoreChar(s: Suite) {
    val m = IrModule()
    val f = addFun(m, "f", "void", "", "a:ref<Array<char>>; i:i32")
    val e = addBlock(f, "entry")
    e.add(IrUnary("a", irOpInfo("array.new.i32"), "i"))
    e.add(IrStore(irOpInfo("array.store.i32"), "a", IrOperand.imm(IrIntImm(0L)), "i"))
    e.add(retVoid())
    s.rejects("flow.integerTypesArrayStoreChar", "expected char", m)
}

private fun flowIntegerTypesArrayLoadI8(s: Suite) {
    val m = IrModule()
    val f = addFun(m, "f", "void", "", "a:ref<Array<i8>>; b:u8")
    val e = addBlock(f, "entry")
    e.add(IrUnary("a", irOpInfo("array.new.i8"), "b"))
    e.add(binImm("b", "array.load.i8", "a", 0L))
    e.add(retVoid())
    s.rejects("flow.integerTypesArrayLoadI8", "expected i8", m)
}

private fun flowIntegerTypesArrayNewU8(s: Suite) {
    val m = IrModule()
    val f = addFun(m, "f", "void", "", "a:ref<Array<i8>>; i:i32")
    val e = addBlock(f, "entry")
    e.add(IrUnary("a", irOpInfo("array.new.u8"), "i"))
    e.add(retVoid())
    s.rejects("flow.integerTypesArrayNewU8", "'array.new.u8' accesses u8", m)
}

// ---- array kinds ------------------------------------------------------------

private fun flowArrayKindsValid(s: Suite) {
    val m = IrModule()
    addInterface(m, "Any")
    val f = addFun(m, "f", "i32",
        "a:ref<Array<i32>>; b:ref<ImmutableArray<i32>>; c:ref<ReadOnlyArray<i32>>",
        "r:ref<ReadOnlyArray<i32>>; s:ref<ImmutableArray<i32>>; o:ref<Any>; x:i32")
    val e = addBlock(f, "entry")
    e.add(mov("r", "a"))
    e.add(mov("r", "b"))
    e.add(mov("r", "c"))
    e.add(IrUnary("s", irOpInfo("array.freeze"), "a"))
    e.add(mov("o", "c"))
    e.add(IrTypeOp("r", irOpInfo("cast"), "o", ty("ref<ReadOnlyArray<i32>>")))
    e.add(IrUnary("x", irOpInfo("array.len"), "c"))
    e.add(binImm("x", "array.load.i32", "b", 0L))
    e.add(binImm("x", "array.load.i32", "c", 0L))
    e.add(ret("x"))
    s.accepts("flow.arrayKindsValid", m)
}

// The rejection module of the array-kind cases: one instruction after `x = const.i32 0`.
private fun flowArrayReject(s: Suite, name: String, needle: String, instr: IrInstr) {
    val m = IrModule()
    val f = addFun(m, "f", "i32",
        "a:ref<Array<i32>>; b:ref<ImmutableArray<i32>>; c:ref<ReadOnlyArray<i32>>; l:ref<ReadOnlyArray<i64>>",
        "x:i32")
    val e = addBlock(f, "entry")
    e.add(constInt("x", "const.i32", 0L))
    e.add(instr)
    e.add(ret("x"))
    s.rejects(name, needle, m)
}

private fun flowArrayStoreImmutable(s: Suite) {
    flowArrayReject(s, "flow.arrayStoreImmutable",
        "array operand %b has type ref<ImmutableArray<i32>>, expected a mutable array",
        IrStore(irOpInfo("array.store.i32"), "b", IrOperand.imm(IrIntImm(0L)), "x"))
}

private fun flowArrayStoreReadonly(s: Suite) {
    flowArrayReject(s, "flow.arrayStoreReadonly",
        "array operand %c has type ref<ReadOnlyArray<i32>>, expected a mutable array",
        IrStore(irOpInfo("array.store.i32"), "c", IrOperand.imm(IrIntImm(0L)), "x"))
}

private fun flowArrayNewImmutable(s: Suite) {
    flowArrayReject(s, "flow.arrayNewImmutable",
        "destination %b has type ref<ImmutableArray<i32>>, expected a mutable array",
        IrUnary("b", irOpInfo("array.new.i32"), "x"))
}

private fun flowArrayFreezeReadonly(s: Suite) {
    flowArrayReject(s, "flow.arrayFreezeReadonly",
        "operand %c has type ref<ReadOnlyArray<i32>>, expected a mutable array",
        IrUnary("b", irOpInfo("array.freeze"), "c"))
}

private fun flowArrayFreezeImmutableSource(s: Suite) {
    flowArrayReject(s, "flow.arrayFreezeImmutableSource",
        "operand %b has type ref<ImmutableArray<i32>>, expected a mutable array",
        IrUnary("c", irOpInfo("array.freeze"), "b"))
}

private fun flowArrayFreezeIntoSelf(s: Suite) {
    flowArrayReject(s, "flow.arrayFreezeIntoSelf",
        "destination %a has type ref<Array<i32>>, expected ref<ImmutableArray<i32>>",
        IrUnary("a", irOpInfo("array.freeze"), "a"))
}

private fun flowMovArrayFromImmutable(s: Suite) {
    flowArrayReject(s, "flow.movArrayFromImmutable",
        "mov between different types (ref<Array<i32>> <- ref<ImmutableArray<i32>>)",
        mov("a", "b"))
}

private fun flowMovImmutableFromArray(s: Suite) {
    flowArrayReject(s, "flow.movImmutableFromArray",
        "mov between different types (ref<ImmutableArray<i32>> <- ref<Array<i32>>)",
        mov("b", "a"))
}

private fun flowMovArrayFromReadonly(s: Suite) {
    flowArrayReject(s, "flow.movArrayFromReadonly",
        "mov between different types (ref<Array<i32>> <- ref<ReadOnlyArray<i32>>)",
        mov("a", "c"))
}

private fun flowMovReadonlyWidth(s: Suite) {
    flowArrayReject(s, "flow.movReadonlyWidth",
        "mov between different types (ref<ReadOnlyArray<i32>> <- ref<ReadOnlyArray<i64>>)",
        mov("c", "l"))
}

// ---- readonly fields --------------------------------------------------------

// class A { readonly x; y } and its legacy constructor `A::init` (the primary-constructor path).
private fun flowReadonlyClasses(m: IrModule) {
    val a = addClass(m, "A", "")
    addReadonlyField(a, "x", "i32")
    addField(a, "y", "i32")

    val aInit = addFun(m, "A::init", "ref<A>", "v:i32", "this:ref<A>")
    val aInitEntry = addBlock(aInit, "entry")
    aInitEntry.add(newObject("this", "A"))
    aInitEntry.add(fieldStore("field.store.i32", "this", "A", "x", "v"))
    aInitEntry.add(ret("this"))
}

private fun flowReadonlyStoreInConstructorAccepted(s: Suite) {
    val m = IrModule()
    flowReadonlyClasses(m)
    val e = addBlock(addFun(m, "f", "void", "a:ref<A>; v:i32", ""), "entry")
    e.add(fieldStore("field.store.i32", "a", "A", "y", "v"))
    e.add(retVoid())
    s.accepts("flow.readonlyStoreInConstructorAccepted", m)
}

private fun flowReadonlyStoreOutsideConstructor(s: Suite) {
    val m = IrModule()
    flowReadonlyClasses(m)
    val e = addBlock(addFun(m, "f", "void", "a:ref<A>; v:i32", ""), "entry")
    e.add(fieldStore("field.store.i32", "a", "A", "x", "v"))
    e.add(retVoid())
    s.rejects("flow.readonlyStoreOutsideConstructor", "field A.x is readonly", m)
}

// A constructor may only write the object it constructs: a parameter is another object.
private fun flowReadonlyStoreToOtherObjectParam(s: Suite) {
    val m = IrModule()
    val a = addClass(m, "A", "")
    addReadonlyField(a, "x", "i32")
    val initFn = addFun(m, "A::init", "ref<A>", "other:ref<A>; v:i32", "this:ref<A>")
    val initEntry = addBlock(initFn, "entry")
    initEntry.add(newObject("this", "A"))
    initEntry.add(fieldStore("field.store.i32", "other", "A", "x", "v"))
    initEntry.add(ret("this"))
    s.rejects("flow.readonlyStoreToOtherObjectParam", "field A.x is readonly", m)
}

private fun flowReadonlyStoreToOtherObjectMov(s: Suite) {
    val m = IrModule()
    val a = addClass(m, "A", "")
    addReadonlyField(a, "x", "i32")
    val initFn = addFun(m, "A::init", "ref<A>", "other:ref<A>; v:i32", "this:ref<A>")
    val initEntry = addBlock(initFn, "entry")
    initEntry.add(newObject("this", "A"))
    initEntry.add(mov("this", "other"))
    initEntry.add(fieldStore("field.store.i32", "this", "A", "x", "v"))
    initEntry.add(ret("this"))
    s.rejects("flow.readonlyStoreToOtherObjectMov", "field A.x is readonly", m)
}

// ---- structural construction proof ------------------------------------------
// Outside `C::init`, a readonly field is stored on a register whose every write is `new C`, once, and
// before the object escapes; the object escapes (any other use) only when every readonly field is stored.

// class A { readonly x; y; readonly z }, `sink(a)`, and the fallible `fsink(a)`.
private fun flowCtorModule(): IrModule {
    val m = IrModule()
    val a = addClass(m, "A", "")
    addReadonlyField(a, "x", "i32")
    addField(a, "y", "i32")
    addReadonlyField(a, "z", "i32")
    addBlock(addFun(m, "sink", "void", "a:ref<A>", ""), "entry").add(retVoid())
    val fs = addFun(m, "fsink", "void", "a:ref<A>", "")
    fs.fallible = true
    addBlock(fs, "entry").add(retVoid())
    return m
}

// `field.store.i32 %reg, A::f, %v` for each field of "x; y; z"-style `fields`.
private fun flowCtorStores(b: IrBlock, reg: String, fields: String) {
    for (f in items(fields)) b.add(fieldStore("field.store.i32", reg, "A", f, "v"))
}

// `fun name(v: i32, c: bool, n: i32): ref<A>` with the entry block; `locals` are its registers.
private fun flowCtorFun(m: IrModule, name: String, locals: String): IrFunction =
    addFun(m, name, "ref<A>", "v:i32; c:bool; n:i32", locals)

private fun flowCtorFreshAccepted(s: Suite) {
    val m = flowCtorModule()
    // A constructor function: allocate, store every readonly field once (between mutable stores), return.
    val of = flowCtorFun(m, "A::of", "a:ref<A>")
    val e = addBlock(of, "entry")
    e.add(newObject("a", "A"))
    e.add(fieldStore("field.store.i32", "a", "A", "y", "v"))
    flowCtorStores(e, "a", "x")
    e.add(fieldStore("field.store.i32", "a", "A", "y", "n"))
    flowCtorStores(e, "a", "z")
    e.add(ret("a"))
    // Passing it on is an escape; mutable fields stay writable afterwards.
    val main = addFun(m, "main", "void", "v:i32", "a:ref<A>")
    val me = addBlock(main, "entry")
    me.add(newObject("a", "A"))
    flowCtorStores(me, "a", "z; x")
    me.add(call("", "sink", "ref<A>", "a"))
    me.add(fieldStore("field.store.i32", "a", "A", "y", "v"))
    me.add(retVoid())
    s.accepts("flow.ctorFreshAccepted", m)
}

private fun flowCtorBranchesAccepted(s: Suite) {
    val m = flowCtorModule()
    val f = flowCtorFun(m, "A::pick", "a:ref<A>")
    val entry = addBlock(f, "entry")
    val t = addBlock(f, "then")
    val el = addBlock(f, "else")
    val done = addBlock(f, "done")
    entry.add(IrBr("c", "then", "else"))
    t.add(newObject("a", "A"))
    flowCtorStores(t, "a", "x; z")
    t.add(IrJmp("done"))
    el.add(newObject("a", "A"))
    flowCtorStores(el, "a", "z; y; x")
    el.add(IrJmp("done"))
    done.add(ret("a"))
    s.accepts("flow.ctorBranchesAccepted", m)
}

// Each iteration allocates a new object into the same register and initializes it.
private fun flowCtorLoopReallocAccepted(s: Suite) {
    val m = flowCtorModule()
    val f = addFun(m, "many", "void", "v:i32; n:i32", "a:ref<A>; i:i32; k:bool")
    val entry = addBlock(f, "entry")
    val loop = addBlock(f, "loop")
    val body = addBlock(f, "body")
    val done = addBlock(f, "done")
    entry.add(constInt("i", "const.i32", 0L))
    entry.add(IrJmp("loop"))
    loop.add(bin("k", "lt.i32", "i", "n"))
    loop.add(IrBr("k", "body", "done"))
    body.add(newObject("a", "A"))
    flowCtorStores(body, "a", "x; z")
    body.add(call("", "sink", "ref<A>", "a"))
    body.add(binImm("i", "add.i32", "i", 1L))
    body.add(IrJmp("loop"))
    done.add(retVoid())
    s.accepts("flow.ctorLoopReallocAccepted", m)
}

private fun flowCtorEscapeReject(s: Suite, name: String, needle: String, locals: String, body: ArrayList<IrInstr>) {
    val m = flowCtorModule()
    val e = addBlock(flowCtorFun(m, "A::bad", locals), "entry")
    for (i in 0 until body.size()) e.add(body[i])
    s.rejects(name, needle, m)
}

private fun flowCtorEscapeBeforeStores(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(newObject("a", "A"))
    flowCtorStoreList(b, "a", "x")
    b.add(ret("a"))
    flowCtorEscapeReject(s, "flow.ctorEscapeRet", "escapes before its readonly field(s) are stored: z", "a:ref<A>", b)

    val c = ArrayList<IrInstr>()
    c.add(newObject("a", "A"))
    c.add(call("", "sink", "ref<A>", "a"))
    flowCtorStoreList(c, "a", "x; z")
    c.add(ret("a"))
    flowCtorEscapeReject(s, "flow.ctorEscapeCall", "escapes before its readonly field(s) are stored: x, z", "a:ref<A>", c)

    val d = ArrayList<IrInstr>()
    d.add(newObject("a", "A"))
    d.add(mov("b", "a"))
    flowCtorStoreList(d, "a", "x; z")
    d.add(ret("b"))
    flowCtorEscapeReject(s, "flow.ctorEscapeMov", "escapes before its readonly field(s) are stored: x, z", "a:ref<A>; b:ref<A>", d)

    val g = ArrayList<IrInstr>()
    g.add(newObject("a", "A"))
    flowCtorStoreList(g, "a", "x")
    g.add(fieldLoad("l", "field.load.i32", "a", "A", "y"))
    flowCtorStoreList(g, "a", "z")
    g.add(ret("a"))
    flowCtorEscapeReject(s, "flow.ctorEscapeFieldLoad", "escapes before its readonly field(s) are stored: z", "a:ref<A>; l:i32", g)

    // Reading even a readonly field that is stored is a read of the object, which is not complete yet.
    val h = ArrayList<IrInstr>()
    h.add(newObject("a", "A"))
    flowCtorStoreList(h, "a", "x")
    h.add(fieldLoad("l", "field.load.i32", "a", "A", "x"))
    flowCtorStoreList(h, "a", "z")
    h.add(ret("a"))
    flowCtorEscapeReject(s, "flow.ctorReadBeforeComplete", "escapes before its readonly field(s) are stored: z", "a:ref<A>; l:i32", h)
}

private fun flowCtorStoreList(b: ArrayList<IrInstr>, reg: String, fields: String) {
    for (f in items(fields)) b.add(fieldStore("field.store.i32", reg, "A", f, "v"))
}

// One branch leaves `z` unstored: the merge has not definitely initialized it.
private fun flowCtorEscapeOneBranch(s: Suite) {
    val m = flowCtorModule()
    val f = flowCtorFun(m, "A::pick", "a:ref<A>")
    val entry = addBlock(f, "entry")
    val t = addBlock(f, "then")
    val el = addBlock(f, "else")
    val done = addBlock(f, "done")
    entry.add(IrBr("c", "then", "else"))
    t.add(newObject("a", "A"))
    flowCtorStores(t, "a", "x; z")
    t.add(IrJmp("done"))
    el.add(newObject("a", "A"))
    flowCtorStores(el, "a", "x")
    el.add(IrJmp("done"))
    done.add(ret("a"))
    s.rejects("flow.ctorEscapeOneBranch", "escapes before its readonly field(s) are stored: z", m)
}

private fun flowCtorDuplicateStore(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(newObject("a", "A"))
    flowCtorStoreList(b, "a", "x; z; x")
    b.add(ret("a"))
    flowCtorEscapeReject(s, "flow.ctorDuplicateStore", "field A.x is readonly: it may already have been stored", "a:ref<A>", b)
}

// A loop that stores into an object allocated before it stores more than once.
private fun flowCtorDuplicateStoreInLoop(s: Suite) {
    val m = flowCtorModule()
    val f = flowCtorFun(m, "A::loop", "a:ref<A>; i:i32; k:bool")
    val entry = addBlock(f, "entry")
    val loop = addBlock(f, "loop")
    val body = addBlock(f, "body")
    val done = addBlock(f, "done")
    entry.add(newObject("a", "A"))
    flowCtorStores(entry, "a", "x")
    entry.add(constInt("i", "const.i32", 0L))
    entry.add(IrJmp("loop"))
    loop.add(bin("k", "lt.i32", "i", "n"))
    loop.add(IrBr("k", "body", "done"))
    body.add(fieldStore("field.store.i32", "a", "A", "z", "v"))
    body.add(binImm("i", "add.i32", "i", 1L))
    body.add(IrJmp("loop"))
    done.add(ret("a"))
    s.rejects("flow.ctorDuplicateStoreInLoop", "field A.z is readonly: it may already have been stored", m)
}

private fun flowCtorStoreAfterEscape(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(newObject("a", "A"))
    flowCtorStoreList(b, "a", "x; z")
    b.add(call("", "sink", "ref<A>", "a"))
    flowCtorStoreList(b, "a", "x")
    b.add(ret("a"))
    flowCtorEscapeReject(s, "flow.ctorStoreAfterCall", "field A.x is readonly: it is stored after the object in %a escaped", "a:ref<A>", b)

    val c = ArrayList<IrInstr>()
    c.add(newObject("a", "A"))
    flowCtorStoreList(c, "a", "x; z")
    c.add(mov("b", "a"))
    flowCtorStoreList(c, "a", "z")
    c.add(ret("b"))
    flowCtorEscapeReject(s, "flow.ctorStoreAfterMov", "field A.z is readonly: it is stored after the object in %a escaped", "a:ref<A>; b:ref<A>", c)
}

// The alias is a different register: stores through it are not part of the construction.
private fun flowCtorStoreThroughAlias(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(newObject("a", "A"))
    b.add(mov("b", "a"))
    flowCtorStoreList(b, "b", "x")
    b.add(ret("a"))
    flowCtorEscapeReject(s, "flow.ctorStoreThroughAlias", "field A.x is readonly", "a:ref<A>; b:ref<A>", b)
}

private fun flowCtorStoreOnParameter(s: Suite) {
    val m = flowCtorModule()
    val f = addFun(m, "A::poke", "void", "this:ref<A>; v:i32", "")
    val e = addBlock(f, "entry")
    e.add(fieldStore("field.store.i32", "this", "A", "x", "v"))
    e.add(retVoid())
    s.rejects("flow.ctorStoreOnParameter", "field A.x is readonly", m)
}

// A register that is also written by something other than `new A` is not fresh.
private fun flowCtorStoreOnMixedRegister(s: Suite) {
    val m = flowCtorModule()
    val f = addFun(m, "A::mixed", "ref<A>", "v:i32; o:ref<A>; c:bool", "a:ref<A>")
    val entry = addBlock(f, "entry")
    val t = addBlock(f, "then")
    val el = addBlock(f, "else")
    val done = addBlock(f, "done")
    entry.add(IrBr("c", "then", "else"))
    t.add(newObject("a", "A"))
    t.add(IrJmp("done"))
    el.add(mov("a", "o"))
    el.add(IrJmp("done"))
    flowCtorStores(done, "a", "x; z")
    done.add(ret("a"))
    s.rejects("flow.ctorStoreOnMixedRegister", "field A.x is readonly", m)
}

// A block no path reaches starts with no live object: a store there needs its own `new`.
private fun flowCtorStoreBeforeAllocation(s: Suite) {
    val m = flowCtorModule()
    val f = addFun(m, "A::dead", "void", "v:i32", "a:ref<A>")
    addBlock(f, "entry").add(retVoid())
    val dead = addBlock(f, "dead")
    flowCtorStores(dead, "a", "x")
    dead.add(newObject("a", "A"))
    dead.add(retVoid())
    s.rejects("flow.ctorStoreBeforeAllocation", "%a does not hold an object allocated by 'new A' here", m)
}

// `field.store %a, N::self, %a`: the object escapes into itself before its other readonly fields exist.
private fun flowCtorSelfEscape(s: Suite) {
    val m = IrModule()
    val n = addClass(m, "N", "")
    addReadonlyField(n, "self", "ref<N>")
    addReadonlyField(n, "v", "i32")
    val f = addFun(m, "N::loop", "ref<N>", "v:i32", "a:ref<N>")
    val e = addBlock(f, "entry")
    e.add(newObject("a", "N"))
    e.add(fieldStore("field.store.i32", "a", "N", "v", "v"))
    e.add(fieldStore("field.store.ref", "a", "N", "self", "a"))
    e.add(ret("a"))
    s.rejects("flow.ctorSelfEscape", "the N object in %a escapes before its readonly field(s) are stored: self", m)
}

// The readonly field bitsets are not limited to 64 fields.
private fun flowCtorManyFields(s: Suite) {
    val full = IrModule()
    val partial = IrModule()
    for (k in 0 until 2) {
        val m = if (k == 0) full else partial
        val w = addClass(m, "W", "")
        for (i in 0 until 70) addReadonlyField(w, "f$i", "i32")
        val f = addFun(m, "W::of", "ref<W>", "v:i32", "a:ref<W>")
        val e = addBlock(f, "entry")
        e.add(newObject("a", "W"))
        val n = if (k == 0) 70 else 69
        for (i in 0 until n) e.add(fieldStore("field.store.i32", "a", "W", "f${n - 1 - i}", "v"))
        e.add(ret("a"))
    }
    s.accepts("flow.ctorManyFields", full)
    s.rejects("flow.ctorManyFieldsMissingLast", "escapes before its readonly field(s) are stored: f69", partial)
}

// A handler sees the object as at any point of the blocks it covers.
private fun flowCtorEscapeInHandler(s: Suite) {
    val m = flowCtorModule()
    addInterface(m, "Exception")
    val f = flowCtorFun(m, "A::guarded", "a:ref<A>; e:ref")
    val entry = addBlock(f, "entry")
    val body = addBlock(f, "body")
    val done = addBlock(f, "done")
    val catchBlock = addBlock(f, "catch")
    entry.add(newObject("a", "A"))
    flowCtorStores(entry, "a", "x")
    entry.add(IrJmp("body"))
    flowCtorStores(body, "a", "z")
    body.add(IrJmp("done"))
    done.add(ret("a"))
    catchBlock.add(ret("a"))
    f.handlers.add(IrHandler("Exception", "body", "body", "catch", "e"))
    s.rejects("flow.ctorEscapeInHandler", "escapes before its readonly field(s) are stored: z", m)
}

// A fallible call that takes the object is an escape on both of its edges.
private fun flowCtorEscapeInTryCall(s: Suite) {
    val m = flowCtorModule()
    val f = flowCtorFun(m, "A::tried", "a:ref<A>; e:ref")
    val entry = addBlock(f, "entry")
    val ok = addBlock(f, "ok")
    val bad = addBlock(f, "bad")
    entry.add(newObject("a", "A"))
    flowCtorStores(entry, "a", "x")
    entry.add(IrCall.tryCall(null, irOpInfo("call.try"), declTarget("fsink", "ref<A>"), items("a"), "ok", "e", "bad"))
    flowCtorStores(ok, "a", "z")
    ok.add(ret("a"))
    bad.add(ret("a"))
    s.rejects("flow.ctorEscapeInTryCall", "escapes before its readonly field(s) are stored: z", m)
}

// class Ibuf { tag; readonly inline data: ImmutableArray<i32> }
private fun flowInlineModule(): IrModule {
    val m = IrModule()
    val b = addClass(m, "Ibuf", "")
    addField(b, "tag", "i32")
    val d = IrField("data", ty("ref<ImmutableArray<i32>>"), true)
    d.inlineArray = true
    b.fields.add(d)
    addBlock(addFun(m, "sink", "void", "b:ref<Ibuf>", ""), "entry").add(retVoid())
    return m
}

// A fill loop of `field.array.store` is allowed any number of times, until the object escapes.
private fun flowCtorInlineFillAccepted(s: Suite) {
    val m = flowInlineModule()
    val f = addFun(m, "Ibuf::of", "ref<Ibuf>", "n:i32; v:i32", "b:ref<Ibuf>; i:i32; k:bool; len:i32")
    val entry = addBlock(f, "entry")
    val loop = addBlock(f, "loop")
    val body = addBlock(f, "body")
    val done = addBlock(f, "done")
    entry.add(IrUnary("b", irOpInfo("new.inline"), "n"))
    entry.add(IrUnary("len", irOpInfo("field.array.len"), "b"))
    entry.add(fieldStore("field.store.i32", "b", "Ibuf", "tag", "len"))
    entry.add(constInt("i", "const.i32", 0L))
    entry.add(IrJmp("loop"))
    loop.add(bin("k", "lt.i32", "i", "n"))
    loop.add(IrBr("k", "body", "done"))
    body.add(IrStore(irOpInfo("field.array.store.i32"), "b", IrOperand.reg("i"), "v"))
    body.add(binImm("i", "add.i32", "i", 1L))
    body.add(IrJmp("loop"))
    done.add(ret("b"))
    s.accepts("flow.ctorInlineFillAccepted", m)
}

private fun flowCtorInlineStoreAfterEscape(s: Suite) {
    val m = flowInlineModule()
    val f = addFun(m, "Ibuf::bad", "ref<Ibuf>", "n:i32; v:i32", "b:ref<Ibuf>")
    val e = addBlock(f, "entry")
    e.add(IrUnary("b", irOpInfo("new.inline"), "n"))
    e.add(call("", "sink", "ref<Ibuf>", "b"))
    e.add(IrStore(irOpInfo("field.array.store.i32"), "b", IrOperand.imm(IrIntImm(0L)), "v"))
    e.add(ret("b"))
    s.rejects("flow.ctorInlineStoreAfterEscape", "inline array Ibuf.data is immutable: it is stored after the object in %b escaped", m)
}

private fun flowCtorInlineStoreOnParameter(s: Suite) {
    val m = flowInlineModule()
    val f = addFun(m, "Ibuf::poke", "void", "b:ref<Ibuf>; v:i32", "")
    val e = addBlock(f, "entry")
    e.add(IrStore(irOpInfo("field.array.store.i32"), "b", IrOperand.imm(IrIntImm(0L)), "v"))
    e.add(retVoid())
    s.rejects("flow.ctorInlineStoreOnParameter", "field Ibuf.data is readonly", m)
}

// ---- trap -------------------------------------------------------------------

private fun flowTrapValid(s: Suite) {
    val m = IrModule()
    val f = addFun(m, "f", "ref<String>", "c:bool", "s:ref<String>")
    val entry = addBlock(f, "entry")
    val ok = addBlock(f, "ok")
    val fail = addBlock(f, "fail")
    val done = addBlock(f, "done")
    entry.add(IrBr("c", "ok", "fail"))
    ok.add(IrConst("s", irOpInfo("const.str"), IrStrImm("good")))
    ok.add(IrJmp("done"))
    fail.add(IrTrap("bad path"))
    done.add(ret("s"))
    s.accepts("flow.trapValid", m)
}

private fun flowTrapMidBlock(s: Suite) {
    val m = IrModule()
    val e = addBlock(addFun(m, "f", "void", "", ""), "entry")
    e.add(IrTrap("boom"))
    e.add(retVoid())
    s.rejects("flow.trapMidBlock", "terminator in the middle of a block", m)
}

// A trap with a destination register: the builder has none, so the image is altered.
private fun flowTrapHasDestination(s: Suite) {
    val m = IrModule()
    val e = addBlock(addFun(m, "f", "void", "", "x:i32"), "entry")
    e.add(IrTrap("boom"))
    val img = loadModule(m)
    val old = img.functions[0].blocks[0].instrs[0]
    patchInstr(img, 0, 0, 0, flowWithDst(old, 0))
    s.rejectsImage("flow.trapHasDestination", "trap has no destination", img)
}

// A trap whose string index is out of range: the image is altered.
private fun flowTrapStringIndex(s: Suite) {
    val m = IrModule()
    val e = addBlock(addFun(m, "f", "void", "", ""), "entry")
    e.add(IrTrap("boom"))
    val img = loadModule(m)
    val old = img.functions[0].blocks[0].instrs[0]
    patchInstr(img, 0, 0, 0, flowWithImm(old, 99))
    s.rejectsImage("flow.trapStringIndex", "string literal index out of range", img)
}

// ---- invalid modifier -------------------------------------------------------

// A parameterized opcode needs one of its spellings as the modifier.
private fun flowInvalidModifierAdd(s: Suite) {
    val m = IrModule()
    val e = addBlock(addFun(m, "f", "void", "", "i:i32"), "entry")
    e.add(bin("i", "add.i32", "i", "i"))
    e.add(retVoid())
    val img = loadModule(m)
    val old = img.functions[0].blocks[0].instrs[0]
    patchInstr(img, 0, 0, 0, flowWithMod(old, TypeKind.Void))
    s.rejectsImage("flow.invalidModifierAdd", "invalid opcode modifier", img)
}

// A one-off opcode does not take a modifier.
private fun flowInvalidModifierConst(s: Suite) {
    val m = IrModule()
    val e = addBlock(addFun(m, "f", "void", "", "i:i32"), "entry")
    e.add(constInt("i", "const.i32", 1L))
    e.add(retVoid())
    val img = loadModule(m)
    val old = img.functions[0].blocks[0].instrs[0]
    patchInstr(img, 0, 0, 0, flowWithMod(old, TypeKind.I32))
    s.rejectsImage("flow.invalidModifierConst", "invalid opcode modifier", img)
}

// ---- constant pool ----------------------------------------------------------

// fun f(): i64 i, u64 u, f64 d, bool b, whose entry is `instr` and `ret`.
private fun flowPoolModule(instr: IrInstr): IrModule {
    val m = IrModule()
    val e = addBlock(addFun(m, "f", "void", "", "i:i64; u:u64; d:f64; b:bool"), "entry")
    e.add(instr)
    e.add(retVoid())
    return m
}

private fun flowPool(v: Long): ArrayList<Long> {
    val p = ArrayList<Long>()
    p.add(v)
    return p
}

// The first instruction's pool index becomes `imm` and the pool becomes `pool`.
private fun flowPoolReject(s: Suite, name: String, instr: IrInstr, pool: ArrayList<Long>, imm: Int) {
    val img = loadModule(flowPoolModule(instr))
    val fn = img.functions[0]
    val old = fn.blocks[0].instrs[0]
    patchInstr(img, 0, 0, 0, flowWithImm(old, imm))
    fn.consts.clear()
    for (v in pool) fn.consts.add(v)
    s.rejectsImage(name, "constant pool index out of range", img)
}

private fun flowConstPoolConstI64(s: Suite) {
    flowPoolReject(s, "flow.constPoolConstI64", constInt("i", "const.i64", 0L), ArrayList<Long>(), 0)
}

private fun flowConstPoolConstF64(s: Suite) {
    flowPoolReject(s, "flow.constPoolConstF64", IrConst("d", irOpInfo("const.f64"), IrF64Imm(0.0)), flowPool(0L), -1)
}

private fun flowConstPoolAddI64(s: Suite) {
    flowPoolReject(s, "flow.constPoolAddI64", binImm("i", "add.i64", "i", 1L), flowPool(42L), 1)
}

private fun flowConstPoolAddU64(s: Suite) {
    flowPoolReject(s, "flow.constPoolAddU64", binImm("u", "add.u64", "u", 0L), ArrayList<Long>(), 0)
}

private fun flowConstPoolLtF64(s: Suite) {
    flowPoolReject(s, "flow.constPoolLtF64",
        IrBinary("b", irOpInfo("lt.f64"), "d", IrOperand.imm(IrF64Imm(0.0))), flowPool(0L), 2)
}

// ---- switch -----------------------------------------------------------------

// Scrutinee types i32, u32, char, i8, u8, i16, u16; empty cases; shared targets.
private fun flowSwitchAccepts(s: Suite, name: String, typeText: String) {
    val m = IrModule()
    val f = addFun(m, "f", "i32", "x:$typeText", "r:i32")
    val entry = addBlock(f, "entry")
    val a = addBlock(f, "a")
    val b = addBlock(f, "b")
    val def = addBlock(f, "def")
    val cases = ArrayList<IrSwitchCase>()
    cases.add(IrSwitchCase(0, "a"))
    cases.add(IrSwitchCase(1, "a"))
    cases.add(IrSwitchCase(-1, "b"))
    entry.add(IrSwitch("x", "def", cases))
    a.add(constInt("r", "const.i32", 1L))
    a.add(ret("r"))
    b.add(constInt("r", "const.i32", 2L))
    b.add(ret("r"))
    def.add(constInt("r", "const.i32", 3L))
    def.add(ret("r"))
    s.accepts(name, m)
}

private fun flowSwitchScrutineeI32(s: Suite) { flowSwitchAccepts(s, "flow.switchScrutineeI32", "i32") }
private fun flowSwitchScrutineeU32(s: Suite) { flowSwitchAccepts(s, "flow.switchScrutineeU32", "u32") }
private fun flowSwitchScrutineeChar(s: Suite) { flowSwitchAccepts(s, "flow.switchScrutineeChar", "char") }
private fun flowSwitchScrutineeI8(s: Suite) { flowSwitchAccepts(s, "flow.switchScrutineeI8", "i8") }
private fun flowSwitchScrutineeU8(s: Suite) { flowSwitchAccepts(s, "flow.switchScrutineeU8", "u8") }
private fun flowSwitchScrutineeI16(s: Suite) { flowSwitchAccepts(s, "flow.switchScrutineeI16", "i16") }
private fun flowSwitchScrutineeU16(s: Suite) { flowSwitchAccepts(s, "flow.switchScrutineeU16", "u16") }

private fun flowSwitchEmptyCases(s: Suite) {
    val m = IrModule()
    val f = addFun(m, "f", "void", "x:i32", "")
    val entry = addBlock(f, "entry")
    val done = addBlock(f, "done")
    entry.add(IrSwitch("x", "done", ArrayList<IrSwitchCase>()))
    done.add(retVoid())
    s.accepts("flow.switchEmptyCases", m)
}

private fun flowSwitchDuplicateKey(s: Suite) {
    val m = IrModule()
    val f = addFun(m, "f", "void", "x:i32", "")
    val entry = addBlock(f, "entry")
    val done = addBlock(f, "done")
    val cases = ArrayList<IrSwitchCase>()
    cases.add(IrSwitchCase(5, "done"))
    cases.add(IrSwitchCase(5, "done"))
    entry.add(IrSwitch("x", "done", cases))
    done.add(retVoid())
    s.rejects("flow.switchDuplicateKey", "duplicate switch case key 5", m)
}

// A switch with a single case to `done`, on a scrutinee of the given type.
private fun flowSwitchBadScrutinee(s: Suite, name: String, needle: String, params: String, typeParams: ArrayList<IrTypeParam>) {
    val m = IrModule()
    val f = addFun(m, "f", "void", params, "")
    f.typeParams.addAll(typeParams)
    val entry = addBlock(f, "entry")
    val done = addBlock(f, "done")
    val cases = ArrayList<IrSwitchCase>()
    cases.add(IrSwitchCase(0, "done"))
    entry.add(IrSwitch("x", "done", cases))
    done.add(retVoid())
    s.rejects(name, needle, m)
}

private fun flowSwitchScrutineeF64(s: Suite) {
    flowSwitchBadScrutinee(s, "flow.switchScrutineeF64", "switch scrutinee %x has type f64",
        "x:f64", ArrayList<IrTypeParam>())
}

private fun flowSwitchScrutineeRef(s: Suite) {
    val m = IrModule()
    addInterface(m, "Any")
    val f = addFun(m, "f", "void", "x:ref<Any>", "")
    val entry = addBlock(f, "entry")
    val done = addBlock(f, "done")
    val cases = ArrayList<IrSwitchCase>()
    cases.add(IrSwitchCase(0, "done"))
    entry.add(IrSwitch("x", "done", cases))
    done.add(retVoid())
    s.rejects("flow.switchScrutineeRef", "switch scrutinee %x has type ref<Any>", m)
}

private fun flowSwitchScrutineeBool(s: Suite) {
    flowSwitchBadScrutinee(s, "flow.switchScrutineeBool", "switch scrutinee %x has type bool",
        "x:bool", ArrayList<IrTypeParam>())
}

private fun flowSwitchScrutineeTypeParam(s: Suite) {
    val tps = ArrayList<IrTypeParam>()
    tps.add(IrTypeParam("T", null, false))
    flowSwitchBadScrutinee(s, "flow.switchScrutineeTypeParam", "switch scrutinee %x has type #T", "x:#T", tps)
}

// A register written only on one switch target is read at the join.
private fun flowSwitchDefiniteAssignment(s: Suite) {
    val m = IrModule()
    addInterface(m, "Any")
    val f = addFun(m, "f", "ref<Any>", "x:i32; obj:ref<Any>", "r:ref<Any>")
    val entry = addBlock(f, "entry")
    val b0 = addBlock(f, "b0")
    val def = addBlock(f, "def")
    val join = addBlock(f, "join")
    val cases = ArrayList<IrSwitchCase>()
    cases.add(IrSwitchCase(0, "b0"))
    entry.add(IrSwitch("x", "def", cases))
    b0.add(mov("r", "obj"))
    b0.add(IrJmp("join"))
    def.add(IrJmp("join"))
    join.add(ret("r"))
    s.rejects("flow.switchDefiniteAssignment", "may be read before it is written", m)
}

// Structural checks on the image: a destination, and out-of-range default, case and index.
private fun flowSwitchStructural(s: Suite) {
    val m = IrModule()
    val f = addFun(m, "f", "void", "x:i32", "")
    val entry = addBlock(f, "entry")
    val cases = ArrayList<IrSwitchCase>()
    cases.add(IrSwitchCase(0, "entry"))
    entry.add(IrSwitch("x", "entry", cases))
    s.accepts("flow.switchStructural", m)

    val withDst = loadModule(m)
    patchInstr(withDst, 0, 0, 0, flowWithDst(withDst.functions[0].blocks[0].instrs[0], 0))
    s.rejectsImage("flow.switchStructuralDst", "switch has no destination", withDst)

    val badDefault = loadModule(m)
    val sw = badDefault.functions[0].switches[0]
    badDefault.functions[0].switches[0] = ImgSwitch(99, sw.cases)
    s.rejectsImage("flow.switchStructuralDefault", "default block index 99 out of range", badDefault)

    val badCase = loadModule(m)
    val oldCases = badCase.functions[0].switches[0].cases
    val newCases = ArrayList<ImgSwitchCase>()
    for (c in oldCases) newCases.add(ImgSwitchCase(c.value, 99))
    badCase.functions[0].switches[0] = ImgSwitch(badCase.functions[0].switches[0].defaultBlock, newCases)
    s.rejectsImage("flow.switchStructuralCase", "case block index 99 out of range", badCase)

    val badIndex = loadModule(m)
    val old = badIndex.functions[0].blocks[0].instrs[0]
    patchInstr(badIndex, 0, 0, 0, flowWithImm(old, 99))
    s.rejectsImage("flow.switchStructuralIndex", "switch side-table index out of range", badIndex)
}
