// Structured IR instructions, one class per operand shape (see src/ir/ops.def).
// The encoder reads the operands directly. Only the text printer adds register prefixes.

import kit.collection.*
import kit.core.*

sealed trait IrInstr {
    // The `!site N` number of a call or allocation (see Lower.site), or null.
    var site: Int? = null

    // The source the instruction was lowered from, invalid if none (docs/internals/ir.md "Source positions"). The
    // image stores its line and column (IrModule.sources).
    var loc: Span = noSpan()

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
class IrIntImm : IrImm {
    val value: Long
    val unsigned: Boolean

    constructor fun new(value: Long): IrIntImm = IrIntImm { value, unsigned = false }

    constructor fun unsigned(value: Long): IrIntImm = IrIntImm { value, unsigned = true }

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

// A register or an immediate: operand `b` of a binary op or a store.
class IrOperand {
    val reg: String? = null
    val imm: IrImm? = null

    constructor fun reg(reg: String): IrOperand = IrOperand { reg }

    constructor fun imm(imm: IrImm): IrOperand = IrOperand { imm }

    fun render(): String {
        val i = imm
        return if (i != null) i.render() else "%$reg"
    }
}

// `%dst = op`, e.g. `%r = const.null` or `%d = default`.
class IrNullary(val dst: String, val op: IrOpInfo) : IrInstr {
    override fun render(): String = "%$dst = ${op.name}"
}

// `%dst = op imm`, e.g. `%r = const.bool false`.
class IrConst(val dst: String, val op: IrOpInfo, val imm: IrImm) : IrInstr {
    override fun render(): String = "%$dst = ${op.name} ${imm.render()}"
}

// `%dst = op %a`, e.g. `%r = mov %x` or `%r = not %b`.
class IrUnary(val dst: String, val op: IrOpInfo, val a: String) : IrInstr {
    override fun render(): String = "%$dst = ${op.name} %$a"
}

// `%dst = op %a, %b`, e.g. `%h = mul.i64 %h, %k`.
class IrBinary(val dst: String, val op: IrOpInfo, val a: String, val b: IrOperand) : IrInstr {
    override fun render(): String = "%$dst = ${op.name} %$a, ${b.render()}"
}

// Where a `.try` call goes: the ok block, and the error block with the register the error arrives in.
class IrErrorEdges(val okLabel: String, val errReg: String, val errLabel: String) {
    fun render(): String = " -> $okLabel, err(%$errReg) -> $errLabel"
}

// `[%dst = ]op callee(args)`, e.g. `%r = call f(%self, %b)` or `call.t T::m[](%v)`.
// A null `dst` means the call has no result.
// The `.try` ops are terminators and have `edges`; `%dst` is defined on the ok edge only.
class IrCall : IrInstr {
    val dst: String?
    val op: IrOpInfo
    val callee: IrCallTarget
    val args: ArrayList<String>
    val edges: IrErrorEdges? = null

    constructor fun new(dst: String?, op: IrOpInfo, callee: IrCallTarget, args: ArrayList<String>): IrCall =
        IrCall { dst, op, callee, args }

    // A `.try` call: its two successors.
    constructor fun tryCall(
        dst: String?, op: IrOpInfo, callee: IrCallTarget, args: ArrayList<String>,
        okLabel: String, errReg: String, errLabel: String
    ): IrCall = IrCall { dst, op, callee, args, edges = IrErrorEdges(okLabel, errReg, errLabel) }

    override fun render(): String {
        val sb = StringBuilder()
        val d = dst
        if (d != null) {
            sb.append("%")
            sb.append(d)
            sb.append(" = ")
        }
        sb.append(op.name)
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
class IrTypeOp(val dst: String, val op: IrOpInfo, val a: String, val type: IrType) : IrInstr {
    override fun render(): String = "%$dst = ${op.name} %$a, ${type.render()}"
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

// Argument lists for calls, written out because the compiler has no varargs.
object IrArgs {
    fun of(a: String): ArrayList<String> {
        val xs = ArrayList<String>()
        xs.add(a)
        return xs
    }

    fun of(a: String, b: String): ArrayList<String> {
        val xs = ArrayList<String>()
        xs.add(a)
        xs.add(b)
        return xs
    }

    // Snapshot the argument registers before lowering reuses the list.
    fun regs(regs: ArrayList<String>): ArrayList<String> {
        val xs = ArrayList<String>()
        xs.addAll(regs)
        return xs
    }
}

// `op %a, %b, ...` with no result: `ref.store` and `print.str`.
class IrEffect(val op: IrOpInfo, val args: ArrayList<String>) : IrInstr {
    override fun render(): String {
        val sb = StringBuilder()
        sb.append(op.name)
        sb.append(" ")
        for (i in 0 until args.size()) {
            if (i > 0) sb.append(", ")
            sb.append("%${args[i]}")
        }
        return sb.toString()
    }
}

// `array.store.<suffix> %arr, index, %value`: the index is a register or an immediate.
class IrStore(val op: IrOpInfo, val a: String, val b: IrOperand, val c: String) : IrInstr {
    override fun render(): String = "${op.name} %$a, ${b.render()}, %$c"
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
class IrFieldOp(val dst: String, val op: IrOpInfo, val a: String, val field: IrMemberRef) : IrInstr {
    override fun render(): String = "%$dst = ${op.name} %$a, ${field.render()}"
}

// `op %a, Owner::field, %c`: a field store.
class IrFieldStore(val op: IrOpInfo, val a: String, val field: IrMemberRef, val c: String) : IrInstr {
    override fun render(): String = "${op.name} %$a, ${field.render()}, %$c"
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
class IrGlobalLoad(val dst: String, val op: IrOpInfo, val name: String) : IrInstr {
    override fun render(): String = "%$dst = ${op.name} $name"
}

// `global.store.<suffix> name, %value`.
class IrGlobalStore(val op: IrOpInfo, val name: String, val value: String) : IrInstr {
    override fun render(): String = "${op.name} $name, %$value"
}

// `%dst = closure.cap %env, index`: a captured value of a closure's environment.
class IrClosureCap(val dst: String, val env: String, val index: Int) : IrInstr {
    override fun render(): String = "%$dst = closure.cap %$env, $index"
}
