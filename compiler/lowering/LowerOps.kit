// IR operator spellings and literal operands shared by the lowering classes.

import kit.core.*

// The typed arithmetic/compare op for binary `op` on values of kind `k`.
internal fun arithOp(op: BinaryOp, k: SemTypeKind): IrOpInfo {
    if (k == SemTypeKind.Boolean) {
        return irOp(if (op == BinaryOp.Eq) Opcode.Eq else Opcode.Ne, TypeKind.Bool)
    }
    val opcode = when (op) {
        BinaryOp.Sub -> Opcode.Sub
        BinaryOp.Mul -> Opcode.Mul
        BinaryOp.Div -> Opcode.Div
        BinaryOp.Rem -> Opcode.Rem
        BinaryOp.Eq -> Opcode.Eq
        BinaryOp.Ne -> Opcode.Ne
        BinaryOp.Lt -> Opcode.Lt
        BinaryOp.Le -> Opcode.Le
        BinaryOp.Gt -> Opcode.Gt
        BinaryOp.Ge -> Opcode.Ge
        else -> Opcode.Add
    }
    return irOp(opcode, arithMod(k))
}

// TypeKind modifier for arithmetic on kind `k` (matches `add.u32`, not storage).
internal fun arithMod(k: SemTypeKind): TypeKind = when (k) {
    SemTypeKind.Boolean -> TypeKind.Bool
    SemTypeKind.UInt -> TypeKind.U32
    SemTypeKind.Long -> TypeKind.I64
    SemTypeKind.ULong -> TypeKind.U64
    SemTypeKind.Double -> TypeKind.F64
    else -> TypeKind.I32
}

// The IR type the arithmetic on kind `k` works in; narrow integers and Char
// widen into i32.
internal fun opType(k: SemTypeKind): IrType = when (k) {
    SemTypeKind.UInt -> IrPrim.U32
    SemTypeKind.Long -> IrPrim.I64
    SemTypeKind.ULong -> IrPrim.U64
    SemTypeKind.Double -> IrPrim.F64
    else -> IrPrim.I32
}

// `opType(k)` spelled as the suffix of an arithmetic mnemonic (`add.i32`).
internal fun opTypeName(k: SemTypeKind): String = opType(k).render()

internal fun literalImm(e: Expr): IrImm? = when (e) {
    is IntLitExpr -> {
        if (e.type.isKind(SemTypeKind.Double)) IrF64Imm(e.signedValue().toDouble())
        else if (e.type.isKind(SemTypeKind.ULong)) IrIntImm.unsigned(e.magnitude)
        else IrIntImm(e.signedValue())
    }
    is DoubleLitExpr -> IrF64Imm(e.value)
    is BoolLitExpr -> IrBoolImm(e.value)
    is CharLitExpr -> IrIntImm(e.value.toLong())
    else -> null
}
