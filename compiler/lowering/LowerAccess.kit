// Member access, indexing, safe calls, `!!` and `?:`.

// (A boxed one is a value of its own, not part of the chain around it.)

import kit.collection.*

import kit.core.*

internal fun isSafeAccess(e: Expr): Boolean = if (e.unboxed != null || e.adaptFrom != null) false else when (e) {
    is MemberExpr -> e.safe
    is MemberCallExpr -> e.safe
    else -> false
}

private fun receiverOf(e: Expr): Expr = when (e) {
    is MemberExpr -> e.receiver
    is MemberCallExpr -> e.receiver
    else -> e
}

internal fun isPlainNullableRef(e: Expr): Boolean =
    e.type.nullable && e.type.isRef() && !e.type.isKind(SemTypeKind.Null) && !isSafeAccess(e)

// Reading through a receiver, and what to do when it is null.
internal class AccessLowering(private val lowerer: FnLowerer, private val out: FnEmitter) {
    private val prog: Program = lowerer.prog

    private fun emitAccess(e: Expr, rIn: String, dst: String) {
        if (e is MemberExpr) {
            if (dst.isEmpty()) return
            when (e.builtin) {
                Builtin.CharCode -> out.eMov(dst, rIn)
                Builtin.StringLength -> out.eUnary(irOp(Opcode.StringLen), dst, rIn)
                Builtin.ArraySize -> out.eUnary(irOp(Opcode.ArrayLen), dst, rIn)
                Builtin.ArrayLastIndex -> {
                    val n = out.temp(IrPrim.I32)
                    out.eUnary(irOp(Opcode.ArrayLen), n, rIn)
                    out.eBinaryImm(irOpInfo("sub.i32"), dst, n, IrIntImm(1L))
                }
                else -> lowerer.places.emitFieldLoad(dst, rIn, e.prop!!)
            }
            return
        }
        val mc = e as MemberCallExpr
        if (lowerer.anyNothing(mc.args)) {
            lowerer.genUntilNothing(mc.args)
            return
        }
        if (mc.builtin == Builtin.ClosureInvoke) {
            var fnReg = rIn
            var argsMut = false
            for (a in mc.args) if (a.mutates) argsMut = true
            if (argsMut && out.isVar(fnReg)) {
                val t = out.temp(mc.closureType!!)
                out.eMov(t, fnReg)
                fnReg = t
            }
            lowerer.closures.emitClosureCall(fnReg, mc.closureType!!, mc.args, dst, mc.safe)
            return
        }
        if (mc.prop != null) {
            val fnReg = out.temp(mc.closureType!!)
            lowerer.places.emitFieldLoad(fnReg, rIn, mc.prop!!)
            lowerer.closures.emitClosureCall(fnReg, mc.closureType!!, mc.args, dst, mc.safe)
            return
        }
        if (lowerer.builtins.isArrayMethod(mc.builtin)) {
            lowerer.builtins.emitArrayMethod(mc, rIn, dst)
            return
        }
        var r = rIn
        var argsMut = false
        for (a in mc.args) if (a.mutates) argsMut = true
        if (argsMut && out.isVar(r) && !mc.receiver.type.isStruct()) {
            val t = out.temp(mc.receiver.type)
            out.eMov(t, r)
            r = t
        }
        val regs = ArrayList<String>()
        regs.add(r)
        val aRegs = lowerer.lowerArgs(mc.args, mc.fn!!)
        regs.addAll(aRegs)
        lowerer.calls.emitMethodCall(mc.dispatchOwner, mc.fn!!, dst, regs)
    }

    // Whether the member a safe access reads or calls is itself optional.
    private fun givesOptional(e: Expr): Boolean {
        if (e is MemberExpr) {
            val p = e.prop
            return p != null && p.type!!.isValueOptional()
        }
        val mc = e as MemberCallExpr
        if (mc.builtin == Builtin.ClosureInvoke || mc.prop != null)
            return (mc.closureType!! as FuncType).ret.isValueOptional()
        val fn = mc.fn
        return fn != null && fn.ret!!.isValueOptional()
    }

    // The receiver `recv` of a safe access, after jumping to `onNull` if it is
    // absent: a non-null reference or value, or for a struct a byref to it
    // (into the `P?` where it is stored, if that can be written through).
    private fun genSafeReceiver(recv: Expr, onNull: IrBlock): String {
        val isStruct = recv.type.kind == SemTypeKind.Struct
        if (isStruct) {
            var place: OptionalPlace? = null
            if (recv is MemberExpr && recv.safe && recv.prop != null) {
                val p = recv.prop!!
                if (!p.isVal && p.type!!.isValueOptional()) place = lowerer.places.optionalField(genSafeReceiver(recv.receiver, onNull), p)
            } else {
                place = lowerer.places.optionalPlace(recv, true)
            }
            if (place != null) {
                val present = out.newBlock("nonnull")
                out.emitNullTest(place.value, onNull, present)
                out.switchTo(present)
                return place.ref
            }
        }
        var r = ""
        if (isSafeAccess(recv)) {
            r = out.temp(recv.type)
            genSafeChain(recv, r, onNull)
        } else {
            r = lowerer.lower(recv)
        }
        val ok = out.newBlock("nonnull")
        out.emitNullTest(r, onNull, ok)
        out.switchTo(ok)
        if (out.isOptionalReg(r)) r = out.asNonNull(r)
        // A struct's members take a byref: to a copy of what the optional holds.
        if (isStruct) r = lowerer.places.refLocal(r, prog.types.nonNull(recv.type), false)
        return r
    }

    private fun genSafeChain(e: Expr, dst: String, onNull: IrBlock) {
        val r = genSafeReceiver(receiverOf(e), onNull)
        val call = if (e is MemberCallExpr && e.fn == null && e.prop == null && e.builtin != Builtin.ClosureInvoke &&
            !lowerer.builtins.isArrayMethod(e.builtin)) e else null  // a primitive's builtin method
        // Into an optional `dst`, a member that is not itself optional is lifted.
        val lift = out.isOptionalReg(dst) && (call != null || !givesOptional(e))
        val to = if (lift) out.temp(out.regType(dst)!!.nonNull()) else dst
        if (call != null) lowerer.builtins.emitPrimitiveCall(call, r, to)
        else emitAccess(e, r, to)
        if (lift) out.eUnary(irOp(Opcode.OptLift), dst, to)
    }

    private fun genSafe(e: Expr, dst: String) {
        val onNull = out.newBlock("isnull")
        val end = out.newBlock("endsafe")
        genSafeChain(e, dst, onNull)
        out.emitJmp(end)
        out.switchTo(onNull)
        if (!dst.isEmpty()) {
            if (out.isOptionalReg(dst)) out.emit(IrNullary(dst, irOp(Opcode.OptNone)))
            else out.eConst(dst, e.type, 0L)
        }
        out.emitJmp(end)
        out.switchTo(end)
    }

    internal fun genMember(m: MemberExpr, dst: String) {
        val q = m.qualified
        if (q != null) {
            lowerer.gen(q, dst)
            return
        }
        val eg = m.enumRef
        if (eg != null) {
            if (!dst.isEmpty()) lowerer.genEnumRef(eg, dst)
            return
        }
        if (m.type.isNothing()) {
            lowerer.gen(m.receiver, "")
            return
        }
        if (m.builtin == Builtin.ArraySize || m.builtin == Builtin.ArrayLastIndex) {
            val owner = lowerer.inlineOwner(m.receiver, false)
            if (owner != null) {
                if (dst.isEmpty()) return
                if (m.builtin == Builtin.ArraySize) {
                    out.eUnary(irOp(Opcode.FieldArrayLen), dst, owner)
                } else {
                    val n = out.temp(IrPrim.I32)
                    out.eUnary(irOp(Opcode.FieldArrayLen), n, owner)
                    out.eBinaryImm(irOpInfo("sub.i32"), dst, n, IrIntImm(1L))
                }
                return
            }
        }
        if (m.safe) {
            genSafe(m, dst)
            return
        }
        val r = lowerer.places.lowerReceiver(m.receiver, false)
        emitAccess(m, r, dst)
    }

    internal fun genMemberCall(m: MemberCallExpr, dst: String) {
        val op = m.opCall
        if (op != null) {
            lowerer.gen(op, dst)
            return
        }
        val q = m.qualified
        if (q != null) {
            lowerer.gen(q, dst)
            return
        }
        if (m.isStaticCall) {
            lowerer.calls.genStaticCall(m, dst)
            return
        }
        if (m.builtin == Builtin.StructView) {
            if (lowerer.anyNothing(m.args)) {
                lowerer.genUntilNothing(m.args)
                return
            }
            val a = lowerer.places.structAddr(m, false)
            if (!dst.isEmpty()) out.emit(IrUnary(dst, irOp(Opcode.RefLoad, TypeKind.Param), a))
            return
        }
        val ops = ArrayList<Expr>()
        ops.add(m.receiver)
        ops.addAll(m.args)
        if (!m.safe && lowerer.anyNothing(ops)) {
            lowerer.genUntilNothing(ops)
            return
        }
        if (m.safe && m.receiver.type.isNothing()) {
            lowerer.gen(m.receiver, "")
            return
        }
        if (m.fn != null || m.prop != null || m.builtin == Builtin.ClosureInvoke || lowerer.builtins.isArrayMethod(m.builtin)) {
            if (m.safe) {
                genSafe(m, dst)
                return
            }
            val r = lowerer.places.lowerReceiver(m.receiver, true)
            emitAccess(m, r, dst)
            return
        }
        if (m.safe) {
            genSafe(m, dst)
            return
        }
        val r = if (m.args.isEmpty()) lowerer.lower(m.receiver) else lowerer.lowerLhs(m.receiver, m.args[0])
        lowerer.builtins.emitPrimitiveCall(m, r, dst)
    }

    internal fun genIndex(x: IndexExpr, dst: String) {
        val get = x.getCall
        if (get != null) {
            lowerer.gen(get, dst)
            return
        }
        if (x.type.isNothing()) {
            val ops = ArrayList<Expr>()
            ops.add(x.target)
            ops.addAll(x.args)
            lowerer.genUntilNothing(ops)
            return
        }
        val index = x.args[0]
        val owner = lowerer.inlineOwner(x.target, index.mutates)
        if (owner != null) {
            val iimm = literalImm(index)
            val iidx = if (iimm == null) lowerer.lower(index) else ""
            out.emitFieldArrayLoad(out.need(dst, x.type), owner, iidx, iimm, x.type)
            return
        }
        val arr = lowerer.lowerLhs(x.target, index)
        val imm = literalImm(index)
        val idx = if (imm == null) lowerer.lower(index) else ""
        out.emitArrayLoad(out.need(dst, x.type), arr, idx, imm, x.type)
    }

    internal fun genNotNull(e: NotNullExpr, dst: String) {
        val op = e.operand
        if (e.type.isNothing()) {
            lowerer.gen(op, "")
            if (op.type.isKind(SemTypeKind.Null)) out.emitNpe()
            return
        }
        if (!op.type.nullable) {
            lowerer.gen(op, dst)
            return
        }
        if (isPlainNullableRef(op) || (op.type.isValueOptional() && !isSafeAccess(op))) {
            val v = lowerer.lower(op)
            if (dst.isEmpty()) out.asNonNull(v)
            else out.eUnary(if (out.isOptionalReg(v)) irOp(Opcode.OptUnwrap) else irOp(Opcode.NonNull), dst, v)
            return
        }
        val npe = out.newBlock("npe")
        val ok = out.newBlock("notnull")
        val v = out.temp(irTypeOf(op.type))
        genSafeChain(op, v, npe)
        if (op.type.isValueOptional()) out.emitJmp(ok)  // the chain went to `npe` if anything was null
        else out.emitNullTest(v, npe, ok)
        out.at(npe)
        out.emitNpe()
        out.at(ok)
        out.eMov(dst, v)
    }

    internal fun genElvis(e: ElvisExpr, dst: String) {
        val lhs = e.lhs
        if (lhs.type.isNothing()) {
            lowerer.gen(lhs, "")
            return
        }
        if (lhs.type.isKind(SemTypeKind.Null)) {
            lowerer.gen(lhs, "")
            lowerer.gen(e.rhs, dst)
            return
        }
        if (lhs.type.isUnit() && isSafeAccess(lhs)) {
            val onNull = out.newBlock("elvis")
            val end = out.newBlock("endelvis")
            genSafeChain(lhs, "", onNull)
            out.emitJmp(end)
            out.switchTo(onNull)
            lowerer.gen(e.rhs, dst)
            out.emitJmp(end)
            out.switchTo(end)
            return
        }
        if (!lhs.type.nullable) {
            lowerer.gen(lhs, dst)
            return
        }
        val onNull = out.newBlock("elvis")
        val end = out.newBlock("endelvis")
        var v = ""
        if (lhs.type.isValueOptional() && isSafeAccess(lhs)) {
            v = out.temp(lhs.type)
            genSafeChain(lhs, v, onNull)
            // The value may itself be absent: a member of type Int?.
            val present = out.newBlock("present")
            out.emitNullTest(v, onNull, present)
            out.switchTo(present)
        } else {
            if (isSafeAccess(lhs)) {
                v = out.temp(lhs.type)
                genSafeChain(lhs, v, onNull)
            } else {
                v = lowerer.lower(lhs)
            }
            val nn = out.newBlock("nonnull")
            out.emitNullTest(v, onNull, nn)
            out.switchTo(nn)
        }
        out.eMov(dst, v)
        out.emitJmp(end)
        out.switchTo(onNull)
        lowerer.gen(e.rhs, dst)
        out.emitJmp(end)
        out.switchTo(end)
    }
}
