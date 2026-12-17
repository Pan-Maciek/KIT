// Exceptions: `throw` and the handler table.

import kit.core.*

fun runExceptions(s: Suite) {
    exceptionsValid(s)
    exceptionsThrowNullable(s)
    exceptionsThrowNotRef(s)
    exceptionsThrowMidBlock(s)
    exceptionsUnknownClass(s)
    exceptionsInterface(s)
    exceptionsGenericClass(s)
    exceptionsRegisterType(s)
    exceptionsEntryHandler(s)
    exceptionsEmptyRange(s)
    exceptionsAssignedInRange(s)
    exceptionsRegisterOnNormalPath(s)
    exceptionsOutOfRange(s)
}

private fun exHandler(cls: String, first: String, last: String, target: String, reg: String): IrHandler =
    IrHandler(cls, first, last, target, reg)

private fun exClasses(m: IrModule) {
    addInterface(m, "Exception")
    val boom = addClass(m, "Boom", "")
    boom.ifaceImpls.add(IrIfaceImpl(IrQualName("Exception", noTypes())))
    addClass(m, "C", "")
}

// `f(%x: ref<Exception>)` with blocks entry, try and catch: `try` throws %x.
private fun exThrower(m: IrModule, locals: String): IrFunction {
    exClasses(m)
    val f = addFun(m, "f", "void", "x:ref<Exception>", locals)
    addBlock(f, "entry").add(IrJmp("try"))
    addBlock(f, "try").add(IrThrow("x"))
    addBlock(f, "catch").add(retVoid())
    return f
}

private fun exceptionsValid(s: Suite) {
    val m = IrModule()
    exClasses(m)
    // A handler reads what was assigned before the blocks it covers, and may itself throw to
    // an outer one. Its register may be of any type that holds the class.
    val f = addFun(m, "f", "void", "x:ref<Exception>", "c:ref<C>; b:ref<Boom>; e:ref; o:ref<Exception?>")
    val entry = addBlock(f, "entry")
    entry.add(newObject("c", "C"))
    entry.add(IrJmp("try"))
    addBlock(f, "try").add(IrThrow("x"))
    val boom = addBlock(f, "boom")
    boom.add(IrUnary("c", irOpInfo("mov"), "c"))
    boom.add(IrThrow("b"))
    addBlock(f, "any").add(retVoid())
    addBlock(f, "other").add(retVoid())
    f.handlers.add(exHandler("Boom", "try", "try", "boom", "b"))
    f.handlers.add(exHandler("Exception", "try", "boom", "any", "e"))
    f.handlers.add(exHandler("Boom", "try", "boom", "other", "o"))
    s.accepts("exceptions.valid", m)
}

private fun exceptionsThrowNullable(s: Suite) {
    val m = IrModule()
    exClasses(m)
    val f = addFun(m, "f", "void", "x:ref<Exception?>", "")
    addBlock(f, "entry").add(IrThrow("x"))
    s.rejects("exceptions.throwNullable", "'throw' needs a non-null ref", m)
}

private fun exceptionsThrowNotRef(s: Suite) {
    val m = IrModule()
    val f = addFun(m, "f", "void", "x:i32", "")
    addBlock(f, "entry").add(IrThrow("x"))
    s.rejects("exceptions.throwNotRef", "'throw' needs a non-null ref", m)
}

private fun exceptionsThrowMidBlock(s: Suite) {
    val m = IrModule()
    exClasses(m)
    val f = addFun(m, "f", "void", "x:ref<Exception>", "")
    val b = addBlock(f, "entry")
    b.add(IrThrow("x"))
    b.add(retVoid())
    s.rejects("exceptions.throwMidBlock", "terminator in the middle of a block", m)
}

private fun exceptionsUnknownClass(s: Suite) {
    val m = IrModule()
    val f = exThrower(m, "e:ref")
    f.handlers.add(exHandler("Missing", "try", "try", "catch", "e"))
    s.rejects("exceptions.unknownClass", "catch of unknown class 'Missing'", m)
}

private fun exceptionsInterface(s: Suite) {
    val m = IrModule()
    m.classes.add(IrClass("I", true, false, null))
    val f = exThrower(m, "e:ref")
    f.handlers.add(exHandler("I", "try", "try", "catch", "e"))
    s.accepts("exceptions.interface", m)  // a trait catches the exceptions that implement it
}

private fun exceptionsGenericClass(s: Suite) {
    val m = IrModule()
    val box = addClass(m, "Box", "")
    box.typeParams.add(IrTypeParam("T", null, false))
    val f = exThrower(m, "e:ref")
    f.handlers.add(exHandler("Box", "try", "try", "catch", "e"))
    s.rejects("exceptions.genericClass", "cannot catch the generic class 'Box'", m)
}

private fun exceptionsRegisterType(s: Suite) {
    val m = IrModule()
    val f = exThrower(m, "e:ref<Boom>")
    f.handlers.add(exHandler("Exception", "try", "try", "catch", "e"))
    s.rejects("exceptions.registerType", "which cannot hold a ref<Exception>", m)
}

private fun exceptionsEntryHandler(s: Suite) {
    val m = IrModule()
    val f = exThrower(m, "e:ref")
    f.handlers.add(exHandler("Exception", "try", "try", "entry", "e"))
    s.rejects("exceptions.entryHandler", "the entry block cannot be a handler block", m)
}

private fun exceptionsEmptyRange(s: Suite) {
    val m = IrModule()
    val f = exThrower(m, "e:ref")
    f.handlers.add(exHandler("Exception", "catch", "entry", "try", "e"))
    s.rejects("exceptions.emptyRange", "invalid block range", m)
}

// A covered block may be left from any instruction, so what it assigns is not assigned
// for its handler.
private fun exceptionsAssignedInRange(s: Suite) {
    val m = IrModule()
    exClasses(m)
    val f = addFun(m, "f", "ref<C>", "x:ref<Exception>", "c:ref<C>; e:ref")
    addBlock(f, "entry").add(IrJmp("try"))
    val t = addBlock(f, "try")
    t.add(newObject("c", "C"))
    t.add(IrThrow("x"))
    addBlock(f, "catch").add(ret("c"))
    f.handlers.add(exHandler("Exception", "try", "try", "catch", "e"))
    s.rejects("exceptions.assignedInRange", "register %c may be read before it is written", m)
}

private fun exceptionsRegisterOnNormalPath(s: Suite) {
    val m = IrModule()
    exClasses(m)
    val f = addFun(m, "f", "ref", "x:ref<Exception>; z:bool", "e:ref")
    addBlock(f, "entry").add(IrBr("z", "try", "catch"))
    addBlock(f, "try").add(IrThrow("x"))
    addBlock(f, "catch").add(ret("e"))
    f.handlers.add(exHandler("Exception", "try", "try", "catch", "e"))
    s.rejects("exceptions.registerOnNormalPath", "register %e may be read before it is written", m)
}

// What the builders cannot express: indices out of range.
private fun exceptionsOutOfRange(s: Suite) {
    val m = IrModule()
    val f = exThrower(m, "e:ref")
    f.handlers.add(exHandler("Exception", "try", "try", "catch", "e"))
    val img = loadModule(m)
    img.functions[0].handlers[0] = ImgHandler(1, 9, "Exception", 7, 0)
    s.rejectsImage("exceptions.blocksOutOfRange", "handler 0: invalid block range [1, 9) of 3 blocks", img)
    s.also("handler 0: handler block 7 out of range")
    img.functions[0].handlers[0] = ImgHandler(1, 2, "Exception", 2, 11)
    s.rejectsImage("exceptions.registerOutOfRange", "handler 0: exception register out of range", img)
}
