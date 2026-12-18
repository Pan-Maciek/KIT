// Factories for typed opcodes. Prefer `irOp(Opcode, TypeKind)` over string
// mnemonics so unknown ops fail to compile (or at lookup) instead of only in
// the verifier.

import kit.core.*

// The spelling for `(op, mod)`; panics if ops.def has no such row.
fun irOp(op: Opcode, mod: TypeKind): IrOpInfo {
    val info = irOpLookup(op, mod)
    if (info == null) panic("unknown opcode ${op} / ${mod.text}")
    return info
}

fun irOp(op: Opcode): IrOpInfo = irOp(op, TypeKind.Void)

// A storage-typed op (`field.load.*`, `array.store.*`, ...) for IR type `t`.
fun irStorageOp(op: Opcode, t: IrType): IrOpInfo = irOp(op, t.storageMod())

// A storage-typed op for a SemType (honours opaque type-parameter `.t`).
fun irStorageOp(op: Opcode, t: SemType): IrOpInfo {
    if (t.isParam()) return irOp(op, if (t.isOpaqueParam()) TypeKind.Param else TypeKind.Ref)
    return irStorageOp(op, irTypeOf(t))
}

// The `.try` form of a call opcode (`call` → `call.try`, ...).
fun irTryOp(op: Opcode): IrOpInfo = when (op) {
    Opcode.Call -> irOp(Opcode.CallTry)
    Opcode.CallIface -> irOp(Opcode.CallIfaceTry)
    Opcode.ClosureCall -> irOp(Opcode.ClosureCallTry)
    else -> panic("no .try form for ${op}")
}

// Integer/float conversion spelled `from.to.to` (`i32.to.char`, ...).
fun irConvertOp(from: String, to: String): IrOpInfo = irOpInfo("$from.to.$to")
