// Verifier rules for generics (old integration_generics.cpp, generics_verifier_rejects
// and generics_eq_hash_verifier): type arguments and bounds, `.t` operations, type
// parameters as values, bounded calls, call type arguments, `this` parameters,
// generic virtual methods, overrides and `call.t`. Parse-error cases are not here.

import kit.collection.*
import kit.core.*

fun runGenerics(s: Suite) {
    genericsRawClassArgs(s)
    genericsTooManyTypeArgs(s)
    genericsBoundedTypeArg(s)
    genericsFieldLoadTConcrete(s)
    genericsFieldLoadConcreteOnParam(s)
    genericsArrayLoadRefOnParam(s)
    genericsArrayLoadTBounded(s)
    genericsEqRefOnUnbounded(s)
    genericsConstNullUnbounded(s)
    genericsConstNullNonNullBounded(s)
    genericsConstNullNullableAccepts(s)
    genericsReturnOtherParam(s)
    genericsReturnParamAsI32(s)
    genericsReturnNullableParam(s)
    genericsIfaceCallBoundedAccepts(s)
    genericsIfaceCallUnbounded(s)
    genericsIfaceCallWrongBound(s)
    genericsInvariantInstantiation(s)
    genericsCallTypeArgCount(s)
    genericsCallTypeArgWrongParam(s)
    genericsCallTypeArgNullable(s)
    genericsCallTypeArgNotWithinBound(s)
    genericsThisParamMismatch(s)
    genericsThisParamNotRef(s)
    genericsExternGeneric(s)
    genericsTypeParamShadowsClassAccepts(s)
    genericsTypeParamShadowsClass(s)
    genericsBoundNotRef(s)
    genericsGenericVirtual(s)
    genericsImplReturnMismatch(s)
    genericsUninitializedTRegister(s)
    genericsEqHashRefArgs(s)
    genericsEqHashMixedArgs(s)
    genericsEqHashHashCodeBool(s)
    genericsEqHashOtherMethod(s)
    genericsEqHashEqualsOneArg(s)
    genericsEqHashNonnullAccepts(s)
    genericsEqHashNonnullNotRef(s)
}

// ---- shared pieces ---------------------------------------------------------

// The prelude of the old rejection cases: Getter<#T>, Box<#T>, Bounded<#T: ref<Getter<i32>>>, Plain.
private fun genericsDecls(m: IrModule) {
    val g = IrClass("Getter", true, false, null)
    addTp(g.typeParams, "T", "")
    addVirtual(g, "get", "", "#T", "")
    m.classes.add(g)
    addField(declClass(m, "Box", "T", ""), "value", "#T")
    addField(declClass(m, "Bounded", "T", "ref<Getter<i32>>"), "g", "#T")
    addField(declClass(m, "Plain", "", ""), "x", "i32")
}

// A class with at most one type parameter ("" for none); `bound` is "" for none.
private fun declClass(m: IrModule, name: String, tp: String, bound: String): IrClass {
    val c = IrClass(name, false, false, null)
    if (!tp.isEmpty()) addTp(c.typeParams, tp, bound)
    m.classes.add(c)
    return c
}

// Appends `#name`, bounded by `bound` ("" for none).
private fun addTp(list: ArrayList<IrTypeParam>, name: String, bound: String) {
    list.add(IrTypeParam(name, if (bound.isEmpty()) null else ty(bound), false))
}

// A `this #name` type parameter, bound by the receiver.
private fun addThisTp(list: ArrayList<IrTypeParam>, name: String) {
    list.add(IrTypeParam(name, null, true))
}

// `[%d = ]call name<typeArgs>(args)` for a generic function `name(...: #T)`. The open
// signature of a direct callee is its full parameter list, so it is spelled `[#T]`.
private fun callTa(d: String, name: String, typeArgs: String, args: String): IrInstr =
    IrCall(if (d.isEmpty()) null else d, irOpInfo("call"),
        IrDeclTarget(IrQualName(name, tys(typeArgs)), IrSignature(tys("#T"))), items(args))

// A virtual method whose implementation takes its receiver first: `implSig` is the
// implementation's open signature including the receiver (`ref<C>`), `params` excludes it.
private fun addVirt(c: IrClass, name: String, params: String, ret: String, impl: String, implSig: String) {
    c.vdecls.add(IrVMethod(name, tys(params), ty(ret), declTarget(impl, implSig)))
}

// The `Any` trait of the equality and hashing cases.
private fun genericsAnyDecls(m: IrModule) {
    val any = addInterface(m, "Any")
    addVirt(any, "equals", "ref<Any>", "bool", "Any.equals", "ref<Any>; ref<Any>")
    addVirt(any, "hashCode", "", "u64", "Any.hashCode", "ref<Any>")
    addVirt(any, "other", "", "u64", "Any.hashCode", "ref<Any>")
    val eq = addBlock(addFun(m, "Any.equals", "bool", "a:ref<Any>; b:ref<Any>", "r:bool"), "entry")
    eq.add(IrBinary("r", irOpInfo("eq.ref"), "a", IrOperand.reg("b")))
    eq.add(ret("r"))
    val hash = addBlock(addFun(m, "Any.hashCode", "u64", "a:ref<Any>", "r:u64; c:i64"), "entry")
    hash.add(IrConst("c", irOpInfo("const.i64"), IrIntImm(0L)))
    hash.add(IrUnary("r", irOpInfo("i64.to.u64"), "c"))
    hash.add(ret("r"))
}

// ---- generics.verifier_rejects ----------------------------------------------

private fun genericsRawClassArgs(s: Suite) {
    val m = IrModule()
    genericsDecls(m)
    val f = addBlock(addFun(m, "f", "void", "b:ref<Box>", ""), "entry")
    f.add(retVoid())
    s.rejects("generics.rawClassArgs",
        "register %b has type ref<Box>, which names class 'Box' with 0 type argument(s), it takes 1", m)
}

private fun genericsTooManyTypeArgs(s: Suite) {
    val m = IrModule()
    genericsDecls(m)
    val f = addBlock(addFun(m, "f", "void", "b:ref<Box<i32, i32>>", ""), "entry")
    f.add(retVoid())
    s.rejects("generics.tooManyTypeArgs", "with 2 type argument(s), it takes 1", m)
}

private fun genericsBoundedTypeArg(s: Suite) {
    val m = IrModule()
    genericsDecls(m)
    val f = addBlock(addFun(m, "f", "void", "b:ref<Bounded<Plain>>", ""), "entry")
    f.add(retVoid())
    s.rejects("generics.boundedTypeArg",
        "has type argument Plain for 'T', which is not within its bound ref<Getter<i32>>", m)
}

// .t only where the width depends on T; concrete ops elsewhere.
private fun genericsFieldLoadTConcrete(s: Suite) {
    val m = IrModule()
    genericsDecls(m)
    val f = addFun(m, "f", "i32", "b:ref<Box<i32>>", "v:i32")
    val e = addBlock(f, "entry")
    e.add(fieldLoad("v", "field.load.t", "b", "Box<i32>", "value"))
    e.add(ret("v"))
    s.rejects("generics.fieldLoadTConcrete",
        "field Box<i32>.value has type i32, so 'field.load.t' cannot be used", m)
}

private fun genericsFieldLoadConcreteOnParam(s: Suite) {
    val m = IrModule()
    genericsDecls(m)
    val f = addFun(m, "f", "#T", "b:ref<Box<#T>>", "v:#T")
    addTp(f.typeParams, "T", "")
    val e = addBlock(f, "entry")
    e.add(fieldLoad("v", "field.load.i32", "b", "Box<#T>", "value"))
    e.add(ret("v"))
    s.rejects("generics.fieldLoadConcreteOnParam",
        "field Box<#T>.value has type #T, whose kind depends on the instantiation: use '.t'", m)
}

private fun genericsArrayLoadRefOnParam(s: Suite) {
    val m = IrModule()
    genericsDecls(m)
    val f = addFun(m, "f", "#T", "a:ref<Array<#T>>", "v:#T")
    addTp(f.typeParams, "T", "")
    val e = addBlock(f, "entry")
    e.add(IrBinary("v", irOpInfo("array.load.ref"), "a", IrOperand.imm(IrIntImm(0L))))
    e.add(ret("v"))
    s.rejects("generics.arrayLoadRefOnParam", "use '.t', not 'array.load.ref'", m)
}

private fun genericsArrayLoadTBounded(s: Suite) {
    val m = IrModule()
    genericsDecls(m)
    val f = addFun(m, "f", "#T", "a:ref<Array<#T>>", "v:#T")
    addTp(f.typeParams, "T", "ref<Plain>")
    val e = addBlock(f, "entry")
    e.add(IrBinary("v", irOpInfo("array.load.t"), "a", IrOperand.imm(IrIntImm(0L))))
    e.add(ret("v"))
    s.rejects("generics.arrayLoadTBounded", "'.t' is only for a type parameter of unknown kind; use .ref", m)
}

// T is not a ref unless bounded; T? is.
private fun genericsEqRefOnUnbounded(s: Suite) {
    val m = IrModule()
    genericsDecls(m)
    val f = addFun(m, "f", "bool", "a:#T; b:#T", "c:bool")
    addTp(f.typeParams, "T", "")
    val e = addBlock(f, "entry")
    e.add(IrBinary("c", irOpInfo("eq.ref"), "a", IrOperand.reg("b")))
    e.add(ret("c"))
    s.rejects("generics.eqRefOnUnbounded", "first operand %a has type #T, expected a ref type", m)
}

private fun genericsConstNullUnbounded(s: Suite) {
    val m = IrModule()
    genericsDecls(m)
    val f = addFun(m, "f", "#T", "", "v:#T")
    addTp(f.typeParams, "T", "")
    val e = addBlock(f, "entry")
    e.add(IrNullary("v", irOpInfo("const.null")))
    e.add(ret("v"))
    s.rejects("generics.constNullUnbounded", "destination %v has type #T, expected a ref type", m)
}

private fun genericsConstNullNonNullBounded(s: Suite) {
    val m = IrModule()
    genericsDecls(m)
    val f = addFun(m, "f", "#T", "", "v:#T")
    addTp(f.typeParams, "T", "ref<Plain>")
    val e = addBlock(f, "entry")
    e.add(IrNullary("v", irOpInfo("const.null")))
    e.add(ret("v"))
    s.rejects("generics.constNullNonNullBounded", "const.null into non-null register %v of type #T", m)
}

private fun genericsConstNullNullableAccepts(s: Suite) {
    val m = IrModule()
    genericsDecls(m)
    val f = addFun(m, "f", "#T?", "", "v:#T?")
    addTp(f.typeParams, "T", "")
    val e = addBlock(f, "entry")
    e.add(IrNullary("v", irOpInfo("const.null")))
    e.add(ret("v"))
    // An unbounded `T?` is an optional, not a reference.
    s.rejects("generics.constNullUnboundedRejects", "expected a ref type", m)
}

// A T value does not go where a concrete type, or another parameter, is expected.
private fun genericsReturnOtherParam(s: Suite) {
    val m = IrModule()
    genericsDecls(m)
    val f = addFun(m, "f", "#U", "a:#T", "")
    addTp(f.typeParams, "T", "")
    addTp(f.typeParams, "U", "")
    addBlock(f, "entry").add(ret("a"))
    s.rejects("generics.returnOtherParam", "return value %a has type #T, expected #U", m)
}

private fun genericsReturnParamAsI32(s: Suite) {
    val m = IrModule()
    genericsDecls(m)
    val f = addFun(m, "f", "i32", "a:#T", "")
    addTp(f.typeParams, "T", "")
    addBlock(f, "entry").add(ret("a"))
    s.rejects("generics.returnParamAsI32", "return value %a has type #T, expected i32", m)
}

private fun genericsReturnNullableParam(s: Suite) {
    val m = IrModule()
    genericsDecls(m)
    val f = addFun(m, "f", "#T", "a:#T?", "")
    addTp(f.typeParams, "T", "")
    addBlock(f, "entry").add(ret("a"))
    s.rejects("generics.returnNullableParam", "return value %a has type #T?, expected #T", m)
}

// ... but a bounded one goes where its bound goes; calls on T need a bound.
private fun genericsIfaceCallBoundedAccepts(s: Suite) {
    val m = IrModule()
    genericsDecls(m)
    val f = addFun(m, "f", "i32", "g:#G", "v:i32")
    addTp(f.typeParams, "G", "ref<Getter<i32>>")
    val e = addBlock(f, "entry")
    e.add(callMember("v", "call.iface", "Getter<i32>", "get", "", "g"))
    e.add(ret("v"))
    s.accepts("generics.ifaceCallBoundedAccepts", m)
}

private fun genericsIfaceCallUnbounded(s: Suite) {
    val m = IrModule()
    genericsDecls(m)
    val f = addFun(m, "f", "i32", "g:#G", "v:i32")
    addTp(f.typeParams, "G", "")
    val e = addBlock(f, "entry")
    e.add(callMember("v", "call.iface", "Getter<i32>", "get", "", "g"))
    e.add(ret("v"))
    s.rejects("generics.ifaceCallUnbounded", "receiver %g has type #G, expected ref<Getter<i32>?>", m)
}

private fun genericsIfaceCallWrongBound(s: Suite) {
    val m = IrModule()
    genericsDecls(m)
    val f = addFun(m, "f", "i32", "g:#G", "v:i32")
    addTp(f.typeParams, "G", "ref<Getter<f64>>")
    val e = addBlock(f, "entry")
    e.add(callMember("v", "call.iface", "Getter<i32>", "get", "", "g"))
    e.add(ret("v"))
    s.rejects("generics.ifaceCallWrongBound", "receiver %g has type #G, expected ref<Getter<i32>?>", m)
}

// Instantiated types are invariant, nullability of arguments included.
private fun genericsInvariantInstantiation(s: Suite) {
    val m = IrModule()
    genericsDecls(m)
    val f = addFun(m, "f", "ref<Box<String?>>", "a:ref<Box<String>>", "")
    addBlock(f, "entry").add(ret("a"))
    s.rejects("generics.invariantInstantiation",
        "return value %a has type ref<Box<String>>, expected ref<Box<String?>>", m)
}

// Call type arguments: count, bounds, substituted parameter types.
private fun addId(m: IrModule) {
    val id = addFun(m, "id", "#T", "x:#T", "")
    addTp(id.typeParams, "T", "")
    addBlock(id, "entry").add(ret("x"))
}

private fun genericsCallTypeArgCount(s: Suite) {
    val m = IrModule()
    genericsDecls(m)
    addId(m)
    val f = addFun(m, "f", "i32", "a:i32", "")
    val e = addBlock(f, "entry")
    e.add(call("a", "id", "#T", "a"))
    e.add(ret("a"))
    s.rejects("generics.callTypeArgCount", "'id' takes 1 type argument(s), got 0", m)
}

private fun genericsCallTypeArgWrongParam(s: Suite) {
    val m = IrModule()
    genericsDecls(m)
    addId(m)
    val f = addFun(m, "f", "i32", "a:i32", "")
    val e = addBlock(f, "entry")
    e.add(callTa("a", "id", "f64", "a"))
    e.add(ret("a"))
    s.rejects("generics.callTypeArgWrongParam", "argument 1 %a has type i32, expected f64", m)
}

private fun genericsCallTypeArgNullable(s: Suite) {
    val m = IrModule()
    genericsDecls(m)
    addId(m)
    val f = addFun(m, "f", "ref<String>", "", "n:ref<String?>; s:ref<String>")
    val e = addBlock(f, "entry")
    e.add(IrNullary("n", irOpInfo("const.null")))
    e.add(callTa("s", "id", "String", "n"))
    e.add(ret("s"))
    s.rejects("generics.callTypeArgNullable", "argument 1 %n has type ref<String?>, expected ref<String>", m)
}

private fun genericsCallTypeArgNotWithinBound(s: Suite) {
    val m = IrModule()
    genericsDecls(m)
    val g = addFun(m, "g", "void", "x:#T", "")
    addTp(g.typeParams, "T", "ref<Getter<i32>>")
    addBlock(g, "entry").add(retVoid())
    val f = addFun(m, "f", "void", "a:ref<Plain>", "")
    val e = addBlock(f, "entry")
    e.add(callTa("", "g", "Plain", "a"))
    e.add(retVoid())
    s.rejects("generics.callTypeArgNotWithinBound",
        "type argument Plain for 'T' is not within its bound ref<Getter<i32>>", m)
}

// `this` type parameters must be the receiver class's.
private fun genericsThisParamMismatch(s: Suite) {
    val m = IrModule()
    genericsDecls(m)
    val f = addFun(m, "Box.get", "#U", "this:ref<Box<#U>>", "v:#U")
    addThisTp(f.typeParams, "U")
    val e = addBlock(f, "entry")
    e.add(fieldLoad("v", "field.load.t", "this", "Box<#U>", "value"))
    e.add(ret("v"))
    s.rejects("generics.thisParamMismatch",
        "'this' type parameters need a first parameter of type ref<C<...>>", m)
}

private fun genericsThisParamNotRef(s: Suite) {
    val m = IrModule()
    genericsDecls(m)
    val f = addFun(m, "Box.get", "i32", "x:i32", "")
    addThisTp(f.typeParams, "T")
    addBlock(f, "entry").add(ret("x"))
    s.rejects("generics.thisParamNotRef", "'this' type parameters need", m)
}

private fun genericsExternGeneric(s: Suite) {
    val m = IrModule()
    val ext = IrFunction("ext", ty("void"), BindingKind.Native)
    ext.params.addAll(regs("x:#T"))
    addTp(ext.typeParams, "T", "")
    m.functions.add(ext)
    s.rejects("generics.externGeneric", "extern function cannot be generic", m)
}

// A type parameter may share a class's name; referring to the shadowed class inside is an error.
private fun genericsTypeParamShadowsClassAccepts(s: Suite) {
    val m = IrModule()
    genericsDecls(m)
    val c = declClass(m, "Plain2", "Plain", "")
    addField(c, "x", "i32")
    s.accepts("generics.typeParamShadowsClassAccepts", m)
}

private fun genericsTypeParamShadowsClass(s: Suite) {
    val m = IrModule()
    genericsDecls(m)
    // The old test renamed the parameter `P` to `Plain` after parsing; the same class is built here.
    val c = declClass(m, "Plain2", "Plain", "")
    addField(c, "x", "ref<Plain>")
    s.rejects("generics.typeParamShadowsClass",
        "names class 'Plain', which type parameter 'Plain' shadows", m)
}

private fun genericsBoundNotRef(s: Suite) {
    val m = IrModule()
    val f = addFun(m, "f", "void", "", "")
    addTp(f.typeParams, "T", "i32")
    addBlock(f, "entry").add(retVoid())
    s.rejects("generics.boundNotRef", "bound of 'T' must be a ref type", m)
}

// Generic virtual methods are not supported (an impl takes its context from the receiver).
private fun genericsGenericVirtual(s: Suite) {
    val m = IrModule()
    val i = addInterface(m, "I")
    addVirtual(i, "m", "", "void", "")
    val c = addClass(m, "C", "")
    val ii = IrIfaceImpl(IrQualName("I", noTypes()))
    ii.entries.add(IrIfaceEntry("m", IrSignature(noTypes()), declTarget("C.m", "ref<C>")))
    c.ifaceImpls.add(ii)
    val f = addFun(m, "C.m", "void", "this:ref<C>", "")
    addTp(f.typeParams, "U", "")
    addBlock(f, "entry").add(retVoid())
    s.rejects("generics.genericVirtual",
        "has 1 type parameter(s) of its own, slot needs 0", m)
}

// An implementation must match the slot's types with the interface's type arguments.
private fun genericsImplReturnMismatch(s: Suite) {
    val m = IrModule()
    val g = IrClass("G", true, false, null)
    addTp(g.typeParams, "T", "")
    addVirtual(g, "get", "", "#T", "")
    m.classes.add(g)
    val d = IrClass("D", false, false, null)
    val ii = IrIfaceImpl(IrQualName("G", tys("i32")))
    ii.entries.add(IrIfaceEntry("get", IrSignature(noTypes()), declTarget("D.get", "ref<D>")))
    d.ifaceImpls.add(ii)
    m.classes.add(d)
    val dGet = addFun(m, "D.get", "f64", "this:ref<D>", "v:f64")
    addBlock(dGet, "entry").add(ret("v"))
    s.rejects("generics.implReturnMismatch",
        "implementation 'D.get' returns f64, expected i32", m)
}

// Definite assignment covers T registers (the argument may be a non-null ref).
private fun genericsUninitializedTRegister(s: Suite) {
    val m = IrModule()
    genericsDecls(m)
    val f = addFun(m, "f", "#T", "", "v:#T")
    addTp(f.typeParams, "T", "")
    addBlock(f, "entry").add(ret("v"))
    s.rejects("generics.uninitializedTRegister", "register %v may be read before it is written", m)
}

// ---- generics.eq_hash_verifier ----------------------------------------------

private fun genericsEqHashRefArgs(s: Suite) {
    val m = IrModule()
    genericsAnyDecls(m)
    val f = addFun(m, "f", "bool", "a:ref<Any>; b:ref<Any>", "r:bool")
    val e = addBlock(f, "entry")
    e.add(callMember("r", "call.t", "Any", "equals", "ref<Any>", "a; b"))
    e.add(ret("r"))
    // References too: as `==` on them (same reference, null, else `equals`); struct equality uses this.
    s.accepts("generics.eqHashRefArgsAccepted", m)
}

private fun genericsEqHashMixedArgs(s: Suite) {
    val m = IrModule()
    genericsAnyDecls(m)
    val f = addFun(m, "f", "bool", "a:#T; b:#U", "r:bool")
    addTp(f.typeParams, "T", "")
    addTp(f.typeParams, "U", "")
    val e = addBlock(f, "entry")
    e.add(callMember("r", "call.t", "Any", "equals", "ref<Any>", "a; b"))
    e.add(ret("r"))
    s.rejects("generics.eqHashMixedArgs", "'call.t Any::equals' arguments must have the same type", m)
}

private fun genericsEqHashHashCodeBool(s: Suite) {
    val m = IrModule()
    genericsAnyDecls(m)
    val f = addFun(m, "f", "bool", "a:#T", "r:bool")
    addTp(f.typeParams, "T", "")
    val e = addBlock(f, "entry")
    e.add(callMember("r", "call.t", "Any", "hashCode", "", "a"))
    e.add(ret("r"))
    s.rejects("generics.eqHashHashCodeBool", "destination %r has type bool, expected u64", m)
}

private fun genericsEqHashOtherMethod(s: Suite) {
    val m = IrModule()
    genericsAnyDecls(m)
    val f = addFun(m, "f", "u64", "a:#T", "r:u64")
    addTp(f.typeParams, "T", "")
    val e = addBlock(f, "entry")
    e.add(callMember("r", "call.t", "Any", "other", "", "a"))
    e.add(ret("r"))
    s.rejects("generics.eqHashOtherMethod", "'call.t' supports only Any::equals and Any::hashCode", m)
}

private fun genericsEqHashEqualsOneArg(s: Suite) {
    val m = IrModule()
    genericsAnyDecls(m)
    val f = addFun(m, "f", "bool", "a:#T", "r:bool")
    addTp(f.typeParams, "T", "")
    val e = addBlock(f, "entry")
    e.add(callMember("r", "call.t", "Any", "equals", "ref<Any>", "a"))
    e.add(ret("r"))
    s.rejects("generics.eqHashEqualsOneArg", "'call.t Any::equals' expects 2 argument(s)", m)
}

// nonnull from T? into an unbounded T (T? is a reference, so T is one too).
private fun genericsEqHashNonnullAccepts(s: Suite) {
    val m = IrModule()
    val f = addFun(m, "f", "#T", "a:#T?", "b:#T")
    addTp(f.typeParams, "T", "")
    val e = addBlock(f, "entry")
    e.add(IrUnary("b", irOpInfo("opt.unwrap"), "a"))
    e.add(ret("b"))
    s.accepts("generics.unwrapParamAccepts", m)
}

private fun genericsEqHashNonnullNotRef(s: Suite) {
    val m = IrModule()
    val f = addFun(m, "f", "#T", "a:#U?", "b:#T")
    addTp(f.typeParams, "T", "")
    addTp(f.typeParams, "U", "")
    val e = addBlock(f, "entry")
    e.add(IrUnary("b", irOpInfo("nonnull"), "a"))
    e.add(ret("b"))
    s.rejects("generics.eqHashNonnullNotRef", "expected a ref type", m)
}
