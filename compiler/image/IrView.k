// Read access to an `IrModule` for the binary encoder. The encoder reads these
// accessors rather than the instruction classes' text, so operand spelling
// (`%x`, immediates, labels) stays inside the lowering.

// The block's instructions in order; the function's entry prefix leads the first block.

import kit.collection.*

import kit.core.*

fun irBlockInstrs(fn: IrFunction, index: Int): ArrayList<IrInstr> {
    val out = ArrayList<IrInstr>()
    if (index == 0) out.addAll(fn.entryPrefix)
    out.addAll(fn.blocks[index].instrs)
    return out
}

// The registers of a function in index order: its parameters, then its locals.
fun irFunctionRegs(fn: IrFunction): ArrayList<IrReg> {
    val out = ArrayList<IrReg>()
    out.addAll(fn.params)
    out.addAll(fn.locals)
    return out
}

// The mnemonic of an instruction: the text before its operands.
fun irOpName(i: IrInstr): String = when (i) {
    is IrNullary -> i.op
    is IrConst -> i.op
    is IrUnary -> i.op
    is IrBinary -> i.op
    is IrStore -> i.op
    is IrEffect -> i.op
    is IrCall -> i.op
    is IrTypeOp -> i.op
    is IrBr -> "br"
    is IrJmp -> "jmp"
    is IrTrap -> "trap"
    is IrRet -> "ret"
    is IrRetErr -> "ret.err"
    is IrThrow -> "throw"
    is IrSwitch -> "switch"
    is IrFieldOp -> i.op
    is IrFieldStore -> i.op
    is IrNewOp -> "new"
    is IrConstObj -> "const.obj"
    is IrConstEntries -> "const.entries"
    is IrGlobalLoad -> "global.load.${i.suffix}"
    is IrGlobalStore -> "global.store.${i.suffix}"
    is IrClosureCap -> "closure.cap"
}

// The register an instruction writes, or null.
fun irDefOf(i: IrInstr): String? = when (i) {
    is IrNullary -> i.dst
    is IrConst -> i.dst
    is IrUnary -> i.dst
    is IrBinary -> i.dst
    is IrCall -> i.dst
    is IrTypeOp -> i.dst
    is IrFieldOp -> i.dst
    is IrNewOp -> i.dst
    is IrConstObj -> i.dst
    is IrConstEntries -> i.dst
    is IrGlobalLoad -> i.dst
    is IrClosureCap -> i.dst
    else -> null
}

// The registers an instruction reads, in operand order. A closure call's callee
// register comes first. An immediate operand has no register.
fun irOperandsOf(i: IrInstr): ArrayList<String> {
    val out = ArrayList<String>()
    when (i) {
        is IrUnary -> out.add(i.a)
        is IrBinary -> {
            out.add(i.a)
            val b = i.b.reg
            if (b != null) out.add(b)
        }
        is IrStore -> {
            out.add(i.a)
            val b = i.b.reg
            if (b != null) out.add(b)
            out.add(i.c)
        }
        is IrCall -> {
            val callee = i.callee
            if (callee is IrRegTarget) out.add(callee.reg)
            out.addAll(i.args)
        }
        is IrTypeOp -> out.add(i.a)
        is IrBr -> out.add(i.cond)
        is IrRet -> {
            val v = i.value
            if (v != null) out.add(v)
        }
        is IrRetErr -> out.add(i.value)
        is IrThrow -> out.add(i.value)
        is IrEffect -> out.addAll(i.args)
        is IrSwitch -> out.add(i.scrutinee)
        is IrFieldOp -> out.add(i.a)
        is IrFieldStore -> {
            out.add(i.a)
            out.add(i.c)
        }
        is IrGlobalStore -> out.add(i.value)
        is IrClosureCap -> out.add(i.env)
        else -> {}
    }
    return out
}
