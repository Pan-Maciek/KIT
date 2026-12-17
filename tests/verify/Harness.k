// Rejection tests for the IR verifier (compiler/verify/). Each case builds an
// IrModule, encodes it, reads the image back and verifies it. The program prints
// every case with its full error list; CTest compares that with
// tests/expected/verify.out. A `rejects` case also names a fragment its errors
// must contain, so a rewritten snapshot cannot silently lose the point of a case.
//
// Built together with the compiler sources (all of compiler/'s sources except
// entry/ and cli/), see the `verifier` test in CMakeLists.txt.

import kit.collection.*
import kit.core.*
import kit.io.*

class Suite {
    var failures: Int = 0
    private var lastName: String = ""
    private var lastErrors: ArrayList<String> = ArrayList<String>()

    // The program must verify.
    fun accepts(name: String, m: IrModule) {
        val errs = verifyModule(m)
        report(name, errs)
        if (!errs.isEmpty()) fail(name, "expected no errors")
    }

    // Verification must fail with an error containing `needle`.
    fun rejects(name: String, needle: String, m: IrModule) {
        check(name, needle, verifyModule(m))
    }

    // Like rejects, for an image altered after loading (things the builders cannot express).
    fun rejectsImage(name: String, needle: String, img: ImgImage) {
        check(name, needle, verifyImage(img))
    }

    // A further fragment the previous rejection's errors must contain.
    fun also(needle: String) {
        require(lastName, needle, lastErrors)
    }

    private fun check(name: String, needle: String, errs: ArrayList<String>) {
        report(name, errs)
        lastName = name
        lastErrors = errs
        require(name, needle, errs)
    }

    private fun require(name: String, needle: String, errs: ArrayList<String>) {
        for (e in errs) if (e.indexOf(needle) >= 0) return
        fail(name, "expected an error containing: $needle")
    }

    private fun report(name: String, errs: ArrayList<String>) {
        println("== $name")
        if (errs.isEmpty()) println("ok")
        for (e in errs) println(e)
    }

    private fun fail(name: String, why: String) {
        failures++
        eprintln("FAIL $name: $why")
    }
}

fun verifyModule(m: IrModule): ArrayList<String> {
    val img = try readImage(encodeImage(m)) catch {
        else -> {
            val errs = ArrayList<String>()
            errs.add("load: ${ex.message}")
            return errs
        }
    }
    return verifyImage(img)
}

// The decoded image of a module, to be altered for rejectsImage.
fun loadModule(m: IrModule): ImgImage = try! readImage(encodeImage(m))

// Replaces one instruction of a decoded image.
fun patchInstr(img: ImgImage, function: Int, block: Int, index: Int, instr: ImgInstr) {
    img.functions[function].blocks[block].instrs[index] = instr
}

// ---- types, registers and names -------------------------------------------

// A type from its .kir spelling: "i32", "ref<A?>", "ref<Array<i64>>", "#T".
fun ty(text: String): IrType = IrTypes.parse(text)

// Splits "a; b; c" (";" because type spellings contain commas). "" is empty.
fun items(text: String): ArrayList<String> {
    val out = ArrayList<String>()
    var start = 0
    while (start < text.length) {
        var end = text.indexOf(";", start)
        if (end < 0) end = text.length
        var from = start
        while (from < end && text.byteAt(from).toInt() == 32) from++
        out.add(text.substring(from, end))
        start = end + 1
    }
    return out
}

fun tys(text: String): ArrayList<IrType> {
    val out = ArrayList<IrType>()
    for (item in items(text)) out.add(ty(item))
    return out
}

// Register declarations: "a:i32; p:ref<P?>".
fun regs(text: String): ArrayList<IrReg> {
    val out = ArrayList<IrReg>()
    for (item in items(text)) {
        val colon = item.indexOf(":")
        out.add(IrReg(item.substring(0, colon), ty(item.substring(colon + 1, item.length))))
    }
    return out
}

fun noTypes(): ArrayList<IrType> = ArrayList<IrType>()

// ---- declarations ----------------------------------------------------------

fun addFun(m: IrModule, name: String, ret: String, params: String, locals: String): IrFunction {
    val f = IrFunction(name, ty(ret), BindingKind.None)
    f.params.addAll(regs(params))
    f.locals.addAll(regs(locals))
    m.functions.add(f)
    return f
}

fun addBlock(f: IrFunction, label: String): IrBlock {
    val b = IrBlock(label)
    f.blocks.add(b)
    return b
}

// A class; `parent` must be "": a class has no superclass (the verifier rejects one that names it).
fun addClass(m: IrModule, name: String, parent: String): IrClass {
    val p = if (parent.isEmpty()) null else IrQualName(parent, noTypes())
    val c = IrClass(name, false, false, p)
    m.classes.add(c)
    return c
}

// A trait (the IR's interface): the only declaration that has methods and that other classes implement.
fun addInterface(m: IrModule, name: String): IrClass {
    val c = IrClass(name, true, false, null)
    m.classes.add(c)
    return c
}

fun addField(c: IrClass, name: String, type: String) {
    c.fields.add(IrField(name, ty(type), false))
}

fun addReadonlyField(c: IrClass, name: String, type: String) {
    c.fields.add(IrField(name, ty(type), true))
}

// A virtual method of a non-generic class; `impl` is the implementing function's
// name, "" if abstract. The implementation's signature starts with the receiver.
fun addVirtual(c: IrClass, name: String, params: String, ret: String, impl: String) {
    val self = "ref<${c.name}>"
    val target = if (impl.isEmpty()) null else declTarget(impl, if (params.isEmpty()) self else "$self; $params")
    c.vdecls.add(IrVMethod(name, tys(params), ty(ret), target))
}

// ---- call targets ----------------------------------------------------------

// `name[params]`: a function by name and open signature.
fun declTarget(name: String, params: String): IrCallTarget =
    IrDeclTarget(IrQualName(name, noTypes()), IrSignature(tys(params)))

// ---- instructions -----------------------------------------------------------
// Operands are register names without "%". Other shapes use the IrInstr
// classes directly (compiler/ir/IrInstr.k).

// `%d = op %a, %b`
fun bin(d: String, op: String, a: String, b: String): IrInstr = IrBinary(d, irOpInfo(op), a, IrOperand.reg(b))

// `%d = op %a, <integer>`
fun binImm(d: String, op: String, a: String, v: Long): IrInstr = IrBinary(d, irOpInfo(op), a, IrOperand.imm(IrIntImm(v)))

// `%d = mov %a`
fun mov(d: String, a: String): IrInstr = IrUnary(d, irOpInfo("mov"), a)

// `%d = const.i32 <v>` and friends
fun constInt(d: String, op: String, v: Long): IrInstr = IrConst(d, irOpInfo(op), IrIntImm(v))

fun ret(v: String): IrInstr = IrRet(v)

fun retVoid(): IrInstr = IrRet(null)

// `[%d = ]call name[params](args)`; `d` is "" for no result.
fun call(d: String, name: String, params: String, args: String): IrInstr =
    IrCall(if (d.isEmpty()) null else d, irOpInfo("call"), declTarget(name, params), items(args))

// `%d = closure.new <lambda>(caps)`: a closure over a lambda function (its environment is the first parameter).
fun closureNew(d: String, lambda: String, params: String, caps: String): IrInstr =
    IrCall(if (d.isEmpty()) null else d, irOpInfo("closure.new"), IrDeclTarget(IrQualName(lambda, noTypes()), IrSignature(tys(params))), items(caps))

// `[%d = ]op Owner::member[params](args)`, op "call.iface" or "call.t".
fun callMember(d: String, op: String, owner: String, member: String, params: String, args: String): IrInstr =
    IrCall(if (d.isEmpty()) null else d, irOpInfo(op), IrMemberTarget(owner, member, IrSignature(tys(params))), items(args))

fun newObject(d: String, cls: String): IrInstr = IrNewOp(d, IrQualName(cls, noTypes()))

// `%d = op %a, Owner::field`, e.g. op "field.load.i32"
fun fieldLoad(d: String, op: String, a: String, owner: String, field: String): IrInstr =
    IrFieldOp(d, irOpInfo(op), a, IrMemberRef(owner, field))

// `op %a, Owner::field, %v`, e.g. op "field.store.i32"
fun fieldStore(op: String, a: String, owner: String, field: String, v: String): IrInstr =
    IrFieldStore(irOpInfo(op), a, IrMemberRef(owner, field), v)
