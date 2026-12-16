// Structured IR instructions, one class per operand shape (see src/ir/ops.def).
//
// Lowering builds these and renders the text `.kir` from them, so the binary
// encoder can later consume the same values. Operands are kept as their `.kir`
// spellings (`%x`, `$sym`, `label`), so the rendered line is exactly the text
// the native parser reads. `IrRaw` carries a line not yet converted to a shape.

import kit.collection.*
import kit.core.*

sealed trait IrInstr {
    // The `!site N` number of a call or allocation (see Lower.site), or null.
    var site: Int? = null

    // The `.kir` text of this instruction, without indentation or newline.
    fun render(): String

    final fun withSite(n: Int): IrInstr {
        site = n
        return this
    }

    final fun renderWithSite(): String = if (site == null) render() else "${render()} !site $site"
}

// An immediate operand.
sealed trait IrImm {
    fun render(): String
}

// An integer; `unsigned` reads `value`'s bits as a ULong when rendered.
class IrIntImm(val value: Long, val unsigned: Boolean) : IrImm {
    override fun render(): String = if (unsigned) stringOf(value.toULong()) else stringOf(value)
}

class IrF64Imm(val value: Double) : IrImm {
    override fun render(): String = stringOf(value)
}

class IrBoolImm(val value: Boolean) : IrImm {
    override fun render(): String = if (value) "true" else "false"
}

class IrStrImm(val value: String) : IrImm {
    override fun render(): String = encodeIrString(value)
}

fun irInt(v: Long): IrImm = IrIntImm(v, false)

// A register or an immediate: operand `b` of a binary op or a store.
class IrOperand(val reg: String?, val imm: IrImm?) {
    fun render(): String {
        val i = imm
        return if (i != null) i.render() else "%$reg"
    }
}

fun irRegOperand(reg: String): IrOperand = IrOperand(reg, null)

fun irImmOperand(imm: IrImm): IrOperand = IrOperand(null, imm)

// `%dst = op`, e.g. `%r = const.null` or `%d = default`.
class IrNullary(val dst: String, val op: String) : IrInstr {
    override fun render(): String = "%$dst = $op"
}

// `%dst = op imm`, e.g. `%r = const.bool false`.
class IrConst(val dst: String, val op: String, val imm: IrImm) : IrInstr {
    override fun render(): String = "%$dst = $op ${imm.render()}"
}

// `%dst = op %a`, e.g. `%r = mov %x` or `%r = not %b`.
class IrUnary(val dst: String, val op: String, val a: String) : IrInstr {
    override fun render(): String = "%$dst = $op %$a"
}

// `%dst = op %a, %b`, e.g. `%h = mul.i64 %h, %k`.
class IrBinary(val dst: String, val op: String, val a: String, val b: IrOperand) : IrInstr {
    override fun render(): String = "%$dst = $op %$a, ${b.render()}"
}

// Where a `.try` call goes: the ok block, and the error block with the register the error arrives in.
class IrErrorEdges(val okLabel: String, val errReg: String, val errLabel: String) {
    fun render(): String = " -> $okLabel, err(%$errReg) -> $errLabel"
}

// `[%dst = ]op callee(args)`, e.g. `%r = call f(%self, %b)` or `call.t T::m[](%v)`.
// A null `dst` means the call has no result.
// The `.try` ops are terminators and have `edges`; `%dst` is defined on the ok edge only.
class IrCall(val dst: String?, val op: String, val callee: IrCallTarget, val args: ArrayList<String>) : IrInstr {
    var edges: IrErrorEdges? = null

    override fun render(): String {
        val sb = StringBuilder()
        val d = dst
        if (d != null) {
            sb.append("%")
            sb.append(d)
            sb.append(" = ")
        }
        sb.append(op)
        sb.append(" ")
        sb.append(callee.render())
        sb.append("(")
        for (i in 0 until args.size()) {
            if (i > 0) sb.append(", ")
            sb.append("%${args[i]}")
        }
        sb.append(")")
        val e = edges
        if (e != null) sb.append(e.render())
        return sb.toString()
    }
}

// `%dst = op %a, Type`, e.g. `%t = is.type %x, Foo` or `%o = cast %x, Foo`.
class IrTypeOp(val dst: String, val op: String, val a: String, val type: IrType) : IrInstr {
    override fun render(): String = "%$dst = $op %$a, ${type.render()}"
}

// `br %cond, then, else`.
class IrBr(val cond: String, val thenLabel: String, val elseLabel: String) : IrInstr {
    override fun render(): String = "br %$cond, $thenLabel, $elseLabel"
}

// `jmp label`.
class IrJmp(val label: String) : IrInstr {
    override fun render(): String = "jmp $label"
}

// `trap "message"`.
class IrTrap(val message: String) : IrInstr {
    override fun render(): String = "trap ${encodeIrString(message)}"
}

// `ret` or `ret %value`.
class IrRet(val value: String?) : IrInstr {
    override fun render(): String {
        val v = value
        return if (v == null) "ret" else "ret %$v"
    }
}

// `ret.err %value`: returns an error value from a fallible function.
class IrRetErr(val value: String) : IrInstr {
    override fun render(): String = "ret.err %$value"
}

// `throw %value`: raises the exception object; the innermost covering IrHandler (of this or a caller) takes it.
class IrThrow(val value: String) : IrInstr {
    override fun render(): String = "throw %$value"
}

// A `.try` call: an IrCall with its two successors.
fun irTryCall(
    dst: String?, op: String, callee: IrCallTarget, args: ArrayList<String>, okLabel: String, errReg: String, errLabel: String
): IrCall {
    val call = IrCall(dst, op, callee, args)
    call.edges = IrErrorEdges(okLabel, errReg, errLabel)
    return call
}

// Argument lists for calls, written out because the compiler has no varargs.
fun irArgs(a: String): ArrayList<String> {
    val xs = ArrayList<String>()
    xs.add(a)
    return xs
}

fun irArgs2(a: String, b: String): ArrayList<String> {
    val xs = ArrayList<String>()
    xs.add(a)
    xs.add(b)
    return xs
}

// Register operands of a call, as `%r` each.
fun irRegArgs(regs: ArrayList<String>): ArrayList<String> {
    val xs = ArrayList<String>()
    for (r in regs) xs.add(r)
    return xs
}

// Operands of a call-like list, written out for the fixed sizes the lowering uses.
fun irArgs3(a: String, b: String, c: String): ArrayList<String> {
    val xs = ArrayList<String>()
    xs.add(a)
    xs.add(b)
    xs.add(c)
    return xs
}

// `op %a, %b, ...` with no result: `ref.store` and `print.str`.
class IrEffect(val op: String, val args: ArrayList<String>) : IrInstr {
    override fun render(): String {
        val sb = StringBuilder()
        sb.append(op)
        sb.append(" ")
        for (i in 0 until args.size()) {
            if (i > 0) sb.append(", ")
            sb.append("%${args[i]}")
        }
        return sb.toString()
    }
}

// `array.store.<suffix> %arr, index, %value`: the index is a register or an immediate.
class IrStore(val op: String, val a: String, val b: IrOperand, val c: String) : IrInstr {
    override fun render(): String = "$op %$a, ${b.render()}, %$c"
}

// One `value -> label` case of a switch.
class IrSwitchCase(val value: Int, val label: String)

// `switch %a, default, [k -> label, ...]`.
class IrSwitch(val scrutinee: String, val defaultLabel: String, val cases: ArrayList<IrSwitchCase>) : IrInstr {
    override fun render(): String {
        val sb = StringBuilder()
        sb.append("switch ")
        sb.append("%$scrutinee")
        sb.append(", ")
        sb.append(defaultLabel)
        sb.append(", [")
        for (i in 0 until cases.size()) {
            if (i > 0) sb.append(", ")
            sb.append("${cases[i].value} -> ${cases[i].label}")
        }
        sb.append("]")
        return sb.toString()
    }
}

// `%dst = op %a, Owner::field`: a field address or load.
class IrFieldOp(val dst: String, val op: String, val a: String, val field: IrMemberRef) : IrInstr {
    override fun render(): String = "%$dst = $op %$a, ${field.render()}"
}

// `op %a, Owner::field, %c`: a field store.
class IrFieldStore(val op: String, val a: String, val field: IrMemberRef, val c: String) : IrInstr {
    override fun render(): String = "$op %$a, ${field.render()}, %$c"
}

// `%dst = new Class`, an allocation of a class or a box.
class IrNewOp(val dst: String, val cls: IrQualName) : IrInstr {
    override fun render(): String = "%$dst = new ${cls.render()}"
}

// `%dst = const.obj Class, index`: instance `index` of an immortal class.
class IrConstObj(val dst: String, val cls: IrQualName, val index: Int) : IrInstr {
    override fun render(): String = "%$dst = const.obj ${cls.render()}, $index"
}

// `%dst = const.entries Class`: the immutable array of an immortal class's instances.
class IrConstEntries(val dst: String, val cls: IrQualName) : IrInstr {
    override fun render(): String = "%$dst = const.entries ${cls.render()}"
}

// `%dst = global.load.<suffix> name`.
class IrGlobalLoad(val dst: String, val suffix: String, val name: String) : IrInstr {
    override fun render(): String = "%$dst = global.load.$suffix $name"
}

// `global.store.<suffix> name, %value`.
class IrGlobalStore(val suffix: String, val name: String, val value: String) : IrInstr {
    override fun render(): String = "global.store.$suffix $name, %$value"
}

// `%dst = closure.cap %env, index`: a captured value of a closure's environment.
class IrClosureCap(val dst: String, val env: String, val index: Int) : IrInstr {
    override fun render(): String = "%$dst = closure.cap %$env, $index"
}
