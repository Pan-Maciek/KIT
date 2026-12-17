// Assignment, compound assignment and `++`/`--`.

// An assignable place, with its receiver and index already evaluated.

import kit.core.*

private sealed trait LVal {
    val type: SemType
}

private class LocalLVal(val type: SemType, val reg: String) : LVal

// A `ref var`: `reg` is the byref to the struct.
private class RefLVal(val type: SemType, val reg: String) : LVal

// A captured `var`, boxed in a cell.
private class CellLVal(val type: SemType, val cell: String) : LVal

private class FieldLVal(val type: SemType, val obj: String, val prop: PropSym) : LVal

private class GlobalLVal(val type: SemType, val global: GlobalSym) : LVal

// An array element; the index is the literal `imm`, or else the register `idx`.
// `inl`: `arr` is the object holding an `inline` array.
private class ElemLVal(val type: SemType, val arr: String, val idx: String, val imm: IrImm?, val inl: Boolean) : LVal

// `obj[i, ...]` through `get`/`set` calls, whose operands are already in their temps.
private class IndexedLVal(val type: SemType, val index: IndexExpr) : LVal

// Writes to assignable places.
internal class AssignLowering(private val lowerer: FnLowerer, private val out: FnEmitter) {
    private fun stable(r: String, t: SemType, mutated: Boolean): String {
        if (!mutated || !out.isVar(r)) return r
        val c = out.temp(t)
        out.eMov(c, r)
        return c
    }

    private fun evalLVal(target: Expr, later: Expr?): LVal {
        if (target is MemberExpr) {
            val q = target.qualified
            if (q != null) return evalLVal(q, later)
        }
        val laterMut = later != null && later.mutates
        if (target is NameExpr) {
            val sym = target.sym
            if (sym != null) {
                val r = lowerer.lookupVar(sym)
                if (sym.isRef) return RefLVal(sym.type, r)
                return if (sym.boxed) CellLVal(sym.type, r) else LocalLVal(sym.type, r)
            }
            val prop = target.prop
            if (prop != null) return FieldLVal(target.type, lowerer.thisReg(), prop)
            val g = target.global!!
            return GlobalLVal(g.type!!, g)
        }
        if (target is MemberExpr) {
            val obj = if (target.receiver.type.isStruct()) lowerer.places.structAddr(target.receiver, false)
                      else stable(lowerer.lower(target.receiver), target.receiver.type, laterMut)
            return FieldLVal(target.type, obj, target.prop!!)
        }
        val x = target as IndexExpr
        val receiver = x.receiverTemp
        if (receiver != null) {
            val indexMut = laterMut || x.mutates
            receiver.byRef = x.target.type.isStruct()
            receiver.reg = if (receiver.byRef) lowerer.places.structAddr(x.target, false)
                           else stable(lowerer.lower(x.target), x.target.type, indexMut)
            for (k in 0 until x.args.size()) {
                val index = x.args[k]
                x.indexTemps[k].reg = stable(lowerer.lower(index), index.type, indexMut)
            }
            return IndexedLVal(x.type, x)
        }
        val index = x.args[0]
        val owner = lowerer.inlineOwner(x.target, laterMut || index.mutates)
        val arr = owner ?: stable(lowerer.lower(x.target), x.target.type, laterMut || index.mutates)
        val imm = literalImm(index)
        val idx = if (imm == null) stable(lowerer.lower(index), index.type, laterMut) else ""
        return ElemLVal(x.type, arr, idx, imm, owner != null)
    }

    private fun loadLVal(lv: LVal, dst: String) {
        when (lv) {
            is LocalLVal -> out.eMov(dst, lv.reg)
            is RefLVal -> out.emit(IrUnary(dst, irOp(Opcode.RefLoad, TypeKind.Param), lv.reg))
            is CellLVal -> lowerer.places.emitCellLoad(dst, lv.cell, lv.type)
            is FieldLVal -> lowerer.places.emitFieldLoad(dst, lv.obj, lv.prop)
            is GlobalLVal -> lowerer.places.emitGlobalLoad(dst, lv.global)
            is ElemLVal -> {
                if (lv.inl) out.emitFieldArrayLoad(dst, lv.arr, lv.idx, lv.imm, lv.type)
                else out.emitArrayLoad(dst, lv.arr, lv.idx, lv.imm, lv.type)
            }
            is IndexedLVal -> lowerer.gen(lv.index.getCall!!, dst)
        }
    }

    private fun storeLVal(lv: LVal, v: String) {
        when (lv) {
            is LocalLVal -> out.eMov(lv.reg, v)
            is RefLVal -> out.emit(IrEffect(irOp(Opcode.RefStore, TypeKind.Param), IrArgs.of(lv.reg, v)))
            is CellLVal -> lowerer.places.emitCellStore(lv.cell, lv.type, v)
            is FieldLVal -> lowerer.places.emitFieldStore(lv.obj, lv.prop, v)
            is GlobalLVal -> lowerer.places.emitGlobalStore(lv.global, v)
            is ElemLVal -> if (lv.inl) {
                out.emitFieldArrayStore(lv.arr, lv.idx, lv.imm, v, lv.type)
            } else {
                val st = irTypeOf(lv.type)
                val op = irStorageOp(Opcode.ArrayStore, lv.type)
                val cv = out.coerce(v, st)
                val im = lv.imm
                if (im != null) out.emit(IrStore(op, lv.arr, IrOperand.imm(im), cv))
                else out.emit(IrStore(op, lv.arr, IrOperand.reg(lv.idx), cv))
            }
            is IndexedLVal -> {
                lv.index.valueTemp!!.reg = v
                lowerer.gen(lv.index.setCall!!, "")
            }
        }
    }

    private fun emitIncDecResult(dst: String, t: SemType, op: IrOpInfo, value: String, one: IrImm) {
        if (t.isKind(SemTypeKind.Char)) {
            val wide = out.temp(IrPrim.I32)
            out.eBinaryImm(op, wide, value, one)
            out.eUnary(irOp(Opcode.I32ToChar), dst, wide)
        } else {
            out.eBinaryImm(op, dst, value, one)
        }
    }

    internal fun genIncDec(e: IncDecExpr, dst: String) {
        if (e.type.isNothing()) {
            lowerer.gen(e.target, "")
            return
        }
        val t = e.type
        val op = arithOp(if (e.increment) BinaryOp.Add else BinaryOp.Sub, t.kind)
        val one: IrImm = if (t.isKind(SemTypeKind.Double)) IrF64Imm(1.0) else IrIntImm(1L)
        val tgt = e.target
        if (tgt is NameExpr && tgt.sym != null && !tgt.sym!!.boxed) {
            val r = lowerer.lookupVar(tgt.sym!!)
            var x = r
            if (tgt.sym!!.type.isValueOptional()) {  // smart-cast: unwrap, then lift back
                x = out.temp(t)
                out.eMov(x, r)
            }
            if (!e.prefix) out.eMov(dst, x)
            emitIncDecResult(x, t, op, x, one)
            if (x != r) out.eMov(r, x)
            if (e.prefix) out.eMov(dst, x)
            return
        }
        val lv = evalLVal(tgt, null)
        val old = out.temp(t)
        loadLVal(lv, old)
        val nw = out.temp(t)
        emitIncDecResult(nw, t, op, old, one)
        storeLVal(lv, nw)
        out.eMov(dst, if (e.prefix) nw else old)
    }

    // `target.plusAssign(value)`.
    private fun lowerInPlace(a: AssignStmt, call: MemberCallExpr) {
        val old = a.oldTemp
        if (old != null) {  // the receiver is what `get` returns
            val lv = evalLVal(a.target, a.value)
            val r = out.temp(lv.type)
            loadLVal(lv, r)
            old.reg = r
        }
        lowerer.gen(call, "")
    }

    private fun lowerCombine(a: AssignStmt, call: MemberCallExpr) {
        val lv = evalLVal(a.target, a.value)
        var old = out.temp(lv.type)
        loadLVal(lv, old)
        if (!a.oldTemp!!.type.nullable) old = out.asNonNull(old)  // smart-cast
        a.oldTemp!!.reg = old
        if (a.value.type.isNothing()) {
            lowerer.gen(a.value, "")
            return
        }
        storeLVal(lv, lowerer.lower(call, irTypeOf(lv.type)))
    }

    internal fun lowerAssign(a: AssignStmt) {
        val augCall = a.augCall
        if (augCall != null) {
            lowerInPlace(a, augCall)
            return
        }
        val store = a.target
        if (a.op == null && store is IndexExpr) {
            val set = store.setCall
            if (set != null) {
                lowerer.gen(set, "")
                return
            }
        }
        val combine = a.combine
        if (combine != null) {
            lowerCombine(a, combine)
            return
        }
        if (a.target.type.isNothing()) {
            lowerer.gen(a.target, "")
            return
        }
        val tgt = a.target
        if (tgt is NameExpr && tgt.sym != null && !tgt.sym!!.boxed && !tgt.sym!!.isRef) {
            val v = tgt.sym!!
            val r = lowerer.lookupVar(v)
            val op = a.op
            if (op == null) {
                lowerer.gen(a.value, r)
                return
            }
            if (a.value.type.isNothing()) {
                lowerer.gen(a.value, "")
                return
            }
            if (v.type.isValueOptional()) {  // smart-cast: unwrap, then lift back
                val x = out.temp(tgt.type)
                out.eMov(x, r)
                lowerer.exprs.emitBinop(arithOp(op, v.type.kind), x, x, a.value)
                out.eMov(r, x)
                return
            }
            var lhs = r
            if (a.value.mutates) {
                lhs = out.temp(v.type)
                out.eMov(lhs, r)
            }
            lowerer.exprs.emitBinop(arithOp(op, v.type.kind), r, lhs, a.value)
            return
        }
        val lv = evalLVal(tgt, a.value)
        val op = a.op
        if (op == null) {
            if (a.value.type.isNothing()) {
                lowerer.gen(a.value, "")
                return
            }
            val v = lowerer.lower(a.value, irTypeOf(lv.type))
            storeLVal(lv, v)
            return
        }
        val t = out.temp(lv.type)
        loadLVal(lv, t)
        if (a.value.type.isNothing()) {
            lowerer.gen(a.value, "")
            return
        }
        lowerer.exprs.emitBinop(arithOp(op, lv.type.kind), t, t, a.value)
        storeLVal(lv, t)
    }
}
