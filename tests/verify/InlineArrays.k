// Verifier cases for classes with a trailing inline array (`new.inline`, `field.array.*`;
// docs/design/inline-fields.md) and for the layout of `String`.

import kit.collection.*

fun runInlineArrays(s: Suite) {
    inlineAcceptsProgram(s)
    inlineAcceptsImmutableConstruction(s)
    inlineImmutableStoreOutsideInit(s)
    inlinePlainNew(s)
    inlineFieldLoadAndStore(s)
    inlineNewOnPlainClass(s)
    inlineOpsOnPlainClass(s)
    inlineTypeMismatches(s)
    inlineBadFields(s)
    inlineStringLayouts(s)
}

private fun inlineIdx(): IrOperand = IrOperand.imm(IrIntImm(0L))

private fun addInlineField(c: IrClass, name: String, type: String, readonly: Boolean) {
    val f = IrField(name, ty(type), readonly)
    f.inlineArray = true
    c.fields.add(f)
}

// Buf: a fixed field and an inline Array<i32>; Bytes: an inline ImmutableArray<u8>; Plain: no array.
private fun inlineModule(): IrModule {
    val m = IrModule()
    val b = addClass(m, "Buf", "")
    addField(b, "tag", "i32")
    addInlineField(b, "data", "ref<Array<i32>>", false)
    val by = addClass(m, "Bytes", "")
    addInlineField(by, "data", "ref<ImmutableArray<u8>>", true)
    val p = addClass(m, "Plain", "")
    addField(p, "x", "i32")
    return m
}

private fun inlineFn(m: IrModule, name: String, ret: String, params: String, regs: String, body: ArrayList<IrInstr>, retReg: String): IrModule {
    val e = addBlock(addFun(m, name, ret, params, regs), "entry")
    for (i in 0 until body.size()) e.add(body[i])
    if (retReg.isEmpty()) e.add(retVoid()) else e.add(ret(retReg))
    return m
}

private fun inlineOne(s: Suite, name: String, regs: String, instr: IrInstr, needle: String) {
    val b = ArrayList<IrInstr>()
    b.add(instr)
    s.rejects("inline.$name", needle, inlineFn(inlineModule(), "f", "void", "", regs, b, ""))
}

private fun inlineAcceptsProgram(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(IrUnary("b", irOpInfo("new.inline"), "n"))
    b.add(fieldStore("field.store.i32", "b", "Buf", "tag", "n"))
    b.add(IrStore(irOpInfo("field.array.store.i32"), "b", inlineIdx(), "n"))
    b.add(IrBinary("v", irOpInfo("field.array.load.i32"), "b", inlineIdx()))
    b.add(IrBinary("w", irOpInfo("field.array.load.i32"), "b", IrOperand.reg("n")))
    b.add(IrUnary("len", irOpInfo("field.array.len"), "b"))
    b.add(bin("v", "add.i32", "v", "len"))
    s.accepts("inline.acceptsProgram",
        inlineFn(inlineModule(), "f", "i32", "n:i32", "b:ref<Buf>; v:i32; w:i32; len:i32", b, "v"))
}

private fun inlineAcceptsImmutableConstruction(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(IrUnary("b", irOpInfo("new.inline"), "n"))
    b.add(IrStore(irOpInfo("field.array.store.u8"), "b", inlineIdx(), "v"))
    s.accepts("inline.acceptsImmutableConstruction",
        inlineFn(inlineModule(), "Bytes::init", "ref<Bytes>", "n:i32; v:u8", "b:ref<Bytes>", b, "b"))
}

private fun inlineImmutableStoreOutsideInit(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(IrStore(irOpInfo("field.array.store.u8"), "b", inlineIdx(), "v"))
    s.rejects("inline.immutableStoreOutsideInit", "field Bytes.data is readonly",
        inlineFn(inlineModule(), "poke", "void", "b:ref<Bytes>; v:u8", "", b, ""))
}

private fun inlinePlainNew(s: Suite) {
    inlineOne(s, "plainNew", "b:ref<Buf>", newObject("b", "Buf"), "has an inline array: allocate it with 'new.inline'")
}

private fun inlineFieldLoadAndStore(s: Suite) {
    inlineOne(s, "fieldLoad", "b:ref<Buf>; a:ref<Array<i32>>", fieldLoad("a", "field.load.ref", "b", "Buf", "data"),
        "is an inline array: only 'field.array.len', 'field.array.load' and 'field.array.store' reach it")
    inlineOne(s, "fieldStore", "b:ref<Buf>; a:ref<Array<i32>>", fieldStore("field.store.ref", "b", "Buf", "data", "a"),
        "is an inline array")
}

private fun inlineNewOnPlainClass(s: Suite) {
    inlineOne(s, "newInlineOnPlain", "p:ref<Plain>; n:i32", IrUnary("p", irOpInfo("new.inline"), "n"),
        "expected a class with an inline array")
}

private fun inlineOpsOnPlainClass(s: Suite) {
    inlineOne(s, "lenOnPlain", "p:ref<Plain>; n:i32", IrUnary("n", irOpInfo("field.array.len"), "p"),
        "expected a class with an inline array")
    inlineOne(s, "loadOnPlain", "p:ref<Plain>; v:i32", IrBinary("v", irOpInfo("field.array.load.i32"), "p", inlineIdx()),
        "expected a class with an inline array")
    inlineOne(s, "lenOnArray", "a:ref<Array<i32>>; n:i32", IrUnary("n", irOpInfo("field.array.len"), "a"),
        "expected a class with an inline array")
}

private fun inlineTypeMismatches(s: Suite) {
    inlineOne(s, "loadDestinationType", "b:ref<Buf>; v:i64", IrBinary("v", irOpInfo("field.array.load.i32"), "b", inlineIdx()),
        "destination %v has type i64, expected i32")
    inlineOne(s, "loadWrongSuffix", "b:ref<Buf>; v:i64", IrBinary("v", irOpInfo("field.array.load.i64"), "b", inlineIdx()),
        "inline array element has type i32, but 'field.array.load.i64' accesses i64")
    inlineOne(s, "storeValueType", "b:ref<Buf>; v:f64", IrStore(irOpInfo("field.array.store.i32"), "b", inlineIdx(), "v"),
        "value operand %v has type f64, expected i32")
    inlineOne(s, "indexType", "b:ref<Buf>; v:i32; i:f64", IrBinary("v", irOpInfo("field.array.load.i32"), "b", IrOperand.reg("i")),
        "has type f64, expected i32")
    inlineOne(s, "lenIntoWrongType", "b:ref<Buf>; n:i64", IrUnary("n", irOpInfo("field.array.len"), "b"),
        "destination %n has type i64, expected i32")
    inlineOne(s, "newIntoWrongLength", "b:ref<Buf>; n:f64", IrUnary("b", irOpInfo("new.inline"), "n"),
        "operand %n has type f64, expected i32")
}

private fun inlineBadFields(s: Suite) {
    val m = IrModule()
    val refs = addClass(m, "Refs", "")
    addInlineField(refs, "data", "ref<Array<String>>", false)
    val two = addClass(m, "Two", "")
    addInlineField(two, "a", "ref<Array<i32>>", false)
    addInlineField(two, "b", "ref<Array<i32>>", false)
    val notArray = addClass(m, "NotArray", "")
    addInlineField(notArray, "x", "i32", false)
    val nullable = addClass(m, "Nullable", "")
    addInlineField(nullable, "x", "ref<Array<i32>?>", false)
    val e = ArrayList<IrInstr>()
    s.rejects("inline.badFields", "field Refs.data is an inline array of ref<String>: only primitive elements",
        inlineFn(m, "f", "void", "", "", e, ""))
    s.also("class 'Two' has more than one inline array")
    s.also("field NotArray.x is an inline array of type i32, expected ref<Array<T>> or ref<ImmutableArray<T>>")
    s.also("field Nullable.x is an inline array of type ref<Array<i32>?>")
}

private fun inlineStringLayouts(s: Suite) {
    // Only the inline layout `String { bytes... }` (an ImmutableArray<u8>) verifies; the legacy
    // `String { bytes, length }` of a separate array and a length is rejected.
    val legacy = IrModule()
    val ls = addClass(legacy, "String", "")
    addReadonlyField(ls, "bytes", "ref<ImmutableArray<u8>>")
    addReadonlyField(ls, "length", "i32")
    s.rejects("inline.stringLegacyLayout", "class 'String' must have a single inline", inlineFn(legacy, "f", "void", "", "", ArrayList<IrInstr>(), ""))

    val flat = IrModule()
    val fs = addClass(flat, "String", "")
    addInlineField(fs, "bytes", "ref<ImmutableArray<u8>>", true)
    val b = ArrayList<IrInstr>()
    b.add(IrConst("s", irOpInfo("const.str"), IrStrImm("hi")))
    b.add(IrUnary("n", irOpInfo("string.len"), "s"))
    s.accepts("inline.stringInlineLayout", inlineFn(flat, "f", "void", "", "s:ref<String>; n:i32", b, ""))

    // String's bytes are immutable: a mutable Array<u8> (the old layout) is rejected.
    val bad = IrModule()
    val bs = addClass(bad, "String", "")
    addInlineField(bs, "bytes", "ref<Array<u8>>", false)
    s.rejects("inline.stringMutableInlineLayout", "class 'String' must have a single inline ref<ImmutableArray<u8>>",
        inlineFn(bad, "f", "void", "", "", ArrayList<IrInstr>(), ""))
    val wide = IrModule()
    val ws = addClass(wide, "String", "")
    addInlineField(ws, "chars", "ref<ImmutableArray<i32>>", true)
    s.rejects("inline.stringWideElements", "class 'String' must have a single inline", inlineFn(wide, "f", "void", "", "", ArrayList<IrInstr>(), ""))
}
