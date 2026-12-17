// One instruction's bytes in the compact stream (docs/internals/image.md; this
// encoder is the source of truth, and `read_instr` in src/image/image.cpp decodes it):
//
//   u8 opcode (base op, bit 7 = a modifier byte follows), u8 mod, operands.
//
// The operands follow the *shape* of the mnemonic, not the Kit class: `ref.store`
// is `RefStore a, c`, `array.store` is `Store a, b, c`, and `const.str` writes a
// string index while `const.i64` writes a constant-pool index.

// The immediate's 64-bit value: the constant-pool entry, or the inline bits.

import kit.collection.*
import kit.core.*

private fun immBits(imm: IrImm): Long = when (imm) {
    is IrIntImm -> imm.value
    is IrF64Imm -> doubleToBits(imm.value)
    is IrBoolImm -> if (imm.value) 1L else 0L
    is IrStrImm -> panic("image encoder: a string immediate has no 64-bit value")
}

// An inline immediate, checked against the range the IR accepts for
// `kind` (i32, or u32 whose bits are stored).
private fun immI32(kind: TypeKind, imm: IrImm): Int = when (imm) {
    is IrIntImm -> {
        val v = imm.value
        if (kind == TypeKind.U32) {
            if (v !in 0L..4294967295L) panic("image encoder: immediate $v does not fit u32")
            v.toInt()
        } else {
            if (v !in -2147483648L..2147483647L) panic("image encoder: immediate $v does not fit i32")
            v.toInt()
        }
    }
    is IrBoolImm -> if (imm.value) 1 else 0
    else -> panic("image encoder: only integer and bool immediates have an inline form")
}

// `uses_const_pool` in ir.h: const.i64/const.f64 always; an operand-b immediate
// of a Binary/Store opcode when that operand is i64/u64/f64.
internal fun usesConstPool(info: IrOpInfo, immB: Boolean): Boolean {
    if (info.op == Opcode.ConstI64 || info.op == Opcode.ConstF64) return true
    if (!immB) return false
    if (info.shape != Shape.Binary && info.shape != Shape.Store) return false
    return info.b == TypeKind.I64 || info.b == TypeKind.U64 || info.b == TypeKind.F64
}

// A register as uvarint(r + 1); 0 is "no register".
private fun writeReg(sink: ByteSink, index: Int) {
    sink.uvarint((index + 1).toUInt())
}

private fun writeRegOrNone(sink: ByteSink, b: FunctionBuilder, name: String?) {
    if (name == null) sink.uvarint(0u) else writeReg(sink, b.reg(name))
}

private fun writeOperandB(sink: ByteSink, b: FunctionBuilder, info: IrOpInfo, operand: IrOperand) {
    val reg = operand.reg
    if (reg != null) {
        writeReg(sink, b.reg(reg))
        return
    }
    sink.uvarint(0u)
    val imm = operand.imm
    if (imm == null) panic("image encoder: operand b is neither a register nor an immediate")
    if (usesConstPool(info, true)) sink.uvarint(b.constIndex(immBits(imm)).toUInt())
    else sink.svarint(immI32(info.b, imm))
}

private fun writeConst(sink: ByteSink, b: FunctionBuilder, info: IrOpInfo, imm: IrImm) {
    if (usesConstPool(info, false)) sink.uvarint(b.constIndex(immBits(imm)).toUInt())
    else sink.svarint(immI32(info.result, imm))
}

// A call target's CallInfo fields. A direct call and `closure.new` name a
// declaration; `call.virt`/`call.iface`/`call.t` name `Owner::method` with the
// owner's type arguments as the call's type arguments.
class IrCallParts(
    val callee: String,
    val method: String,
    val sig: String,
    val typeArgs: ArrayList<IrType>
)

private fun callParts(b: FunctionBuilder, target: IrCallTarget): IrCallParts = when (target) {
    is IrDeclTarget -> IrCallParts(
        target.name.base, "",
        imageFnSig(b.module, b.tables, target.name.base, target.sig), target.name.args
    )
    is IrMemberTarget -> {
        val parts = IrQualName.parse(target.owner)
        IrCallParts(
            parts.base, target.member,
            imageDeclSig(b.module, b.tables, parts.base, target.member, target.sig), joinTypes(parts.args, target.typeArgs)
        )
    }
    is IrRegTarget -> panic("image encoder: only closure.call names a register")
}

private fun joinTypes(a: ArrayList<IrType>, b: ArrayList<IrType>): ArrayList<IrType> {
    if (b.isEmpty()) return a
    val out = ArrayList<IrType>()
    out.addAll(a)
    out.addAll(b)
    return out
}

// The error edge of a `.try` call, kept in its call-table entry.
private fun addEdges(b: FunctionBuilder, call: Int, edges: IrErrorEdges?) {
    if (edges == null) return
    val site = b.calls[call]
    site.errReg = b.reg(edges.errReg)
    site.okBlock = b.block(edges.okLabel)
    site.errBlock = b.block(edges.errLabel)
}

private fun regArgs(b: FunctionBuilder, names: ArrayList<String>): ArrayList<Int> {
    val out = ArrayList<Int>()
    for (name in names) out.add(b.reg(name))
    return out
}

private fun member(sink: ByteSink, b: FunctionBuilder, owner: String, field: String) {
    val parts = IrQualName.parse(owner)
    sink.uvarint(b.memberIndex(parts.base, field, parts.args).toUInt())
}

// The opcode metadata of an instruction (carried on typed ops; fixed for the rest).
private fun irOpOf(i: IrInstr): IrOpInfo = when (i) {
    is IrNullary -> i.op
    is IrConst -> i.op
    is IrUnary -> i.op
    is IrBinary -> i.op
    is IrStore -> i.op
    is IrEffect -> i.op
    is IrCall -> i.op
    is IrTypeOp -> i.op
    is IrBr -> irOp(Opcode.Br)
    is IrJmp -> irOp(Opcode.Jmp)
    is IrTrap -> irOp(Opcode.Trap)
    is IrRet -> irOp(Opcode.Ret)
    is IrRetErr -> irOp(Opcode.RetErr)
    is IrThrow -> irOp(Opcode.Throw)
    is IrSwitch -> irOp(Opcode.Switch)
    is IrFieldOp -> i.op
    is IrFieldStore -> i.op
    is IrNewOp -> irOp(Opcode.New)
    is IrConstObj -> irOp(Opcode.ConstObj)
    is IrConstEntries -> irOp(Opcode.ConstEntries)
    is IrGlobalLoad -> i.op
    is IrGlobalStore -> i.op
    is IrClosureCap -> irOp(Opcode.ClosureCap)
}

fun encodeInstr(sink: ByteSink, i: IrInstr, b: FunctionBuilder) {
    val info = irOpOf(i)
    sink.u8(info.op.ordinal or (if (info.mod != TypeKind.Void) 0x80 else 0))
    if (info.mod != TypeKind.Void) sink.u8(info.mod.ordinal)

    when (i) {
        is IrNullary -> {
            // `const.null` / `default`: the shape is Const with no immediate.
            if (info.shape != Shape.Const) panic("image encoder: '${info.name}' is not a constant")
            writeReg(sink, b.reg(i.dst))
        }
        is IrConst -> {
            writeReg(sink, b.reg(i.dst))
            when (info.shape) {
                Shape.ConstStr -> sink.uvarint(b.internString(irStringImm(i.imm)).toUInt())
                Shape.Const -> writeConst(sink, b, info, i.imm)
                else -> panic("image encoder: '${info.name}' is not a constant")
            }
        }
        is IrUnary -> {
            // Mov and Unary share `dst, a`.
            writeReg(sink, b.reg(i.dst))
            writeReg(sink, b.reg(i.a))
        }
        is IrBinary -> {
            writeReg(sink, b.reg(i.dst))
            writeReg(sink, b.reg(i.a))
            writeOperandB(sink, b, info, i.b)
        }
        is IrStore -> {
            writeReg(sink, b.reg(i.a))
            writeOperandB(sink, b, info, i.b)
            writeReg(sink, b.reg(i.c))
        }
        is IrEffect -> {
            when (info.shape) {
                Shape.Effect -> writeReg(sink, b.reg(i.args[0]))
                Shape.RefStore -> {
                    writeReg(sink, b.reg(i.args[0]))
                    writeReg(sink, b.reg(i.args[1]))
                }
                else -> panic("image encoder: '${info.name}' has no effect shape")
            }
        }
        is IrCall -> {
            when (info.shape) {
                Shape.ClosureCall -> {
                    writeRegOrNone(sink, b, i.dst)
                    val target = i.callee
                    if (target !is IrRegTarget) panic("image encoder: closure.call needs a register callee")
                    writeReg(sink, b.reg(target.reg))
                    val index = b.addCall("", "", "", regArgs(b, i.args), ArrayList<IrType>())
                    addEdges(b, index, i.edges)
                    sink.uvarint(index.toUInt())
                }
                Shape.Call, Shape.ClosureNew -> {
                    writeRegOrNone(sink, b, i.dst)
                    val parts = callParts(b, i.callee)
                    val index = b.addCall(parts.callee, parts.method, parts.sig, regArgs(b, i.args), parts.typeArgs)
                    addEdges(b, index, i.edges)
                    sink.uvarint(index.toUInt())
                }
                else -> panic("image encoder: '${info.name}' is not a call")
            }
        }
        is IrTypeOp -> {
            writeReg(sink, b.reg(i.dst))
            writeReg(sink, b.reg(i.a))
            sink.uvarint(b.typeOpIndex(i.type).toUInt())
        }
        is IrBr -> {
            writeReg(sink, b.reg(i.cond))
            sink.uvarint(b.block(i.thenLabel).toUInt())
            sink.uvarint(b.block(i.elseLabel).toUInt())
        }
        is IrJmp -> sink.uvarint(b.block(i.label).toUInt())
        is IrTrap -> sink.uvarint(b.internString(i.message).toUInt())
        is IrRet -> writeRegOrNone(sink, b, i.value)
        is IrRetErr -> writeReg(sink, b.reg(i.value))
        is IrThrow -> writeReg(sink, b.reg(i.value))
        is IrSwitch -> {
            writeReg(sink, b.reg(i.scrutinee))
            sink.uvarint(b.addSwitch(i).toUInt())
        }
        is IrFieldOp -> {
            writeReg(sink, b.reg(i.dst))
            writeReg(sink, b.reg(i.a))
            member(sink, b, i.field.owner, i.field.member)
        }
        is IrFieldStore -> {
            writeReg(sink, b.reg(i.a))
            member(sink, b, i.field.owner, i.field.member)
            writeReg(sink, b.reg(i.c))
        }
        is IrNewOp -> {
            writeReg(sink, b.reg(i.dst))
            sink.uvarint(b.memberIndex(i.cls.base, "", i.cls.args).toUInt())
        }
        is IrConstObj -> {
            writeReg(sink, b.reg(i.dst))
            sink.uvarint(b.memberIndex(i.cls.base, "", i.cls.args).toUInt())
            sink.uvarint(i.index.toUInt())
        }
        is IrConstEntries -> {
            writeReg(sink, b.reg(i.dst))
            sink.uvarint(b.memberIndex(i.cls.base, "", i.cls.args).toUInt())
        }
        is IrGlobalLoad -> {
            writeReg(sink, b.reg(i.dst))
            sink.uvarint(b.globalIndex(i.name).toUInt())
        }
        is IrGlobalStore -> {
            writeReg(sink, b.reg(i.value))
            sink.uvarint(b.globalIndex(i.name).toUInt())
        }
        is IrClosureCap -> {
            writeReg(sink, b.reg(i.dst))
            writeReg(sink, b.reg(i.env))
            sink.uvarint(i.index.toUInt())
        }
    }
}

private fun irStringImm(imm: IrImm): String {
    val s = imm
    if (s !is IrStrImm) panic("image encoder: const.str needs a string immediate")
    return s.value
}
