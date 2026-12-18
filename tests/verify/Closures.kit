// Verifier rejections for closures (old integration_closures.cpp), and for struct
// layout and byref rules (old integration_structs.cpp, struct_verifier_rejects).
// Parse-error cases are not translated here.

import kit.collection.*
import kit.core.*

fun runClosures(s: Suite) {
    closuresReservedClassName(s)
    closuresCaptureCalledDirectly(s)
    closuresExternWithCaptures(s)
    closuresExternWrapped(s)
    closuresMustTakeRef(s)
    closuresNoThisTypeParams(s)
    closuresCaptureCountMismatch(s)
    closuresCaptureTypeMismatch(s)
    closuresClosureSignatureMismatch(s)
    closuresCapInNonCapturing(s)
    closuresCapFromOtherParam(s)
    closureZeroCaptureNewAccepts(s)
    closuresCapIndexOutOfRange(s)
    closuresCapTypeMismatch(s)
    closureCallNotFunction(s)
    closureCallArity(s)
    closureCallReturnsVoid(s)
    closureCallReadBeforeWrite(s)
    structsSizeTooSmall(s)
    structsSizeNotMultiple(s)
    structsRefFieldUnknownClass(s)
    structsBadHash(s)
    structsRefFieldNotPrimitive(s)
    structsByrefReturn(s)
    structsByrefClassField(s)
    structsByrefArray(s)
    structsByrefReadBeforeWrite(s)
    structsReadonlyFieldByref(s)
    structsViewOverImmutable(s)
    structsFieldLoadOnStruct(s)
    structsWidthFollowsField(s)
    boxesAccepted(s)
    boxesWrongTraits(s)
    boxesTwoBoxes(s)
    boxesExtraField(s)
    boxesFieldType(s)
    boxesExtended(s)
    boxesNotValue(s)
    boxesUnknownStruct(s)
    refFieldsAccepted(s)
    refFieldsMisaligned(s)
    refFieldsOverlap(s)
    refFieldsAlignment(s)
    refFieldsView(s)
    genericStructsAccepted(s)
    genericStructsNeedEquality(s)
    genericStructsSized(s)
    genericStructsArgCount(s)
    genericStructsBound(s)
    genericStructsMemberArgs(s)
    genericStructsNestedLayout(s)
    genericStructsBoxParams(s)
}

// ---- helpers (file-private, prefixed to avoid clashes) ---------------------

// A function with `captures` after its return type.
private fun clCapFun(m: IrModule, name: String, ret: String, params: String, locals: String, caps: String): IrFunction {
    val f = addFun(m, name, ret, params, locals)
    for (c in items(caps)) f.captures.add(ty(c))
    return f
}

// `%d = closure.new body[params](caps)`; `params` is the callee's full signature,
// environment parameter included.
private fun clNew(d: String, body: String, params: String, caps: String): IrInstr =
    IrCall(d, irOpInfo("closure.new"), declTarget(body, params), items(caps))

// `%d = closure.call %f(args)`; `d` is "" for no result.
private fun clCall(d: String, f: String, args: String): IrInstr =
    IrCall(if (d.isEmpty()) null else d, irOpInfo("closure.call"), IrRegTarget(f), items(args))

// A struct `P` of size 8, align 4, with x at 0 and y at 4.
private fun clStructP(m: IrModule) {
    val p = IrStruct("P", 8, 4)
    p.fields.add(IrStructField("x", ty("i32"), 0))
    p.fields.add(IrStructField("y", ty("i32"), 4))
    m.structs.add(p)
}

private fun clStruct(m: IrModule, name: String, size: Int, align: Int, field: String, ftype: String, offset: Int) {
    val p = IrStruct(name, size, align)
    p.fields.add(IrStructField(field, ty(ftype), offset))
    m.structs.add(p)
}

// A closure-returning `main` whose only body is `%f = closure.new <body>(caps)`.
private fun clMainReturningClosure(m: IrModule, body: IrInstr) {
    val e = addBlock(addFun(m, "main", "ref<fn<() -> i32>>", "", "f:ref<fn<() -> i32>>"), "entry")
    e.add(body)
    e.add(ret("f"))
}

// `fun lam(%env: ref): i32 captures i32` reading capture 0 into %x.
private fun clCapturingLam(m: IrModule) {
    val lam = clCapFun(m, "lam", "i32", "env:ref", "x:i32", "i32")
    val e = addBlock(lam, "entry")
    e.add(IrClosureCap("x", "env", 0))
    e.add(ret("x"))
}

// ---- closures ---------------------------------------------------------------

private fun closuresReservedClassName(s: Suite) {
    val m = IrModule()
    addClass(m, "fn", "")
    s.rejects("closures.reservedClassName", "reserved", m)
}

private fun closuresCaptureCalledDirectly(s: Suite) {
    val m = IrModule()
    clCapturingLam(m)
    val e = addBlock(addFun(m, "main", "i32", "r:ref", "y:i32"), "entry")
    e.add(call("y", "lam", "ref", "r"))
    e.add(ret("y"))
    s.rejects("closures.capturingCalledDirectly", "cannot directly call capturing closure", m)
}

private fun closuresExternWithCaptures(s: Suite) {
    val m = IrModule()
    val ext = IrFunction("ext", ty("i32"), BindingKind.Native)
    ext.params.addAll(regs("env:ref"))
    ext.captures.add(ty("i32"))
    m.functions.add(ext)
    s.rejects("closures.externWithCaptures", "extern function cannot have captures", m)
}

private fun closuresExternWrapped(s: Suite) {
    val m = IrModule()
    val ext = IrFunction("ext", ty("i32"), BindingKind.Native)
    ext.params.addAll(regs("env:ref"))
    m.functions.add(ext)
    clMainReturningClosure(m, clNew("f", "ext", "ref", ""))
    s.rejects("closures.externWrapped", "extern function 'ext' cannot be wrapped in a closure", m)
}

private fun closuresMustTakeRef(s: Suite) {
    val m = IrModule()
    val bad = addBlock(addFun(m, "bad", "i32", "", "k:i32"), "entry")
    bad.add(constInt("k", "const.i32", 1L))
    bad.add(ret("k"))
    clMainReturningClosure(m, clNew("f", "bad", "", ""))
    s.rejects("closures.bodyMustTakeRef", "must take 'ref' as its first parameter", m)
}

private fun closuresNoThisTypeParams(s: Suite) {
    val m = IrModule()
    val box = addClass(m, "Box", "")
    box.typeParams.add(IrTypeParam("T", null, false))
    addField(box, "v", "#T")
    val mf = addFun(m, "m", "#T", "this:ref<Box<#T>>", "v:#T")
    mf.typeParams.add(IrTypeParam("T", null, true))
    val e = addBlock(mf, "entry")
    e.add(fieldLoad("v", "field.load.t", "this", "Box<#T>", "v"))
    e.add(ret("v"))
    val body = IrCall("f", irOpInfo("closure.new"), IrDeclTarget(IrQualName("m", tys("i32")), IrSignature(tys("ref<Box<#T>>"))), ArrayList<String>())
    clMainReturningClosure(m, body)
    s.rejects("closures.thisTypeParams", "cannot have 'this' type parameters", m)
}

private fun closuresCaptureCountMismatch(s: Suite) {
    val m = IrModule()
    clCapturingLam(m)
    clMainReturningClosure(m, clNew("f", "lam", "ref", ""))
    s.rejects("closures.captureCountMismatch", "expects 1 capture(s), got 0", m)
}

private fun closuresCaptureTypeMismatch(s: Suite) {
    val m = IrModule()
    clCapturingLam(m)
    val e = addBlock(addFun(m, "main", "ref<fn<() -> i32>>", "", "b:bool; f:ref<fn<() -> i32>>"), "entry")
    e.add(IrConst("b", irOpInfo("const.bool"), IrBoolImm(true)))
    e.add(clNew("f", "lam", "ref", "b"))
    e.add(ret("f"))
    s.rejects("closures.captureTypeMismatch", "has type bool, expected i32", m)
}

private fun closuresClosureSignatureMismatch(s: Suite) {
    val m = IrModule()
    val lam = addBlock(addFun(m, "lam", "i32", "env:ref; x:i32", ""), "entry")
    lam.add(ret("x"))
    val e = addBlock(addFun(m, "main", "ref<fn<(i64) -> i32>>", "", "f:ref<fn<(i64) -> i32>>"), "entry")
    e.add(clNew("f", "lam", "ref; i32", ""))
    e.add(ret("f"))
    s.rejects("closures.signatureMismatch", "expected ref<fn<(i32) -> i32>>", m)
}

private fun closuresCapInNonCapturing(s: Suite) {
    val m = IrModule()
    val e = addBlock(addFun(m, "f", "i32", "env:ref", "x:i32"), "entry")
    e.add(IrClosureCap("x", "env", 0))
    e.add(ret("x"))
    s.rejects("closures.capInNonCapturing", "'closure.cap' used in non-capturing function", m)
}

private fun closuresCapFromOtherParam(s: Suite) {
    val m = IrModule()
    val e = addBlock(clCapFun(m, "f", "i32", "env:ref; other:ref", "x:i32", "i32"), "entry")
    e.add(IrClosureCap("x", "other", 0))
    e.add(ret("x"))
    s.rejects("closures.capFromOtherParam", "'closure.cap' must read from parameter 0", m)
}

private fun closuresCapIndexOutOfRange(s: Suite) {
    val m = IrModule()
    val e = addBlock(clCapFun(m, "f", "i32", "env:ref", "x:i32", "i32"), "entry")
    e.add(IrClosureCap("x", "env", 1))
    e.add(ret("x"))
    s.rejects("closures.capIndexOutOfRange", "closure capture index 1 out of range", m)
}

private fun closuresCapTypeMismatch(s: Suite) {
    val m = IrModule()
    val e = addBlock(clCapFun(m, "f", "i64", "env:ref", "x:i64", "i32"), "entry")
    e.add(IrClosureCap("x", "env", 0))
    e.add(ret("x"))
    s.rejects("closures.capTypeMismatch", "has type i64, expected i32", m)
}

private fun closureCallNotFunction(s: Suite) {
    val m = IrModule()
    val e = addBlock(addFun(m, "main", "void", "r:ref", ""), "entry")
    e.add(clCall("", "r", ""))
    e.add(retVoid())
    s.rejects("closures.callNotFunction", "expected a function type", m)
}

private fun closureCallArity(s: Suite) {
    val m = IrModule()
    val e = addBlock(addFun(m, "main", "i32", "f:ref<fn<(i32) -> i32>>", "r:i32"), "entry")
    e.add(clCall("r", "f", ""))
    e.add(ret("r"))
    s.rejects("closures.callArity", "expects 1 argument(s), got 0", m)
}

private fun closureCallReturnsVoid(s: Suite) {
    val m = IrModule()
    val e = addBlock(addFun(m, "main", "i32", "f:ref<fn<() -> void>>", "r:i32"), "entry")
    e.add(clCall("r", "f", ""))
    e.add(ret("r"))
    s.rejects("closures.callReturnsVoid", "closure returns void; cannot assign its result", m)
}

private fun closureCallReadBeforeWrite(s: Suite) {
    val m = IrModule()
    val e = addBlock(addFun(m, "main", "void", "", "f:ref<fn<() -> void>>"), "entry")
    e.add(clCall("", "f", ""))
    e.add(retVoid())
    s.rejects("closures.callReadBeforeWrite", "register %f may be read before it is written", m)
}

// ---- structs (struct_verifier_rejects) --------------------------------------

private fun structsSizeTooSmall(s: Suite) {
    val m = IrModule()
    clStruct(m, "P", 4, 4, "x", "i64", 0)
    s.rejects("closures.structSizeTooSmall", "past the size", m)
}

private fun structsSizeNotMultiple(s: Suite) {
    val m = IrModule()
    clStruct(m, "P", 6, 4, "x", "i32", 0)
    s.rejects("closures.structSizeNotMultiple", "not a multiple", m)
}

private fun structsBadHash(s: Suite) {
    val m = IrModule()
    addBlock(addFun(m, "f", "void", "", ""), "entry").add(retVoid())
    val st = IrStruct("P", 4, 4)
    st.fields.add(IrStructField("x", ty("i32"), 0))
    st.hash = declTarget("f", "")
    m.structs.add(st)
    s.rejects("closures.structBadHash", "does not have the signature of its hash function", m)
}

private fun structsRefFieldUnknownClass(s: Suite) {
    val m = IrModule()
    clStruct(m, "P", 8, 8, "x", "ref<P>", 0)
    s.rejects("closures.structRefFieldUnknownClass", "struct field P.x has type ref<P>, which names an unknown class", m)
}

private fun structsRefFieldNotPrimitive(s: Suite) {
    val m = IrModule()
    val c = addClass(m, "C", "")
    addField(c, "v", "i32")
    clStruct(m, "P", 8, 8, "x", "ref<C>", 0)
    // A reference field is allowed, but the runtime cannot compare one byte by byte.
    s.rejects("closures.structRefFieldNeedsEquality", "struct 'P' holds references, so it needs an 'equals' function", m)
    s.also("struct 'P' holds references, so it needs a 'hash' function")
}

private fun structsByrefReturn(s: Suite) {
    val m = IrModule()
    clStructP(m)
    val e = addBlock(addFun(m, "f", "byref<struct<P>>", "p:byref<struct<P>>", ""), "entry")
    e.add(ret("p"))
    s.rejects("closures.structByrefReturn", "cannot return a byref", m)
}

private fun structsByrefClassField(s: Suite) {
    val m = IrModule()
    clStructP(m)
    val c = addClass(m, "C", "")
    addField(c, "r", "byref<i32>")
    s.rejects("closures.structByrefClassField", "has type byref<i32>", m)
}

private fun structsByrefArray(s: Suite) {
    val m = IrModule()
    clStructP(m)
    val e = addBlock(addFun(m, "f", "void", "", "a:ref<Array<byref<i32>>>"), "entry")
    e.add(retVoid())
    s.rejects("closures.structByrefArray", "array of byrefs", m)
}

private fun structsByrefReadBeforeWrite(s: Suite) {
    val m = IrModule()
    clStructP(m)
    val e = addBlock(addFun(m, "f", "void", "", "r:byref<struct<P>>; v:struct<P>"), "entry")
    e.add(IrUnary("v", irOpInfo("ref.load.t"), "r"))
    e.add(retVoid())
    s.rejects("closures.structByrefReadBeforeWrite", "read before it is written", m)
}

private fun structsReadonlyFieldByref(s: Suite) {
    val m = IrModule()
    clStructP(m)
    val c = addClass(m, "C", "")
    addReadonlyField(c, "p", "struct<P>")
    val e = addBlock(addFun(m, "f", "void", "c:ref<C>", "r:byref<struct<P>>"), "entry")
    e.add(IrFieldOp("r", irOpInfo("ref.field"), "c", IrMemberRef("C", "p")))
    e.add(retVoid())
    s.rejects("closures.structReadonlyFieldByref", "is readonly", m)
}

private fun structsViewOverImmutable(s: Suite) {
    val m = IrModule()
    clStructP(m)
    val e = addBlock(addFun(m, "f", "void", "b:ref<ImmutableArray<u8>>", "r:byref<struct<P>>; z:i32"), "entry")
    e.add(constInt("z", "const.i32", 0L))
    e.add(IrBinary("r", irOpInfo("ref.view"), "b", IrOperand.reg("z")))
    e.add(retVoid())
    s.rejects("closures.structViewOverImmutable", "needs a mutable array", m)
}

private fun structsFieldLoadOnStruct(s: Suite) {
    val m = IrModule()
    clStructP(m)
    val e = addBlock(addFun(m, "f", "void", "c:ref", "v:i32"), "entry")
    e.add(fieldLoad("v", "field.load.i32", "c", "P", "x"))
    e.add(retVoid())
    s.rejects("closures.structFieldLoadOnStruct", "use 'ref.field'", m)
}

private fun structsWidthFollowsField(s: Suite) {
    val m = IrModule()
    clStructP(m)
    val e = addBlock(addFun(m, "f", "void", "r:byref<i32>", "v:i64"), "entry")
    e.add(IrUnary("v", irOpInfo("ref.load.i64"), "r"))
    e.add(retVoid())
    s.rejects("closures.structWidthFollowsField", "accesses i64", m)
}

// ---- boxes (docs/language/structs.md §4) ------------------------------------

// `Any`, `ValueType` and struct `P` (two i32s), for the box cases.
private fun boxBase(m: IrModule) {
    addInterface(m, "Any")
    addInterface(m, "ValueType")
    clStructP(m)
}

// `class NAME` with `box TYPE value` and `field value: TYPE`; `traits` is "ValueType" (a struct's box: it implements
// ValueType and Any), "Any", or "" for none.
private fun boxClassOf(m: IrModule, name: String, traits: String, type: String): IrClass {
    val c = addClass(m, name, "")
    if (traits == "ValueType") c.ifaceImpls.add(IrIfaceImpl(IrQualName("ValueType", noTypes())))
    if (!traits.isEmpty()) c.ifaceImpls.add(IrIfaceImpl(IrQualName("Any", noTypes())))
    addField(c, "value", type)
    c.boxOf = ty(type)
    c.boxField = "value"
    return c
}

private fun boxesAccepted(s: Suite) {
    val m = IrModule()
    boxBase(m)
    boxClassOf(m, "P.__box", "ValueType", "struct<P>")
    boxClassOf(m, "Int.__box", "Any", "i32")
    s.accepts("boxes.accepted", m)
}

private fun boxesWrongTraits(s: Suite) {
    val m = IrModule()
    boxBase(m)
    boxClassOf(m, "P.__box", "Any", "struct<P>")
    boxClassOf(m, "Int.__box", "", "i32")
    s.rejects("boxes.wrongTraits", "box 'P.__box' must implement ValueType and Any and have no superclass", m)
    s.also("box 'Int.__box' must implement Any and have no superclass")
}

private fun boxesTwoBoxes(s: Suite) {
    val m = IrModule()
    boxBase(m)
    boxClassOf(m, "P.__box", "ValueType", "struct<P>")
    boxClassOf(m, "Lookalike", "ValueType", "struct<P>")
    s.rejects("boxes.twoBoxes", "struct<P> has two boxes, 'P.__box' and 'Lookalike'", m)
}

private fun boxesExtraField(s: Suite) {
    val m = IrModule()
    boxBase(m)
    addField(boxClassOf(m, "P.__box", "ValueType", "struct<P>"), "extra", "i32")
    s.rejects("boxes.extraField", "must have exactly one field, 'value: struct<P>'", m)
}

private fun boxesFieldType(s: Suite) {
    val m = IrModule()
    boxBase(m)
    val c = boxClassOf(m, "P.__box", "ValueType", "struct<P>")
    c.fields.clear()
    addField(c, "value", "i64")
    c.boxField = "value"
    s.rejects("boxes.fieldType", "must have exactly one field, 'value: struct<P>'", m)
}

private fun boxesExtended(s: Suite) {
    val m = IrModule()
    boxBase(m)
    boxClassOf(m, "P.__box", "ValueType", "struct<P>")
    addClass(m, "Sub", "P.__box")
    s.rejects("boxes.extended", "class 'Sub' cannot have a superclass ('P.__box'); use traits", m)
}

private fun boxesNotValue(s: Suite) {
    val m = IrModule()
    boxBase(m)
    boxClassOf(m, "S.__box", "Any", "ref<Any>")
    boxClassOf(m, "O.__box", "Any", "i32?")
    s.rejects("boxes.notValue", "box 'S.__box' holds ref<Any>, not a value type", m)
    s.also("box 'O.__box' holds i32?, not a value type")
}

private fun boxesUnknownStruct(s: Suite) {
    val m = IrModule()
    boxBase(m)
    boxClassOf(m, "Q.__box", "ValueType", "struct<Q>")
    s.rejects("boxes.unknownStruct", "box 'Q.__box' holds unknown struct<Q>", m)
}

// ---- reference fields (docs/language/structs.md §7) ---------------------------

// Struct `N` (a `ref<String>` at `refAt`, an i32 at `intAt`; size, alignment) with
// equality functions, so only the case's own point is wrong.
private fun refStruct(m: IrModule, size: Int, align: Int, refAt: Int, intAt: Int): IrStruct {
    val st = IrStruct("N", size, align)
    st.fields.add(IrStructField("s", ty("ref<String>"), refAt))
    st.fields.add(IrStructField("n", ty("i32"), intAt))
    val eq = addFun(m, "N.eq", "bool", "a:struct<N>; b:struct<N>", "r:bool")
    val ee = addBlock(eq, "entry")
    ee.add(constInt("r", "const.bool", 1L))
    ee.add(ret("r"))
    val hash = addFun(m, "N.hash", "u64", "a:struct<N>", "r:u64; h:i64")
    val he = addBlock(hash, "entry")
    he.add(constInt("h", "const.i64", 0L))
    he.add(IrUnary("r", irOpInfo("i64.to.u64"), "h"))
    he.add(ret("r"))
    st.equals = declTarget("N.eq", "struct<N>; struct<N>")
    st.hash = declTarget("N.hash", "struct<N>")
    m.structs.add(st)
    return st
}

private fun refFieldsAccepted(s: Suite) {
    val m = IrModule()
    refStruct(m, 16, 8, 0, 8)
    // Read and write the reference through a byref.
    val f = addFun(m, "f", "ref<String>", "v:struct<N>", "p:byref<struct<N>>; q:byref<ref<String>>; r:ref<String>")
    val e = addBlock(f, "entry")
    e.add(IrUnary("p", irOpInfo("ref.local"), "v"))
    e.add(IrFieldOp("q", irOpInfo("ref.field"), "p", IrMemberRef("N", "s")))
    e.add(IrUnary("r", irOpInfo("ref.load.ref"), "q"))
    e.add(IrEffect(irOpInfo("ref.store.ref"), IrArgs.of("q", "r")))
    e.add(ret("r"))
    s.accepts("refFields.accepted", m)
}

private fun refFieldsMisaligned(s: Suite) {
    val m = IrModule()
    refStruct(m, 16, 8, 4, 0)
    s.rejects("refFields.misaligned", "struct field N.s is a reference at offset 4, which is not a multiple of 8", m)
}

private fun refFieldsOverlap(s: Suite) {
    val m = IrModule()
    refStruct(m, 8, 8, 0, 4)
    s.rejects("refFields.overlap", "struct fields N.s and n overlap, and one of them holds a reference", m)
}

private fun refFieldsAlignment(s: Suite) {
    val m = IrModule()
    refStruct(m, 16, 4, 0, 8)
    s.rejects("refFields.alignment", "struct 'N' holds references, so its alignment must be 8", m)
}

private fun refFieldsView(s: Suite) {
    val m = IrModule()
    refStruct(m, 16, 8, 0, 8)
    val e = addBlock(addFun(m, "f", "void", "b:ref<Array<u8>>", "r:byref<struct<N>>; z:i32"), "entry")
    e.add(constInt("z", "const.i32", 0L))
    e.add(bin("r", "ref.view", "b", "z"))
    e.add(retVoid())
    s.rejects("refFields.view", "'ref.view' cannot view bytes as struct<N>, which holds references", m)
}

// `struct Pair<#A, #B>` (laid out per instantiation) with its generic equality functions, if `eq`.
private fun genericPair(m: IrModule, eq: Boolean): IrStruct {
    val st = IrStruct("Pair", 0, 0)
    st.typeParams.add(IrTypeParam("A", null, false))
    st.typeParams.add(IrTypeParam("B", null, false))
    st.fields.add(IrStructField("first", ty("#A"), 0))
    st.fields.add(IrStructField("second", ty("#B"), 0))
    m.structs.add(st)
    if (!eq) return st
    val self = "struct<Pair<#A, #B>>"
    val ef = addFun(m, "Pair.eq", "bool", "a:$self; b:$self", "r:bool")
    ef.typeParams.add(IrTypeParam("A", null, false))
    ef.typeParams.add(IrTypeParam("B", null, false))
    val ee = addBlock(ef, "entry")
    ee.add(constInt("r", "const.bool", 1L))
    ee.add(ret("r"))
    val hf = addFun(m, "Pair.hash", "u64", "a:$self", "r:u64; h:i64")
    hf.typeParams.add(IrTypeParam("A", null, false))
    hf.typeParams.add(IrTypeParam("B", null, false))
    val he = addBlock(hf, "entry")
    he.add(constInt("h", "const.i64", 0L))
    he.add(IrUnary("r", irOpInfo("i64.to.u64"), "h"))
    he.add(ret("r"))
    st.equals = declTarget("Pair.eq", "$self; $self")
    st.hash = declTarget("Pair.hash", self)
    return st
}

private fun genericStructsAccepted(s: Suite) {
    val m = IrModule()
    genericPair(m, true)
    // A closed instantiation: its fields have the arguments' types.
    val f = addFun(m, "f", "ref<String>", "v:struct<Pair<i32, String>>",
        "p:byref<struct<Pair<i32, String>>>; q:byref<ref<String>>; r:ref<String>")
    val e = addBlock(f, "entry")
    e.add(IrUnary("p", irOpInfo("ref.local"), "v"))
    e.add(IrFieldOp("q", irOpInfo("ref.field"), "p", IrMemberRef("Pair<i32, String>", "second")))
    e.add(IrUnary("r", irOpInfo("ref.load.ref"), "q"))
    e.add(ret("r"))
    // An open one in generic code: `byref<#T>` and `ref.load.t`.
    val g = addFun(m, "g", "#T", "v:struct<Pair<#T, i64>>", "p:byref<struct<Pair<#T, i64>>>; q:byref<#T>; r:#T")
    g.typeParams.add(IrTypeParam("T", null, false))
    val ge = addBlock(g, "entry")
    ge.add(IrUnary("p", irOpInfo("ref.local"), "v"))
    ge.add(IrFieldOp("q", irOpInfo("ref.field"), "p", IrMemberRef("Pair<#T, i64>", "first")))
    ge.add(IrUnary("r", irOpInfo("ref.load.t"), "q"))
    ge.add(ret("r"))
    // Its box is generic in the same parameters.
    addInterface(m, "Any")
    addInterface(m, "ValueType")
    val box = boxClassOf(m, "Pair.__box", "ValueType", "struct<Pair<#X, #Y>>")
    box.typeParams.add(IrTypeParam("X", null, false))
    box.typeParams.add(IrTypeParam("Y", null, false))
    // A non-generic struct holding an instantiation, laid out sequentially: 16 bytes, aligned to 8.
    val l = IrStruct("L", 16, 8)
    l.fields.add(IrStructField("p", ty("struct<Pair<i32, i64>>"), 0))
    val lf = addFun(m, "L.eq", "bool", "a:struct<L>; b:struct<L>", "r:bool")
    val le = addBlock(lf, "entry")
    le.add(constInt("r", "const.bool", 1L))
    le.add(ret("r"))
    val lh = addFun(m, "L.hash", "u64", "a:struct<L>", "r:u64; h:i64")
    val lhe = addBlock(lh, "entry")
    lhe.add(constInt("h", "const.i64", 0L))
    lhe.add(IrUnary("r", irOpInfo("i64.to.u64"), "h"))
    lhe.add(ret("r"))
    l.equals = declTarget("L.eq", "struct<L>; struct<L>")
    l.hash = declTarget("L.hash", "struct<L>")
    m.structs.add(l)
    s.accepts("genericStructs.accepted", m)
}

private fun genericStructsNeedEquality(s: Suite) {
    val m = IrModule()
    genericPair(m, false)
    s.rejects("genericStructs.needEquality", "generic struct 'Pair' needs an 'equals' function", m)
    s.also("generic struct 'Pair' needs a 'hash' function")
}

private fun genericStructsSized(s: Suite) {
    val m = IrModule()
    val st = genericPair(m, true)
    val sized = IrStruct("Pair", 8, 4)
    sized.typeParams.addAll(st.typeParams)
    sized.fields.add(IrStructField("first", ty("#A"), 0))
    sized.fields.add(IrStructField("second", ty("#B"), 4))
    sized.equals = st.equals
    sized.hash = st.hash
    m.structs.clear()
    m.structs.add(sized)
    s.rejects("genericStructs.sized", "generic struct 'Pair' must have size and alignment 0", m)
    s.also("struct field Pair.second has offset 4, a generic struct's fields have offset 0")
}

private fun genericStructsArgCount(s: Suite) {
    val m = IrModule()
    genericPair(m, true)
    val f = addFun(m, "f", "void", "v:struct<Pair<i32>>", "")
    addBlock(f, "entry").add(IrRet(null))
    s.rejects("genericStructs.argCount", "names struct 'Pair' with 1 type argument(s), it takes 2", m)
}

private fun genericStructsBound(s: Suite) {
    val m = IrModule()
    val st = genericPair(m, true)
    addInterface(m, "Any")
    st.typeParams[0] = IrTypeParam("A", ty("ref<Any>"), false)
    s.rejects("genericStructs.bound", "struct 'Pair': type parameter 'A' cannot have a bound", m)
}

private fun genericStructsMemberArgs(s: Suite) {
    val m = IrModule()
    genericPair(m, true)
    val f = addFun(m, "f", "void", "v:struct<Pair<i64, i32>>", "p:byref<struct<Pair<i64, i32>>>; q:byref<i32>")
    val e = addBlock(f, "entry")
    e.add(IrUnary("p", irOpInfo("ref.local"), "v"))
    e.add(IrFieldOp("q", irOpInfo("ref.field"), "p", IrMemberRef("Pair<i32, i64>", "first")))
    e.add(IrRet(null))
    s.rejects("genericStructs.memberArgs", "expected byref<struct<Pair<i32, i64>>>", m)
}

private fun genericStructsNestedLayout(s: Suite) {
    val m = IrModule()
    genericPair(m, true)
    // Pair<i32, i64> takes 16 bytes (i32 at 0, i64 at 8), not 12.
    clStruct(m, "L", 12, 4, "p", "struct<Pair<i32, i64>>", 0)
    s.rejects("genericStructs.nestedLayout", "struct field L.p ends at byte 16, past the size 12", m)
}

private fun genericStructsBoxParams(s: Suite) {
    val m = IrModule()
    genericPair(m, true)
    addInterface(m, "Any")
    addInterface(m, "ValueType")
    val box = boxClassOf(m, "Pair.__box", "ValueType", "struct<Pair<#X, #X>>")
    box.typeParams.add(IrTypeParam("X", null, false))
    s.rejects("genericStructs.boxParams", "a generic struct's box takes its type parameters, unbounded", m)
}

// closures_zero_capture_singleton (integration/closures.cpp): a non-capturing lambda makes a closure.
private fun closureZeroCaptureNewAccepts(s: Suite) {
    val m = IrModule()
    val lam = addFun(m, "zero", "i32", "env:ref; x:i32", "y:i32")
    val lb = addBlock(lam, "entry")
    lb.add(binImm("y", "add.i32", "x", 7))
    lb.add(ret("y"))
    val f = addFun(m, "get_zero", "ref<fn<(i32) -> i32>>", "", "f:ref<fn<(i32) -> i32>>")
    val e = addBlock(f, "entry")
    e.add(closureNew("f", "zero", "ref; i32", ""))
    e.add(ret("f"))
    s.accepts("closures.zeroCaptureSingleton", m)
}
