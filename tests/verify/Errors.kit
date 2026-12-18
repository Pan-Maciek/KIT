// Error values: fallible functions, `ret.err` and the `.try` calls.

import kit.core.*

fun runErrors(s: Suite) {
    errorsValid(s)
    errorsRetErrNotFallible(s)
    errorsRetErrNullable(s)
    errorsRetErrNotRef(s)
    errorsPlainCallToFallible(s)
    errorsTryCallToInfallible(s)
    errorsResultOnErrorEdge(s)
    errorsErrorOnOkEdge(s)
    errorsErrorRegisterType(s)
    errorsSameTargets(s)
    errorsMidBlock(s)
    errorsNoEdges(s)
    errorsPlainCallWithEdges(s)
    errorsBlockOutOfRange(s)
    errorsExtern(s)
    invalidBinding(s, BindingKind.C, "native_add", "ref", "unsupported C parameter type")
    invalidBinding(s, BindingKind.Intrinsic, "unknown", "i32", "unknown intrinsic 'unknown'")
    invalidBinding(s, BindingKind.Intrinsic, "exit", "i64", "intrinsic 'exit' requires (i32): void")
    errorsVirtualImpl(s)
    errorsSecondImpl(s)
    errorsPlainVirtualCall(s)
    errorsClosureType(s)
    errorsPlainClosureCall(s)
    errorsTryClosureCall(s)
    errorsEntry(s)
    errorsGlobalInit(s)
    errorsAnyMethod(s)
}

private fun erFallible(m: IrModule, name: String, ret: String, params: String, locals: String): IrFunction {
    val f = addFun(m, name, ret, params, locals)
    f.fallible = true
    return f
}

// `[%d = ]call.try name[params](args) -> ok, err(%e) -> bad`; `d` is "" for no result.
private fun erTry(d: String, name: String, params: String, args: String): IrInstr =
    IrCall.tryCall(if (d.isEmpty()) null else d, irOpInfo("call.try"), declTarget(name, params), items(args), "ok", "e", "bad")

// `fun make(%e: ref): !ref<C>` returns its argument as the error, and `use` calls it.
private fun erModule(m: IrModule) {
    addClass(m, "C", "")
    val f = erFallible(m, "make", "ref<C>", "e:ref", "c:ref<C>")
    val b = addBlock(f, "entry")
    b.add(newObject("c", "C"))
    b.add(ret("c"))
    val fail = erFallible(m, "fail", "void", "e:ref", "")
    addBlock(fail, "entry").add(IrRetErr("e"))
}

// A function calling `make`, with `ok` and `bad` blocks that the caller fills in.
private fun erCaller(m: IrModule, locals: String): IrFunction {
    val f = addFun(m, "use", "void", "x:ref", locals)
    addBlock(f, "entry")
    addBlock(f, "ok")
    addBlock(f, "bad")
    return f
}

private fun errorsValid(s: Suite) {
    val m = IrModule()
    erModule(m)
    val f = erCaller(m, "r:ref<C>; c:ref<C>; e:ref")
    f.blocks[0].add(erTry("r", "make", "ref", "x"))
    f.blocks[1].add(IrUnary("c", irOpInfo("mov"), "r"))
    f.blocks[1].add(IrUnary("e", irOpInfo("mov"), "x"))
    f.blocks[1].add(retVoid())
    f.blocks[2].add(IrUnary("x", irOpInfo("mov"), "e"))
    f.blocks[2].add(retVoid())
    // A fallible caller passes the error on, and calls a function with no result.
    val g = erFallible(m, "pass", "void", "x:ref", "e:ref")
    addBlock(g, "entry").add(erTry("", "fail", "ref", "x"))
    addBlock(g, "ok").add(retVoid())
    addBlock(g, "bad").add(IrRetErr("e"))
    // The error register may also be typed as the root `Error`.
    addClass(m, "Error", "")
    val h = erFallible(m, "typed", "void", "x:ref", "e:ref<Error>")
    addBlock(h, "entry").add(erTry("", "fail", "ref", "x"))
    addBlock(h, "ok").add(retVoid())
    addBlock(h, "bad").add(IrRetErr("e"))
    s.accepts("errors.valid", m)
}

private fun errorsRetErrNotFallible(s: Suite) {
    val m = IrModule()
    val f = addFun(m, "f", "void", "x:ref", "")
    addBlock(f, "entry").add(IrRetErr("x"))
    s.rejects("errors.retErrNotFallible", "'ret.err' is only allowed in a fallible function", m)
}

private fun errorsRetErrNullable(s: Suite) {
    val m = IrModule()
    val f = erFallible(m, "f", "void", "x:ref?", "")
    addBlock(f, "entry").add(IrRetErr("x"))
    s.rejects("errors.retErrNullable", "'ret.err' needs a non-null ref", m)
}

private fun errorsRetErrNotRef(s: Suite) {
    val m = IrModule()
    val f = erFallible(m, "f", "void", "x:i32", "")
    addBlock(f, "entry").add(IrRetErr("x"))
    s.rejects("errors.retErrNotRef", "'ret.err' needs a non-null ref", m)
}

private fun errorsPlainCallToFallible(s: Suite) {
    val m = IrModule()
    erModule(m)
    val f = addFun(m, "use", "void", "x:ref", "")
    val b = addBlock(f, "entry")
    b.add(call("", "fail", "ref", "x"))
    b.add(retVoid())
    s.rejects("errors.plainCallToFallible", "'fail' is fallible: 'call' cannot call it", m)
}

private fun errorsTryCallToInfallible(s: Suite) {
    val m = IrModule()
    val g = addFun(m, "g", "void", "", "")
    addBlock(g, "entry").add(retVoid())
    val f = erCaller(m, "e:ref")
    f.blocks[0].add(erTry("", "g", "", ""))
    f.blocks[1].add(retVoid())
    f.blocks[2].add(retVoid())
    s.rejects("errors.tryCallToInfallible", "'call.try' needs a fallible target", m)
}

private fun errorsResultOnErrorEdge(s: Suite) {
    val m = IrModule()
    erModule(m)
    val f = erCaller(m, "r:ref<C>; c:ref<C>; e:ref")
    f.blocks[0].add(erTry("r", "make", "ref", "x"))
    f.blocks[1].add(retVoid())
    f.blocks[2].add(IrUnary("c", irOpInfo("mov"), "r"))
    f.blocks[2].add(retVoid())
    s.rejects("errors.resultOnErrorEdge", "register %r may be read before it is written", m)
}

private fun errorsErrorOnOkEdge(s: Suite) {
    val m = IrModule()
    erModule(m)
    val f = erCaller(m, "r:ref<C>; e:ref")
    f.blocks[0].add(erTry("r", "make", "ref", "x"))
    f.blocks[1].add(IrUnary("x", irOpInfo("mov"), "e"))
    f.blocks[1].add(retVoid())
    f.blocks[2].add(retVoid())
    s.rejects("errors.errorOnOkEdge", "register %e may be read before it is written", m)
}

private fun errorsErrorRegisterType(s: Suite) {
    val m = IrModule()
    erModule(m)
    val f = erCaller(m, "e:ref<C>")
    f.blocks[0].add(erTry("", "fail", "ref", "x"))
    f.blocks[1].add(retVoid())
    f.blocks[2].add(retVoid())
    s.rejects("errors.errorRegisterType", "error register %e has type ref<C>, expected ref", m)
}

private fun errorsSameTargets(s: Suite) {
    val m = IrModule()
    erModule(m)
    val f = addFun(m, "use", "void", "x:ref", "e:ref")
    addBlock(f, "entry").add(IrCall.tryCall(null, irOpInfo("call.try"), declTarget("fail", "ref"), items("x"), "ok", "e", "ok"))
    addBlock(f, "ok").add(retVoid())
    s.rejects("errors.sameTargets", "the ok and error targets must differ", m)
}

private fun errorsMidBlock(s: Suite) {
    val m = IrModule()
    erModule(m)
    val f = erCaller(m, "e:ref")
    f.blocks[0].add(erTry("", "fail", "ref", "x"))
    f.blocks[0].add(retVoid())
    f.blocks[1].add(retVoid())
    f.blocks[2].add(retVoid())
    s.rejects("errors.midBlock", "terminator in the middle of a block", m)
}

private fun errorsNoEdges(s: Suite) {
    val m = IrModule()
    erModule(m)
    val f = addFun(m, "use", "void", "x:ref", "")
    addBlock(f, "entry").add(IrCall(null, irOpInfo("call.try"), declTarget("fail", "ref"), items("x")))
    s.rejects("errors.noEdges", "'call.try' has no error edge", m)
}

private fun errorsPlainCallWithEdges(s: Suite) {
    val m = IrModule()
    val g = addFun(m, "g", "void", "", "")
    addBlock(g, "entry").add(retVoid())
    val f = erCaller(m, "e:ref")
    f.blocks[0].add(IrCall.tryCall(null, irOpInfo("call"), declTarget("g", ""), items(""), "ok", "e", "bad"))
    f.blocks[0].add(retVoid())
    f.blocks[1].add(retVoid())
    f.blocks[2].add(retVoid())
    s.rejects("errors.plainCallWithEdges", "'call' cannot have an error edge", m)
}

private fun errorsBlockOutOfRange(s: Suite) {
    val m = IrModule()
    erModule(m)
    val f = erCaller(m, "e:ref")
    f.blocks[0].add(erTry("", "fail", "ref", "x"))
    f.blocks[1].add(retVoid())
    f.blocks[2].add(retVoid())
    val img = loadModule(m)
    val calls = img.functions[2].calls
    val c = calls[0]
    calls[0] = ImgCall(c.refIndex, c.callee, c.method, c.sig, c.args, c.typeArgs, c.errReg, 7, c.errBlock)
    s.rejectsImage("errors.blockOutOfRange", "ok target block index 7 out of range", img)
}

private fun invalidBinding(s: Suite, kind: BindingKind, name: String, param: String, message: String) {
    val m = IrModule()
    val f = IrFunction("f", ty("void"), kind)
    f.bindingName = name
    f.params.add(IrReg("arg", ty(param)))
    m.functions.add(f)
    s.rejects("errors.binding.$name", message, m)
}

private fun errorsExtern(s: Suite) {
    val m = IrModule()
    val f = IrFunction("f", ty("void"), BindingKind.Native)
    f.fallible = true
    m.functions.add(f)
    s.rejects("errors.extern", "extern function cannot be fallible", m)
}

// `interface Op` with `virtual op(): !void`, implemented by `class A` with `A.op`.
private fun erVirtualModule(m: IrModule): IrClass {
    val op = addInterface(m, "Op")
    addVirtual(op, "op", "", "void", "")
    op.vdecls[0].fallible = true
    val a = addClass(m, "A", "")
    a.ifaceImpls.add(erImpl("Op", "op", "A.op", "ref<A>"))
    val impl = erFallible(m, "A.op", "void", "this:ref<A>", "")
    addBlock(impl, "entry").add(IrRetErr("this"))
    return a
}

private fun erImpl(iface: String, method: String, impl: String, self: String): IrIfaceImpl {
    val ii = IrIfaceImpl(IrQualName(iface, noTypes()))
    ii.entries.add(IrIfaceEntry(method, IrSignature(noTypes()), declTarget(impl, self)))
    return ii
}

private fun errorsVirtualImpl(s: Suite) {
    val m = IrModule()
    erVirtualModule(m)
    m.functions[0].fallible = false
    m.functions[0].blocks[0].instrs.clear()
    m.functions[0].blocks[0].add(retVoid())
    s.rejects("errors.virtualImpl", "implementation 'A.op' is not fallible, unlike the slot", m)
}

private fun errorsSecondImpl(s: Suite) {
    val m = IrModule()
    erVirtualModule(m)
    val b = addClass(m, "B", "")
    b.ifaceImpls.add(erImpl("Op", "op", "B.op", "ref<B>"))
    val impl = addFun(m, "B.op", "void", "this:ref<B>", "")
    addBlock(impl, "entry").add(retVoid())
    s.rejects("errors.secondImpl", "implementation 'B.op' is not fallible, unlike the slot", m)
}

private fun errorsPlainVirtualCall(s: Suite) {
    val m = IrModule()
    erVirtualModule(m)
    val f = addFun(m, "use", "void", "a:ref<A>", "")
    val b = addBlock(f, "entry")
    b.add(callMember("", "call.iface", "Op", "op", "", "a"))
    b.add(retVoid())
    s.rejects("errors.plainVirtualCall", "'Op.op' is fallible: 'call.iface' cannot call it", m)
}

// A closure over a fallible body, stored in a register of the function type `type`.
private fun erClosure(m: IrModule, type: String, op: String) {
    val body = erFallible(m, "body", "void", "env:ref", "")
    addBlock(body, "entry").add(IrRetErr("env"))
    val f = addFun(m, "use", "void", "", "f:$type; e:ref")
    val entry = addBlock(f, "entry")
    entry.add(IrCall("f", irOpInfo("closure.new"), declTarget("body", "ref"), items("")))
    if (op == "closure.call") {
        entry.add(IrCall(null, irOpInfo(op), IrRegTarget("f"), items("")))
        entry.add(retVoid())
    } else {
        entry.add(IrCall.tryCall(null, irOpInfo(op), IrRegTarget("f"), items(""), "ok", "e", "bad"))
        addBlock(f, "ok").add(retVoid())
        addBlock(f, "bad").add(retVoid())
    }
}

private fun errorsClosureType(s: Suite) {
    val m = IrModule()
    erClosure(m, "ref<fn<() -> void>>", "closure.call")
    s.rejects("errors.closureType", "expected ref<fn<() -> !void>>", m)
}

private fun errorsPlainClosureCall(s: Suite) {
    val m = IrModule()
    erClosure(m, "ref<fn<() -> !void>>", "closure.call")
    s.rejects("errors.plainClosureCall", "is fallible: 'closure.call' cannot call it", m)
}

private fun errorsTryClosureCall(s: Suite) {
    val m = IrModule()
    erClosure(m, "ref<fn<() -> !void>>", "closure.call.try")
    s.accepts("errors.tryClosureCall", m)
}

private fun errorsEntry(s: Suite) {
    val m = IrModule()
    erModule(m)
    val main = erFallible(m, "main", "void", "", "")
    addBlock(main, "entry").add(retVoid())
    m.entry = declTarget("main", "")
    s.rejects("errors.entry", "cannot be fallible", m)
}

private fun errorsGlobalInit(s: Suite) {
    val m = IrModule()
    val init = erFallible(m, "init", "void", "", "")
    addBlock(init, "entry").add(retVoid())
    m.globals.add(IrGlobal("g", ty("i32"), declTarget("init", "")))
    s.rejects("errors.globalInit", "must be a non-generic function", m)
}

private fun errorsAnyMethod(s: Suite) {
    val m = IrModule()
    val any = addInterface(m, "Any")
    addVirtual(any, "hashCode", "", "u64", "")
    any.vdecls[0].fallible = true
    s.rejects("errors.anyMethod", "method 'Any.hashCode' cannot be fallible", m)
}
