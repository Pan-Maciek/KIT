// IR operator spellings and literal operands shared by the lowering classes.

import kit.core.*

internal fun arithOpName(op: BinaryOp, k: SemTypeKind): String {
    if (k == SemTypeKind.Boolean) return if (op == BinaryOp.Eq) "eq.bool" else "ne.bool"
    val name = when (op) {
        BinaryOp.Sub -> "sub"
        BinaryOp.Mul -> "mul"
        BinaryOp.Div -> "div"
        BinaryOp.Rem -> "rem"
        BinaryOp.Eq -> "eq"
        BinaryOp.Ne -> "ne"
        BinaryOp.Lt -> "lt"
        BinaryOp.Le -> "le"
        BinaryOp.Gt -> "gt"
        BinaryOp.Ge -> "ge"
        else -> "add"
    }
    return "$name.${opTypeName(k)}"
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
