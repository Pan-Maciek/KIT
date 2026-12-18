// Optional values (`i32?`) and the `opt.*` ops.

fun runOptionals(s: Suite) {
    optionalsValid(s)
    optionalsNoImplicitLift(s)
    optionalsNoImplicitUnwrap(s)
    optionalsArithmetic(s)
    optionalsUnwrapNonNullable(s)
    optionalsLiftPayload(s)
    optionalsUnwrapDestination(s)
    optionalsIsNoneDestination(s)
    optionalsExtern(s)
    optionalsParamNoImplicitLift(s)
    optionalsParamLift(s)
    optionalsStructValid(s)
    optionalsStructNoImplicitLift(s)
    optionalsStructByref(s)
    optionalsStructField(s)
}

private fun optionalsValid(s: Suite) {
    val m = IrModule()
    val e = addBlock(addFun(m, "f", "i32?", "v:i32; o:i32?; r:ref<String?>",
        "p:i32?; w:i32; b:bool; t:ref<String>"), "entry")
    e.add(IrNullary("p", irOpInfo("opt.none")))
    e.add(IrUnary("p", irOpInfo("opt.lift"), "v"))
    e.add(IrUnary("p", irOpInfo("opt.lift"), "o"))
    e.add(IrUnary("b", irOpInfo("opt.is_none"), "p"))
    e.add(IrUnary("w", irOpInfo("opt.unwrap"), "p"))
    e.add(IrUnary("b", irOpInfo("opt.is_none"), "r"))
    e.add(IrUnary("t", irOpInfo("opt.unwrap"), "r"))
    e.add(IrUnary("r", irOpInfo("opt.lift"), "t"))
    e.add(IrNullary("r", irOpInfo("opt.none")))
    e.add(mov("p", "o"))
    e.add(ret("p"))
    s.accepts("optionals.valid", m)
}

// A function `f(v:i32, o:i32?)` whose body is `body` followed by `ret %v`.
private fun optFun(m: IrModule, locals: String, body: IrInstr) {
    val e = addBlock(addFun(m, "f", "i32", "v:i32; o:i32?", locals), "entry")
    e.add(body)
    e.add(ret("v"))
}

private fun optionalsNoImplicitLift(s: Suite) {
    val m = IrModule()
    optFun(m, "p:i32?", mov("p", "v"))
    s.rejects("optionals.noImplicitLift", "mov between different types (i32? <- i32)", m)
}

private fun optionalsNoImplicitUnwrap(s: Suite) {
    val m = IrModule()
    optFun(m, "w:i32", mov("w", "o"))
    s.rejects("optionals.noImplicitUnwrap", "mov between different types (i32 <- i32?)", m)
}

private fun optionalsArithmetic(s: Suite) {
    val m = IrModule()
    optFun(m, "w:i32", bin("w", "add.i32", "o", "v"))
    s.rejects("optionals.arithmetic", "i32?", m)
}

private fun optionalsUnwrapNonNullable(s: Suite) {
    val m = IrModule()
    optFun(m, "w:i32", IrUnary("w", irOpInfo("opt.unwrap"), "v"))
    s.rejects("optionals.unwrapNonNullable", "expected a nullable type", m)
}

private fun optionalsLiftPayload(s: Suite) {
    val m = IrModule()
    optFun(m, "p:i64?", IrUnary("p", irOpInfo("opt.lift"), "v"))
    s.rejects("optionals.liftPayload", "operand %v has type i32, expected i64", m)
}

private fun optionalsUnwrapDestination(s: Suite) {
    val m = IrModule()
    optFun(m, "w:i64", IrUnary("w", irOpInfo("opt.unwrap"), "o"))
    s.rejects("optionals.unwrapDestination", "destination %w has type i64, expected i32", m)
}

private fun optionalsIsNoneDestination(s: Suite) {
    val m = IrModule()
    optFun(m, "w:i32", IrUnary("w", irOpInfo("opt.is_none"), "o"))
    s.rejects("optionals.isNoneDestination", "destination %w has type i32", m)
}

private fun optionalsExtern(s: Suite) {
    val m = IrModule()
    val f = IrFunction("e", ty("void"), BindingKind.Native)
    f.params.addAll(regs("o:i32?"))
    m.functions.add(f)
    s.rejects("optionals.extern", "extern function cannot take or return", m)
}

// `fun f<T>(a: #T): #T?` with `body` before `ret %o`.
private fun optParamFun(m: IrModule, body: IrInstr) {
    val f = addFun(m, "f", "#T?", "a:#T", "o:#T?")
    f.typeParams.add(IrTypeParam("T", null, false))
    val e = addBlock(f, "entry")
    e.add(body)
    e.add(ret("o"))
}

private fun optionalsParamNoImplicitLift(s: Suite) {
    val m = IrModule()
    optParamFun(m, mov("o", "a"))
    s.rejects("optionals.paramNoImplicitLift", "mov between different types (#T? <- #T)", m)
}

private fun optionalsParamLift(s: Suite) {
    val m = IrModule()
    optParamFun(m, IrUnary("o", irOpInfo("opt.lift"), "a"))
    s.accepts("optionals.paramLift", m)
}

private fun optStructModule(): IrModule {
    val m = IrModule()
    val st = IrStruct("P", 4, 4)
    st.fields.add(IrStructField("x", ty("i32"), 0))
    m.structs.add(st)
    return m
}

private fun optionalsStructValid(s: Suite) {
    val m = optStructModule()
    val e = addBlock(addFun(m, "f", "struct<P>?", "v:struct<P>; o:struct<P>?", "p:struct<P>?; w:struct<P>; b:bool"), "entry")
    e.add(IrNullary("p", irOpInfo("opt.none")))
    e.add(IrUnary("p", irOpInfo("opt.lift"), "v"))
    e.add(IrUnary("p", irOpInfo("opt.lift"), "o"))
    e.add(IrUnary("b", irOpInfo("opt.is_none"), "p"))
    e.add(IrUnary("w", irOpInfo("opt.unwrap"), "p"))
    e.add(mov("p", "o"))
    e.add(ret("p"))
    s.accepts("optionals.structValid", m)
}

private fun optionalsStructNoImplicitLift(s: Suite) {
    val m = optStructModule()
    val e = addBlock(addFun(m, "f", "struct<P>?", "v:struct<P>", "p:struct<P>?"), "entry")
    e.add(mov("p", "v"))
    e.add(ret("p"))
    s.rejects("optionals.structNoImplicitLift", "mov between different types (struct<P>? <- struct<P>)", m)
}

// A byref into an optional struct points at the struct.
private fun optionalsStructByref(s: Suite) {
    val m = optStructModule()
    val e = addBlock(addFun(m, "f", "struct<P>?", "o:struct<P>?", "r:byref<struct<P>>"), "entry")
    e.add(IrUnary("r", irOpInfo("ref.local"), "o"))
    e.add(ret("o"))
    s.accepts("optionals.structByref", m)
}

private fun optionalsStructField(s: Suite) {
    val m = optStructModule()
    val st = IrStruct("Q", 8, 4)
    st.fields.add(IrStructField("p", ty("struct<P>?"), 0))
    m.structs.add(st)
    val e = addBlock(addFun(m, "f", "i32", "v:i32", ""), "entry")
    e.add(ret("v"))
    s.accepts("optionals.structField", m)
}
