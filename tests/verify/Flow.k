// Verifier cases for integer types, array kinds, readonly fields, trap, invalid
// modifiers, constant pool indices and switch (translated from the old C++
// ir_verifier tests). Raw-instruction corruptions are made on the decoded image.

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
    flowReadonlyStoreToOtherObjectInitBody(s)
    flowInitBodyCallAfterConstructionA(s)
    flowInitBodyCallAfterConstructionB(s)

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
    e.add(IrUnary("a", "array.new.i32", "i"))
    e.add(IrStore("array.store.i32", "a", irImmOperand(irInt(0L)), "i"))
    e.add(retVoid())
    s.rejects("flow.integerTypesArrayStoreChar", "expected char", m)
}

private fun flowIntegerTypesArrayLoadI8(s: Suite) {
    val m = IrModule()
    val f = addFun(m, "f", "void", "", "a:ref<Array<i8>>; b:u8")
    val e = addBlock(f, "entry")
    e.add(IrUnary("a", "array.new.i8", "b"))
    e.add(binImm("b", "array.load.i8", "a", 0L))
    e.add(retVoid())
    s.rejects("flow.integerTypesArrayLoadI8", "expected i8", m)
}

private fun flowIntegerTypesArrayNewU8(s: Suite) {
    val m = IrModule()
    val f = addFun(m, "f", "void", "", "a:ref<Array<i8>>; i:i32")
    val e = addBlock(f, "entry")
    e.add(IrUnary("a", "array.new.u8", "i"))
    e.add(retVoid())
    s.rejects("flow.integerTypesArrayNewU8", "'array.new.u8' accesses u8", m)
}

// ---- array kinds ------------------------------------------------------------

private fun flowArrayKindsValid(s: Suite) {
    val m = IrModule()
    addClass(m, "Any", "")
    val f = addFun(m, "f", "i32",
        "a:ref<Array<i32>>; b:ref<ImmutableArray<i32>>; c:ref<ReadOnlyArray<i32>>",
        "r:ref<ReadOnlyArray<i32>>; s:ref<ImmutableArray<i32>>; o:ref<Any>; x:i32")
    val e = addBlock(f, "entry")
    e.add(mov("r", "a"))
    e.add(mov("r", "b"))
    e.add(mov("r", "c"))
    e.add(IrUnary("s", "array.freeze", "a"))
    e.add(mov("o", "c"))
    e.add(IrTypeOp("r", "cast", "o", ty("ref<ReadOnlyArray<i32>>")))
    e.add(IrUnary("x", "array.len", "c"))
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
        IrStore("array.store.i32", "b", irImmOperand(irInt(0L)), "x"))
}

private fun flowArrayStoreReadonly(s: Suite) {
    flowArrayReject(s, "flow.arrayStoreReadonly",
        "array operand %c has type ref<ReadOnlyArray<i32>>, expected a mutable array",
        IrStore("array.store.i32", "c", irImmOperand(irInt(0L)), "x"))
}

private fun flowArrayNewImmutable(s: Suite) {
    flowArrayReject(s, "flow.arrayNewImmutable",
        "destination %b has type ref<ImmutableArray<i32>>, expected a mutable array",
        IrUnary("b", "array.new.i32", "x"))
}

private fun flowArrayFreezeReadonly(s: Suite) {
    flowArrayReject(s, "flow.arrayFreezeReadonly",
        "operand %c has type ref<ReadOnlyArray<i32>>, expected a mutable array",
        IrUnary("b", "array.freeze", "c"))
}

private fun flowArrayFreezeImmutableSource(s: Suite) {
    flowArrayReject(s, "flow.arrayFreezeImmutableSource",
        "operand %b has type ref<ImmutableArray<i32>>, expected a mutable array",
        IrUnary("c", "array.freeze", "b"))
}

private fun flowArrayFreezeIntoSelf(s: Suite) {
    flowArrayReject(s, "flow.arrayFreezeIntoSelf",
        "destination %a has type ref<Array<i32>>, expected ref<ImmutableArray<i32>>",
        IrUnary("a", "array.freeze", "a"))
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

// class A { readonly x; y }, class B extends A, and the initializers of both.
private fun flowReadonlyClasses(m: IrModule) {
    val a = addClass(m, "A", "")
    addReadonlyField(a, "x", "i32")
    addField(a, "y", "i32")
    addClass(m, "B", "A")

    val aBody = addFun(m, "A::__init_body", "void", "this:ref<A>; v:i32", "")
    val aBodyEntry = addBlock(aBody, "entry")
    aBodyEntry.add(fieldStore("field.store.i32", "this", "A", "x", "v"))
    aBodyEntry.add(retVoid())

    val aInit = addFun(m, "A::init", "ref<A>", "v:i32", "this:ref<A>")
    val aInitEntry = addBlock(aInit, "entry")
    aInitEntry.add(newObject("this", "A"))
    aInitEntry.add(call("", "A::__init_body", "ref<A>; i32", "this; v"))
    aInitEntry.add(fieldStore("field.store.i32", "this", "A", "x", "v"))
    aInitEntry.add(ret("this"))

    val bBody = addFun(m, "B::__init_body", "void", "this:ref<B>; v:i32", "a:ref<A>")
    val bBodyEntry = addBlock(bBody, "entry")
    bBodyEntry.add(call("", "A::__init_body", "ref<A>; i32", "this; v"))
    bBodyEntry.add(retVoid())

    val bInit = addFun(m, "B::init", "ref<B>", "v:i32", "this:ref<B>")
    val bInitEntry = addBlock(bInit, "entry")
    bInitEntry.add(newObject("this", "B"))
    bInitEntry.add(call("", "A::__init_body", "ref<A>; i32", "this; v"))
    bInitEntry.add(ret("this"))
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

private fun flowReadonlyStoreToOtherObjectInitBody(s: Suite) {
    val m = IrModule()
    val a = addClass(m, "A", "")
    addReadonlyField(a, "x", "i32")
    val body = addFun(m, "A::__init_body", "void", "this:ref<A>; other:ref<A>; v:i32", "")
    val bodyEntry = addBlock(body, "entry")
    bodyEntry.add(mov("this", "other"))
    bodyEntry.add(fieldStore("field.store.i32", "this", "A", "x", "v"))
    bodyEntry.add(retVoid())
    s.rejects("flow.readonlyStoreToOtherObjectInitBody", "field A.x is readonly", m)
}

// `call A::__init_body` outside a constructor of A.
private fun flowInitBodyCallAfterConstructionA(s: Suite) {
    val m = IrModule()
    flowReadonlyClasses(m)
    val e = addBlock(addFun(m, "f", "void", "a:ref<A>; v:i32", ""), "entry")
    e.add(call("", "A::__init_body", "ref<A>; i32", "a; v"))
    e.add(retVoid())
    s.rejects("flow.initBodyCallAfterConstructionA", "'A::__init_body' initializes readonly fields", m)
}

// B declares no readonly field, but its initializer runs A's.
private fun flowInitBodyCallAfterConstructionB(s: Suite) {
    val m = IrModule()
    flowReadonlyClasses(m)
    val e = addBlock(addFun(m, "f", "void", "b:ref<B>; v:i32", ""), "entry")
    e.add(call("", "B::__init_body", "ref<B>; i32", "b; v"))
    e.add(retVoid())
    s.rejects("flow.initBodyCallAfterConstructionB", "'B::__init_body' initializes readonly fields", m)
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
    ok.add(IrConst("s", "const.str", IrStrImm("good")))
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
    flowPoolReject(s, "flow.constPoolConstF64", IrConst("d", "const.f64", IrF64Imm(0.0)), flowPool(0L), -1)
}

private fun flowConstPoolAddI64(s: Suite) {
    flowPoolReject(s, "flow.constPoolAddI64", binImm("i", "add.i64", "i", 1L), flowPool(42L), 1)
}

private fun flowConstPoolAddU64(s: Suite) {
    flowPoolReject(s, "flow.constPoolAddU64", binImm("u", "add.u64", "u", 0L), ArrayList<Long>(), 0)
}

private fun flowConstPoolLtF64(s: Suite) {
    flowPoolReject(s, "flow.constPoolLtF64",
        IrBinary("b", "lt.f64", "d", irImmOperand(IrF64Imm(0.0))), flowPool(0L), 2)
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
    addClass(m, "Any", "")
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
    addClass(m, "Any", "")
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
