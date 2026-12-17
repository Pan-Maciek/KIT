// Verifier cases for heap operations in the IR: arrays and strings, reference
// mismatches in calls, returns and moves, builder-level metadata errors,
// nullability, definite assignment and `default`. Translated from the C++ tests
// in ir_verifier.cpp (verify_rejects_heap_type_mismatches onward).

import kit.collection.*
import kit.io.*

fun runHeap(s: Suite) {
    heapAcceptsProgram(s)
    heapFields(s)
    heapArrayLoadDestinationType(s)
    heapArrayStoreValueType(s)
    heapArrayStoreValueBareRef(s)
    heapArrayLoadElementU8(s)
    heapArrayLoadElementNestedRef(s)
    heapArrayLenOnBareRef(s)
    heapArrayLenOnString(s)
    heapArrayLoadIndexType(s)
    heapArrayLoadBareRefDest(s)
    heapConstStrIntoClass(s)
    heapStringLenOnClass(s)
    heapPrintStrOnClass(s)
    heapPrintI32OnI64(s)
    heapMovClassRef(s)
    heapMovToBareRef(s)
    heapMovArrayOfDifferentElems(s)
    heapRefCallArgument(s)
    heapRefReturnValue(s)
    heapEqRefAcceptsAnyRefs(s)
    heapBadMetadata(s)
    heapBadMetadataUnresolvedClass(s)
    heapNullabilityAccepts(s)
    heapNullConstNullIntoP(s)
    heapNullConstNullIntoBareRef(s)
    heapNullConstNullIntoString(s)
    heapNullConstNullIntoArray(s)
    heapNullMovNullableToP(s)
    heapNullArgNullableToP(s)
    heapNullFieldLoadNullableDest(s)
    heapNullFieldStoreNullableValue(s)
    heapNullArrayStoreNullableValue(s)
    heapNullArrayLoadNullableDest(s)
    heapNullArrayInvariantPToPNullable(s)
    heapNullArrayInvariantPNullableToP(s)
    heapNullNonnullToQ(s)
    heapNullNonnullToInt(s)
    heapNullCastNullableToQ(s)
    heapNullCastToNullableQ(s)
    heapNullCallResultNullable(s)
    heapNullMovOfNullableRegister(s)
    heapNullReturnNullable(s)
    heapNullConstNullIntoRefP(s)
    heapDefiniteUnwritten(s)
    heapDefiniteAllPathsAccepts(s)
    heapDefiniteDeadBlockAccepts(s)
    heapDefiniteLoopCarried(s)
    heapDefaultAll(s)
    heapDefaultClears(s)
    heapDefaultEscapes(s)
}

// ---- helpers ----------------------------------------------------------------

// classes A (fields x, u, l, next, s) and B (field x), as in the C++ kClasses.
private fun heapModule(): IrModule {
    val m = IrModule()
    val a = addClass(m, "A", "")
    addField(a, "x", "i32")
    addField(a, "u", "u8")
    addField(a, "l", "i64")
    addField(a, "next", "ref<A?>")
    addField(a, "s", "ref<String>")
    val b = addClass(m, "B", "")
    addField(b, "x", "i32")
    return m
}

// interface G (get), classes P (x, next: ref<P?>, must: ref<P>, implements G) and Q, and the
// functions P.get, take, take_null and make_null, as in the C++ kNullClasses.
private fun heapNullModule(): IrModule {
    val m = IrModule()
    val g = addInterface(m, "G")
    addVirtual(g, "get", "", "i32", "")
    val p = addClass(m, "P", "")
    addField(p, "x", "i32")
    addField(p, "next", "ref<P?>")
    addField(p, "must", "ref<P>")
    val ii = IrIfaceImpl(IrQualName("G", noTypes()))
    ii.entries.add(IrIfaceEntry("get", IrSignature(noTypes()), declTarget("P.get", "ref<P>")))
    p.ifaceImpls.add(ii)
    addClass(m, "Q", "")
    val get = addFun(m, "P.get", "i32", "self:ref<P>", "x:i32")
    val ge = addBlock(get, "entry")
    ge.add(fieldLoad("x", "field.load.i32", "self", "P", "x"))
    ge.add(ret("x"))
    addBlock(addFun(m, "take", "void", "p:ref<P>", ""), "entry").add(retVoid())
    addBlock(addFun(m, "take_null", "void", "p:ref<P?>", ""), "entry").add(retVoid())
    val mk = addBlock(addFun(m, "make_null", "ref<P?>", "", "n:ref<P?>"), "entry")
    mk.add(IrNullary("n", irOpInfo("const.null")))
    mk.add(ret("n"))
    return m
}

// Adds function `f` (locals `regs`) to `m` with `body` and a final return:
// `ret %retReg`, or a bare `ret` when retReg is "".
private fun heapFn(m: IrModule, regs: String, retType: String, retReg: String, body: ArrayList<IrInstr>): IrModule {
    val e = addBlock(addFun(m, "f", retType, "", regs), "entry")
    for (i in 0 until body.size()) e.add(body[i])
    if (retReg.isEmpty()) e.add(retVoid()) else e.add(ret(retReg))
    return m
}

// Operand `0` of an array access.
private fun heapIdx0(): IrOperand = IrOperand.imm(IrIntImm(0L))

private fun constNullInto(d: String): IrInstr = IrNullary(d, irOpInfo("const.null"))

private fun constStrInto(d: String, text: String): IrInstr = IrConst(d, irOpInfo("const.str"), IrStrImm(text))

// ---- fields and allocation ------------------------------------------------

private fun heapAcceptsProgram(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(newObject("a", "A"))
    b.add(constNullInto("n"))
    b.add(fieldStore("field.store.ref", "a", "A", "next", "n"))
    b.add(fieldLoad("b", "field.load.ref", "a", "A", "next"))
    b.add(fieldLoad("i", "field.load.u8", "a", "A", "u"))
    b.add(fieldStore("field.store.u8", "a", "A", "u", "i"))
    b.add(constNullInto("any"))
    b.add(IrUnary("anys", irOpInfo("array.new.ref"), "i"))
    b.add(IrStore(irOpInfo("array.store.ref"), "anys", heapIdx0(), "any"))
    s.accepts("heap.acceptsProgram", heapFn(heapModule(),
        "a:ref<A>; b:ref<A?>; i:i32; n:ref<A?>; any:ref?; anys:ref<Array<ref?>>", "void", "", b))
}

private fun heapOne(s: Suite, name: String, regs: String, instr: IrInstr, needle: String) {
    val b = ArrayList<IrInstr>()
    b.add(instr)
    s.rejects("heap.$name", needle, heapFn(heapModule(), regs, "void", "", b))
}

private fun heapFields(s: Suite) {
    heapOne(s, "fieldMissing", "a:ref<A>; v:i32", fieldLoad("v", "field.load.i32", "a", "A", "y"),
        "unresolved field 'A.y'")
    heapOne(s, "newMissingClass", "a:ref<A>", newObject("a", "Missing"), "unresolved class 'Missing'")
    heapOne(s, "fieldLoadDestinationType", "a:ref<A>; v:i64", fieldLoad("v", "field.load.i32", "a", "A", "x"),
        "destination %v has type i64, expected i32")
    heapOne(s, "fieldLoadWiderField", "a:ref<A>; v:i32", fieldLoad("v", "field.load.i32", "a", "A", "l"),
        "field A.l has type i64, but 'field.load.i32' accesses i32")
    heapOne(s, "fieldLoadNarrowerField", "a:ref<A>; v:i32", fieldLoad("v", "field.load.i32", "a", "A", "u"),
        "field A.u has type u8, but 'field.load.i32' accesses i32")
    heapOne(s, "fieldLoadWrongClass", "b:ref<B>; v:i32", fieldLoad("v", "field.load.i32", "b", "A", "x"),
        "object operand %b has type ref<B>, expected ref<A?>")
    heapOne(s, "fieldLoadBareRef", "a:ref; v:i32", fieldLoad("v", "field.load.i32", "a", "A", "x"),
        "object operand %a has type ref, expected ref<A?>")
    heapOne(s, "fieldStoreWrongClass", "a:ref<A>; b:ref<B>", fieldStore("field.store.ref", "a", "A", "next", "b"),
        "value operand %b has type ref<B>, expected ref<A?>")
    heapOne(s, "fieldStoreNotString", "a:ref<A>; s:ref<A>", fieldStore("field.store.ref", "a", "A", "s", "s"),
        "value operand %s has type ref<A>, expected ref<String>")
    heapOne(s, "fieldStoreValueType", "a:ref<A>; v:f64", fieldStore("field.store.i32", "a", "A", "x", "v"),
        "value operand %v has type f64, expected i32")
    heapOne(s, "newIntoWrongClass", "b:ref<B>", newObject("b", "A"), "destination %b has type ref<B>, expected ref<A>")
    heapOne(s, "newIntoBareRef", "a:ref", newObject("a", "A"), "destination %a has type ref, expected ref<A>")
    heapOne(s, "arrayNewElementType", "a:ref<Array<i64>>; n:i32", IrUnary("a", irOpInfo("array.new.i32"), "n"),
        "array element has type i64, but 'array.new.i32' accesses i32")
    heapOne(s, "arrayNewIntoClass", "a:ref<A>; n:i32", IrUnary("a", irOpInfo("array.new.ref"), "n"),
        "destination %a has type ref<A>, expected an array type")
    heapOne(s, "arrayNewLengthType", "a:ref<Array<u8>>; n:f64", IrUnary("a", irOpInfo("array.new.u8"), "n"),
        "operand %n has type f64, expected i32")
}

// ---- arrays and strings ---------------------------------------------------

private fun heapArrayLoadDestinationType(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(IrBinary("b", irOpInfo("array.load.ref"), "a", heapIdx0()))
    s.rejects("heap.arrayLoadDestinationType", "destination %b has type ref<B>, expected ref<A>",
        heapFn(heapModule(), "a:ref<Array<A>>; b:ref<B>", "void", "", b))
}

private fun heapArrayStoreValueType(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(IrStore(irOpInfo("array.store.ref"), "a", heapIdx0(), "b"))
    s.rejects("heap.arrayStoreValueType", "value operand %b has type ref<B>, expected ref<A>",
        heapFn(heapModule(), "a:ref<Array<A>>; b:ref<B>", "void", "", b))
}

private fun heapArrayStoreValueBareRef(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(IrStore(irOpInfo("array.store.ref"), "a", heapIdx0(), "b"))
    s.rejects("heap.arrayStoreValueBareRef", "value operand %b has type ref, expected ref<A>",
        heapFn(heapModule(), "a:ref<Array<A>>; b:ref", "void", "", b))
}

private fun heapArrayLoadElementU8(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(IrBinary("v", irOpInfo("array.load.i32"), "a", heapIdx0()))
    s.rejects("heap.arrayLoadElementU8", "array element has type u8, but 'array.load.i32' accesses i32",
        heapFn(heapModule(), "a:ref<Array<u8>>; v:i32", "void", "", b))
}

private fun heapArrayLoadElementNestedRef(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(IrBinary("v", irOpInfo("array.load.i32"), "a", heapIdx0()))
    s.rejects("heap.arrayLoadElementNestedRef",
        "array element has type ref<Array<i32>>, but 'array.load.i32' accesses i32",
        heapFn(heapModule(), "a:ref<Array<Array<i32>>>; v:i32", "void", "", b))
}

private fun heapArrayLenOnBareRef(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(IrUnary("v", irOpInfo("array.len"), "a"))
    s.rejects("heap.arrayLenOnBareRef", "operand %a has type ref, expected an array type",
        heapFn(heapModule(), "a:ref; v:i32", "void", "", b))
}

private fun heapArrayLenOnString(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(IrUnary("v", irOpInfo("array.len"), "s"))
    s.rejects("heap.arrayLenOnString", "operand %s has type ref<String>, expected an array type",
        heapFn(heapModule(), "s:ref<String>; v:i32", "void", "", b))
}

private fun heapArrayLoadIndexType(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(IrBinary("v", irOpInfo("array.load.i32"), "a", IrOperand.reg("f")))
    s.rejects("heap.arrayLoadIndexType", "second operand %f has type f64, expected i32",
        heapFn(heapModule(), "a:ref<Array<i32>>; v:i32; f:f64", "void", "", b))
}

private fun heapArrayLoadBareRefDest(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(IrBinary("b", irOpInfo("array.load.ref"), "a", heapIdx0()))
    s.rejects("heap.arrayLoadBareRefDest", "destination %b has type ref<A>, expected ref",
        heapFn(heapModule(), "a:ref<Array<ref>>; b:ref<A>", "void", "", b))
}

private fun heapConstStrIntoClass(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(constStrInto("a", "x"))
    s.rejects("heap.constStrIntoClass", "destination %a has type ref<A>, expected ref<String>",
        heapFn(heapModule(), "a:ref<A>", "void", "", b))
}

private fun heapStringLenOnClass(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(IrUnary("v", irOpInfo("string.len"), "a"))
    s.rejects("heap.stringLenOnClass", "operand %a has type ref<A>, expected ref<String?>",
        heapFn(heapModule(), "a:ref<A>; v:i32", "void", "", b))
}

private fun heapPrintStrOnClass(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(IrEffect(irOpInfo("print.str"), IrArgs.of("a")))
    s.rejects("heap.printStrOnClass", "operand %a has type ref<A>, expected ref<String?>",
        heapFn(heapModule(), "a:ref<A>", "void", "", b))
}

private fun heapPrintI32OnI64(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(IrEffect(irOpInfo("print.i32"), IrArgs.of("v")))
    s.rejects("heap.printI32OnI64", "operand %v has type i64, expected i32",
        heapFn(heapModule(), "v:i64", "void", "", b))
}

// ---- reference moves and calls --------------------------------------------

private fun heapMovClassRef(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(mov("a", "b"))
    s.rejects("heap.movClassRef", "mov between different types (ref<A> <- ref<B>)",
        heapFn(heapModule(), "a:ref<A>; b:ref<B>", "void", "", b))
}

private fun heapMovToBareRef(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(mov("r", "a"))
    s.rejects("heap.movToBareRef", "mov between different types (ref <- ref<A>)",
        heapFn(heapModule(), "a:ref<A>; r:ref", "void", "", b))
}

private fun heapMovArrayOfDifferentElems(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(mov("a", "b"))
    s.rejects("heap.movArrayOfDifferentElems",
        "mov between different types (ref<Array<i32>> <- ref<Array<i64>>)",
        heapFn(heapModule(), "a:ref<Array<i32>>; b:ref<Array<i64>>", "void", "", b))
}

private fun heapRefCallArgument(s: Suite) {
    val m = heapModule()
    addBlock(addFun(m, "take", "void", "a:ref<A>", ""), "entry").add(retVoid())
    val b = ArrayList<IrInstr>()
    b.add(call("", "take", "ref<A>", "b"))
    s.rejects("heap.refCallArgument", "argument 1 %b has type ref<B>, expected ref<A>",
        heapFn(m, "b:ref<B>", "void", "", b))
}

private fun heapRefReturnValue(s: Suite) {
    val b = ArrayList<IrInstr>()
    s.rejects("heap.refReturnValue", "return value %b has type ref<B>, expected ref<A>",
        heapFn(heapModule(), "b:ref<B>", "ref<A>", "b", b))
}

// eq.ref compares any two refs; const.null fits any nullable ref.
private fun heapEqRefAcceptsAnyRefs(s: Suite) {
    val m = heapModule()
    val f = addFun(m, "same", "bool", "a:ref<A>; b:ref<B>; s:ref<String>; r:ref",
        "c:bool; arr:ref<Array<i32>?>")
    val e = addBlock(f, "entry")
    e.add(constNullInto("arr"))
    e.add(bin("c", "eq.ref", "a", "b"))
    e.add(bin("c", "ne.ref", "s", "r"))
    e.add(bin("c", "eq.ref", "arr", "a"))
    e.add(ret("c"))
    s.accepts("heap.eqRefAcceptsAnyRefs", m)
}

// ---- builder-level metadata ------------------------------------------------

// Metadata the parser would refuse, built directly. The C++ test also put an
// invalid UTF-8 string literal in the function; Kit strings are always UTF-8.
private fun heapBadMetadataModule(): IrModule {
    val m = IrModule()
    addClass(m, "String", "")
    val c = addClass(m, "C", "")
    addField(c, "x", "i32")
    addField(c, "x", "i32")
    addField(c, "v", "void")
    addField(c, "o", "ref<Gone>")
    val b = ArrayList<IrInstr>()
    b.add(newObject("c", "C"))
    b.add(fieldLoad("i", "field.load.i32", "c", "C", "x"))
    return heapFn(m, "r:ref<Array<Missing>>; u:void; c:ref<C>; i:i32", "void", "", b)
}

private fun heapBadMetadata(s: Suite) {
    s.rejects("heap.badMetadata", "class 'String' must have a single inline ref<ImmutableArray<u8>>",
        heapBadMetadataModule())
    s.also("duplicate field C.x")
    s.also("field C.v has type void")
    s.also("field C.o has type ref<Gone>, which names an unknown class")
    s.also("register %r has type ref<Array<Missing>>, which names an unknown class")
    s.also("register %u has type void")
}

// The C++ test built an unlinked module; Kit has no link step, so class C is
// simply left out of the module.
private fun heapBadMetadataUnresolvedClass(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(fieldLoad("i", "field.load.i32", "c", "C", "x"))
    s.rejects("heap.badMetadataUnresolvedClass", "unresolved class 'C'",
        heapFn(IrModule(), "c:ref<C>; i:i32", "void", "", b))
}

// ---- nullability ------------------------------------------------------------

private fun heapNullabilityAccepts(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(constNullInto("n"))
    b.add(newObject("p", "P").withSite(0))
    b.add(mov("n", "p"))                                        // non-null -> nullable
    b.add(IrUnary("p", irOpInfo("nonnull"), "n"))                         // nullable -> non-null, checked
    b.add(IrUnary("p", irOpInfo("nonnull"), "p"))                         // already non-null: allowed
    b.add(fieldLoad("i", "field.load.i32", "n", "P", "x"))      // a nullable object operand traps on null
    b.add(fieldLoad("n", "field.load.ref", "p", "P", "next"))
    b.add(fieldLoad("p", "field.load.ref", "n", "P", "must"))   // non-null field into a non-null register
    b.add(fieldStore("field.store.ref", "p", "P", "next", "p"))
    b.add(fieldStore("field.store.ref", "p", "P", "must", "p"))
    b.add(constStrInto("s", "x"))
    b.add(constStrInto("ns", "y"))
    b.add(IrUnary("i", irOpInfo("string.len"), "ns"))
    b.add(call("", "take", "ref<P>", "p").withSite(1))
    b.add(call("", "take_null", "ref<P?>", "p").withSite(2))
    b.add(call("", "take_null", "ref<P?>", "n"))
    b.add(callMember("i", "call.iface", "G", "get", "", "n").withSite(3))  // a null receiver traps
    b.add(IrTypeOp("nq", irOpInfo("cast"), "n", ty("ref<Q>")))            // null passes through: result nullable
    b.add(IrTypeOp("q", irOpInfo("cast"), "p", ty("ref<Q>")))
    b.add(IrTypeOp("nq", irOpInfo("cast"), "p", ty("ref<Q?>")))
    b.add(IrTypeOp("b", irOpInfo("is.type"), "n", ty("ref<Q>")))
    b.add(IrTypeOp("b", irOpInfo("is.type"), "n", ty("ref<Q?>")))
    b.add(IrUnary("arr", irOpInfo("array.new.ref"), "i").withSite(4))
    b.add(IrUnary("narr", irOpInfo("array.new.ref"), "i"))
    b.add(IrStore(irOpInfo("array.store.ref"), "arr", heapIdx0(), "p"))
    b.add(IrStore(irOpInfo("array.store.ref"), "narr", heapIdx0(), "n"))
    b.add(IrBinary("p", irOpInfo("array.load.ref"), "arr", heapIdx0()))
    b.add(IrBinary("n", irOpInfo("array.load.ref"), "narr", heapIdx0()))
    b.add(mov("oarr", "arr"))                                   // the array itself may become nullable
    b.add(constNullInto("oarr"))
    b.add(constNullInto("any"))
    b.add(bin("b", "eq.ref", "n", "any"))
    b.add(mov("r", "p"))
    val regs = "p:ref<P>; n:ref<P?>; i:i32; s:ref<String>; ns:ref<String?>; q:ref<Q>; nq:ref<Q?>; " +
        "b:bool; arr:ref<Array<P>>; narr:ref<Array<P?>>; oarr:ref<Array<P>?>; any:ref?; r:ref<P?>"
    s.accepts("heap.nullabilityAccepts", heapFn(heapNullModule(), regs, "ref<P?>", "r", b))
}

// A null-related violation in a void function `f` with the given registers.
private fun heapNullReject(s: Suite, name: String, needle: String, regs: String, body: ArrayList<IrInstr>) {
    s.rejects(name, needle, heapFn(heapNullModule(), regs, "void", "", body))
}

private fun heapNullConstNullIntoP(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(constNullInto("p"))
    heapNullReject(s, "heap.nullConstNullIntoP", "const.null into non-null register %p of type ref<P>",
        "p:ref<P>", b)
}

private fun heapNullConstNullIntoBareRef(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(constNullInto("r"))
    heapNullReject(s, "heap.nullConstNullIntoBareRef", "const.null into non-null register %r of type ref",
        "r:ref", b)
}

private fun heapNullConstNullIntoString(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(constNullInto("s"))
    heapNullReject(s, "heap.nullConstNullIntoString", "const.null into non-null register %s of type ref<String>",
        "s:ref<String>", b)
}

private fun heapNullConstNullIntoArray(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(constNullInto("a"))
    heapNullReject(s, "heap.nullConstNullIntoArray",
        "const.null into non-null register %a of type ref<Array<i32>>", "a:ref<Array<i32>>", b)
}

private fun heapNullMovNullableToP(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(mov("p", "n"))
    heapNullReject(s, "heap.nullMovNullableToP", "mov between different types (ref<P> <- ref<P?>)",
        "p:ref<P>; n:ref<P?>", b)
}

private fun heapNullArgNullableToP(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(call("", "take", "ref<P>", "n"))
    heapNullReject(s, "heap.nullArgNullableToP", "argument 1 %n has type ref<P?>, expected ref<P>",
        "n:ref<P?>", b)
}

private fun heapNullFieldLoadNullableDest(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(fieldLoad("p", "field.load.ref", "n", "P", "next"))
    heapNullReject(s, "heap.nullFieldLoadNullableDest", "destination %p has type ref<P>, expected ref<P?>",
        "p:ref<P>; n:ref<P?>", b)
}

private fun heapNullFieldStoreNullableValue(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(fieldStore("field.store.ref", "p", "P", "must", "n"))
    heapNullReject(s, "heap.nullFieldStoreNullableValue", "value operand %n has type ref<P?>, expected ref<P>",
        "p:ref<P>; n:ref<P?>", b)
}

private fun heapNullArrayStoreNullableValue(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(IrStore(irOpInfo("array.store.ref"), "a", heapIdx0(), "n"))
    heapNullReject(s, "heap.nullArrayStoreNullableValue", "value operand %n has type ref<P?>, expected ref<P>",
        "a:ref<Array<P>>; n:ref<P?>", b)
}

private fun heapNullArrayLoadNullableDest(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(IrBinary("p", irOpInfo("array.load.ref"), "a", heapIdx0()))
    heapNullReject(s, "heap.nullArrayLoadNullableDest", "destination %p has type ref<P>, expected ref<P?>",
        "a:ref<Array<P?>>; p:ref<P>", b)
}

// Array element types are invariant, nullability included.
private fun heapNullArrayInvariantPToPNullable(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(mov("b", "a"))
    heapNullReject(s, "heap.nullArrayInvariantPToPNullable",
        "mov between different types (ref<Array<P?>> <- ref<Array<P>>)",
        "a:ref<Array<P>>; b:ref<Array<P?>>", b)
}

private fun heapNullArrayInvariantPNullableToP(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(mov("b", "a"))
    heapNullReject(s, "heap.nullArrayInvariantPNullableToP",
        "mov between different types (ref<Array<P>> <- ref<Array<P?>>)",
        "a:ref<Array<P?>>; b:ref<Array<P>>", b)
}

private fun heapNullNonnullToQ(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(IrUnary("q", irOpInfo("nonnull"), "n"))
    heapNullReject(s, "heap.nullNonnullToQ", "destination %q has type ref<Q>, expected ref<P>",
        "n:ref<P?>; q:ref<Q>", b)
}

private fun heapNullNonnullToInt(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(IrUnary("i", irOpInfo("nonnull"), "n"))
    heapNullReject(s, "heap.nullNonnullToInt", "destination %i has type i32, expected a ref type",
        "n:ref<P?>; i:i32", b)
}

private fun heapNullCastNullableToQ(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(IrTypeOp("q", irOpInfo("cast"), "n", ty("ref<Q>")))
    heapNullReject(s, "heap.nullCastNullableToQ", "destination %q has type ref<Q>, expected ref<Q?>",
        "n:ref<P?>; q:ref<Q>", b)
}

private fun heapNullCastToNullableQ(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(IrTypeOp("q", irOpInfo("cast"), "p", ty("ref<Q?>")))
    heapNullReject(s, "heap.nullCastToNullableQ", "destination %q has type ref<Q>, expected ref<Q?>",
        "p:ref<P>; q:ref<Q>", b)
}

private fun heapNullCallResultNullable(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(call("p", "make_null", "", ""))
    heapNullReject(s, "heap.nullCallResultNullable", "call result %p has type ref<P>, expected ref<P?>",
        "p:ref<P>", b)
}

private fun heapNullMovOfNullableRegister(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(constNullInto("n"))
    b.add(mov("r", "n"))
    s.rejects("heap.nullMovOfNullableRegister", "mov between different types (ref<P> <- ref<P?>)",
        heapFn(heapNullModule(), "n:ref<P?>; r:ref<P>", "ref<P>", "r", b))
}

private fun heapNullReturnNullable(s: Suite) {
    val m = heapNullModule()
    val g = addFun(m, "g", "ref<P>", "n:ref<P?>", "")
    addBlock(g, "entry").add(ret("n"))
    s.rejects("heap.nullReturnNullable", "return value %n has type ref<P?>, expected ref<P>", m)
}

private fun heapNullConstNullIntoRefP(s: Suite) {
    val b = ArrayList<IrInstr>()
    b.add(constNullInto("r"))
    s.rejects("heap.nullConstNullIntoRefP", "const.null into non-null register %r of type ref<P>",
        heapFn(heapNullModule(), "i:i32; r:ref<P>", "ref<P>", "r", b))
}

// ---- definite assignment and default -----------------------------------------

// A non-null register read on some path before its first write.
private fun heapDefiniteUnwritten(s: Suite) {
    val m = IrModule()
    val p = addClass(m, "P", "")
    addField(p, "x", "i32")
    val f = addFun(m, "f", "ref<P>", "c:bool", "p:ref<P>")
    val entry = addBlock(f, "entry")
    entry.add(IrBr("c", "make", "done"))
    val make = addBlock(f, "make")
    make.add(newObject("p", "P"))
    make.add(IrJmp("done"))
    val done = addBlock(f, "done")
    done.add(ret("p"))
    s.rejects("heap.definiteUnwritten",
        "function 'f', block 'done', `ret %p`: register %p may be read before it is written", m)
}

// Written on every path (and through a loop): fine. Parameters count as written.
private fun heapDefiniteAllPathsAccepts(s: Suite) {
    val m = IrModule()
    val p = addClass(m, "P", "")
    addField(p, "x", "i32")
    val f = addFun(m, "f", "ref<P>", "c:bool; q:ref<P>", "p:ref<P>; i:i32; b:bool")
    addBlock(f, "entry").add(IrBr("c", "make", "other"))
    val make = addBlock(f, "make")
    make.add(newObject("p", "P"))
    make.add(IrJmp("loop"))
    val other = addBlock(f, "other")
    other.add(mov("p", "q"))
    other.add(IrJmp("loop"))
    val loop = addBlock(f, "loop")
    loop.add(binImm("b", "lt.i32", "i", 10L))
    loop.add(IrBr("b", "body", "done"))
    val body = addBlock(f, "body")
    body.add(binImm("i", "add.i32", "i", 1L))
    body.add(fieldStore("field.store.i32", "p", "P", "x", "i"))
    body.add(IrJmp("loop"))
    addBlock(f, "done").add(ret("p"))
    s.accepts("heap.definiteAllPathsAccepts", m)
}

// Primitives and nullable refs start zeroed and may be read unwritten;
// unreachable blocks are not checked.
private fun heapDefiniteDeadBlockAccepts(s: Suite) {
    val m = IrModule()
    val p = addClass(m, "P", "")
    addField(p, "x", "i32")
    val f = addFun(m, "f", "i32", "", "i:i32; n:ref<P?>; p:ref<P>; b:bool")
    val entry = addBlock(f, "entry")
    entry.add(bin("b", "eq.ref", "n", "n"))
    entry.add(ret("i"))
    val dead = addBlock(f, "dead")
    dead.add(fieldLoad("i", "field.load.i32", "p", "P", "x"))
    dead.add(ret("i"))
    s.accepts("heap.definiteDeadBlockAccepts", m)
}

// A loop-carried read: the back edge does not make it assigned.
private fun heapDefiniteLoopCarried(s: Suite) {
    val m = IrModule()
    val p = addClass(m, "P", "")
    addField(p, "x", "i32")
    val f = addFun(m, "f", "void", "c:bool", "p:ref<P>; v:i32")
    addBlock(f, "entry").add(IrJmp("loop"))
    val loop = addBlock(f, "loop")
    loop.add(IrBr("c", "use", "init"))
    val use = addBlock(f, "use")
    use.add(fieldLoad("v", "field.load.i32", "p", "P", "x"))
    use.add(IrJmp("loop"))
    val init = addBlock(f, "init")
    init.add(newObject("p", "P"))
    init.add(IrJmp("loop"))
    s.rejects("heap.definiteLoopCarried", "register %p may be read before it is written", m)
}

private fun heapDefaultAll(s: Suite) {
    val m = IrModule()
    val p = addClass(m, "P", "")
    addField(p, "x", "i32")
    val b = ArrayList<IrInstr>()
    b.add(IrNullary("i", irOpInfo("default")))
    b.add(IrNullary("d", irOpInfo("default")))
    b.add(IrNullary("b", irOpInfo("default")))
    b.add(IrNullary("n", irOpInfo("default")))
    b.add(IrNullary("a", irOpInfo("default")))
    s.accepts("heap.defaultAll",
        heapFn(m, "i:i32; d:f64; b:bool; n:ref<P?>; a:ref<Array<i32>>", "ref<P?>", "n", b))
}

// `default` of a non-null type may only clear storage.
private fun heapDefaultClears(s: Suite) {
    val m = heapModule()
    val b = ArrayList<IrInstr>()
    b.add(IrNullary("o", irOpInfo("default")))
    b.add(IrNullary("s", irOpInfo("default")))
    b.add(newObject("p", "A"))
    b.add(fieldStore("field.store.ref", "p", "A", "s", "s"))
    b.add(IrConst("len", irOpInfo("const.i32"), IrIntImm(1L)))
    b.add(IrUnary("a", irOpInfo("array.new.ref"), "len"))
    b.add(IrStore(irOpInfo("array.store.ref"), "a", heapIdx0(), "o"))
    s.accepts("heap.defaultClears",
        heapFn(m, "o:ref<A>; s:ref<String>; p:ref<A>; a:ref<Array<ref<A>>>; len:i32", "void", "", b))
}

private fun heapDefaultEscapes(s: Suite) {
    val m = heapModule()
    val b = ArrayList<IrInstr>()
    b.add(IrNullary("o", irOpInfo("default")))
    s.rejects("heap.defaultReturned",
        "register %o of non-null type holds 'default': it may only be stored",
        heapFn(m, "o:ref<A>", "ref<A>", "o", b))
}
