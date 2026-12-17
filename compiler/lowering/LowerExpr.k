// Operators, equality, type tests, casts and boxing.

// Expressions that compute a value from their operands.

import kit.collection.*

import kit.core.*

internal class ExprLowering(private val lowerer: FnLowerer, private val out: FnEmitter) {
    private val prog: Program = lowerer.prog

    private fun genOperator(b: BinaryExpr, call: MemberCallExpr, dst: String) {
        val arg = b.opArg
        if (arg != null) {  // `x in c`: `x` first
            arg.reg = lowerer.lowerLhs(b.lhs, b.rhs)
            val found = lowerer.lower(call)
            if (b.op == BinaryOp.NotIn) out.eUnary(irOp(Opcode.Not), out.need(dst, b.type), found)
            else out.eMov(out.need(dst, b.type), found)
            return
        }
        if (binaryOperatorName(b.op) != "compareTo") {
            lowerer.gen(call, dst)
            return
        }
        val order = lowerer.lower(call)
        out.eBinary(arithOp(b.op, SemTypeKind.Int), out.need(dst, b.type), order, out.constI32(0))
    }

    internal fun genUnary(u: UnaryExpr, dst: String) {
        if (u.type.isNothing()) {
            lowerer.gen(u.operand, "")
            return
        }
        val call = u.opCall
        if (call != null) {
            lowerer.gen(call, dst)
            return
        }
        if (u.op == UnaryOp.Plus) {
            lowerer.gen(u.operand, dst)
            return
        }
        val a = lowerer.lower(u.operand)
        val d = out.need(dst, u.type)
        if (u.op == UnaryOp.Not) {
            out.eUnary(irOp(Opcode.Not), d, a)
            return
        }
        when (u.type.kind) {
            SemTypeKind.Int -> out.eUnary(irOp(Opcode.Neg, TypeKind.I32), d, a)
            SemTypeKind.Long -> out.eUnary(irOp(Opcode.Neg, TypeKind.I64), d, a)
            else -> out.eUnary(irOp(Opcode.Neg, TypeKind.F64), d, a)
        }
    }

    internal fun emitBinop(op: IrOpInfo, dst: String, a: String, rhs: Expr) {
        val imm = literalImm(rhs)
        if (imm != null) {
            out.eBinaryImm(op, dst, a, imm)
            return
        }
        val b = lowerer.lower(rhs)
        out.eBinary(op, dst, a, b)
    }

    private fun genBoolViaBranches(e: Expr, dst: String) {
        val t = out.newBlock("true")
        val f = out.newBlock("false")
        val join = out.newBlock("bool")
        lowerer.flow.lowerCond(e, t, f)
        out.switchTo(t)
        if (!dst.isEmpty()) out.eConst(dst, e.type, 1L)
        out.emitJmp(join)
        out.switchTo(f)
        if (!dst.isEmpty()) out.eConst(dst, e.type, 0L)
        out.emitJmp(join)
        out.switchTo(join)
    }

    internal fun genChain(e: ChainExpr, dst: String) {
        if (e.type.isNothing()) {
            lowerer.genUntilNothing(e.operands)
            return
        }
        genBoolViaBranches(e, dst)
    }

    internal fun genBinary(b: BinaryExpr, dst: String) {
        if (b.type.isNothing()) {
            val ops = ArrayList<Expr>()
            ops.add(b.lhs)
            val r = b.rhs
            if (r is RangeExpr) {
                ops.add(r.start)
                ops.add(r.end)
            } else {
                ops.add(b.rhs)
            }
            lowerer.genUntilNothing(ops)
            return
        }
        val call = b.opCall
        if (call != null) {
            genOperator(b, call, dst)
            return
        }
        if (b.op == BinaryOp.AndAnd || b.op == BinaryOp.OrOr || b.op == BinaryOp.In || b.op == BinaryOp.NotIn) {
            genBoolViaBranches(b, dst)
            return
        }
        if (b.op == BinaryOp.Add && b.lhs.type.isKind(SemTypeKind.String)) {
            val a = lowerer.lowerLhs(b.lhs, b.rhs)
            val r = lowerer.lower(b.rhs)
            val regs = ArrayList<String>()
            regs.add(a)
            regs.add(r)
            lowerer.calls.emitCall(prog.stringPlusFn!!, dst, regs)
            return
        }
        if ((b.op == BinaryOp.Eq || b.op == BinaryOp.Ne) && comparesOptional(b.lhs.type, b.rhs.type)) {
            val prim = if (b.lhs.type.isKind(SemTypeKind.Null)) b.rhs.type else b.lhs.type
            val opt = prog.types.nullable(prim)
            var a = lowerer.lower(b.lhs, irTypeOf(opt))
            if (b.rhs.mutates && out.isVar(a)) {
                val t = out.temp(irTypeOf(opt))
                out.eMov(t, a)
                a = t
            }
            genEqualTo(a, opt, b.rhs, b.equality, b.op == BinaryOp.Ne, out.need(dst, b.type))
            return
        }
        if ((b.op == BinaryOp.Eq || b.op == BinaryOp.Ne) && usesEqualTo(b.lhs.type, b.rhs.type)) {
            val a = lowerer.lowerLhs(b.lhs, b.rhs)
            genEqualTo(a, b.lhs.type, b.rhs, b.equality, b.op == BinaryOp.Ne, out.need(dst, b.type))
            return
        }
        if (b.lhs.type.isRef()) {  // `===` / `!==`
            val a = lowerer.lowerLhs(b.lhs, b.rhs)
            val r = lowerer.lower(b.rhs)
            val eq = b.op == BinaryOp.Eq || b.op == BinaryOp.Identical
            out.eBinary(if (eq) irOp(Opcode.Eq, TypeKind.Ref) else irOp(Opcode.Ne, TypeKind.Ref), out.need(dst, b.type), a, r)
            return
        }
        val a = lowerer.lowerLhs(b.lhs, b.rhs)
        emitBinop(arithOp(b.op, b.lhs.type.kind), out.need(dst, b.type), a, b.rhs)
    }

    // Whether `==` of these types needs more than a primitive comparison.
    private fun usesEqualTo(a: SemType, b: SemType): Boolean =
        comparesOptional(a, b) || (a.isParam() && b.isParam()) || a.isStruct() || a.isRef()

    // `d = a == rhs` (or `!=` when `negate`), with `a` already lowered at type `at`.
    // Shared by binary `==` and `when` value conditions so both pick the same equality.
    internal fun genEqualTo(a: String, at: SemType, rhs: Expr, q: Equality?, negate: Boolean, d: String) {
        if (comparesOptional(at, rhs.type)) {
            val prim = if (at.isKind(SemTypeKind.Null)) rhs.type else at
            val r = lowerer.lower(rhs, irTypeOf(prog.types.nullable(prim)))
            emitCallTEquals(d, a, r, negate)
            return
        }
        if ((at.isParam() && rhs.type.isParam()) || at.isStruct()) {
            // As the type defines ==: by value, String content, else identity.
            emitCallTEquals(d, a, lowerer.lower(rhs), negate)
            return
        }
        if (at.isRef()) {
            val r = lowerer.lower(rhs)
            if (q != null) {
                genEquals(a, r, q, d)
                if (negate) out.eUnary(irOp(Opcode.Not), d, d)
                return
            }
            if (at.isKind(SemTypeKind.String) && rhs.type.isKind(SemTypeKind.String) && prog.stringEqualsFn != null) {
                val regs = ArrayList<String>()
                regs.add(a)
                regs.add(r)
                lowerer.calls.emitCall(prog.stringEqualsFn!!, d, regs)
                if (negate) out.eUnary(irOp(Opcode.Not), d, d)
                return
            }
            out.eBinary(if (negate) irOp(Opcode.Ne, TypeKind.Ref) else irOp(Opcode.Eq, TypeKind.Ref), d, a, r)
            return
        }
        emitBinop(arithOp(if (negate) BinaryOp.Ne else BinaryOp.Eq, at.kind), d, a, rhs)
    }

    private fun emitCallTEquals(d: String, a: String, r: String, negate: Boolean) {
        out.emit(IrCall(d, irOp(Opcode.CallT), IrMemberTarget.anyEquals(), IrArgs.of(a, r)).withSite(out.site()))
        if (negate) out.eUnary(irOp(Opcode.Not), d, d)
    }

    // `==` of primitives or structs where one side may be absent.
    private fun comparesOptional(a: SemType, b: SemType): Boolean =
        a.isValueOptional() || b.isValueOptional() ||
            ((a.isPrimitiveKind() || a.kind == SemTypeKind.Struct) && b.isKind(SemTypeKind.Null)) ||
            ((b.isPrimitiveKind() || b.kind == SemTypeKind.Struct) && a.isKind(SemTypeKind.Null))

    // `d = a == r` as `q` says: the same reference is equal, a null on one side
    // is not, else `a.equals(r)`.
    private fun genEquals(a: String, r: String, q: Equality, d: String) {
        val fn = q.fn
        if (fn == null) {
            val regs = ArrayList<String>()
            regs.add(a)
            regs.add(r)
            lowerer.calls.emitCall(prog.anyEqualsFn!!, d, regs)
            return
        }
        val differ = out.newBlock("eqdiffer")
        val lhsSet = out.newBlock("eqlhs")
        val rhsSet = out.newBlock("eqrhs")
        val no = out.newBlock("eqfalse")
        val end = out.newBlock("eqdone")
        out.eBinary(irOp(Opcode.Eq, TypeKind.Ref), d, a, r)
        out.emitBr(d, end, differ)
        out.switchTo(differ)
        out.emitNullTest(a, no, lhsSet)
        out.switchTo(lhsSet)
        out.emitNullTest(r, no, rhsSet)
        out.switchTo(rhsSet)
        var other = r
        if (q.test) {
            val target = irTypeValueOf(fn.params[0].type).nonNull()
            val isIt = out.temp(IrPrim.Bool)
            out.emit(IrTypeOp(isIt, irOp(Opcode.IsType), r, target))
            val typed = out.newBlock("eqtyped")
            out.emitBr(isIt, typed, no)
            out.switchTo(typed)
            other = out.temp(prog.types.nullable(fn.params[0].type))
            out.emit(IrTypeOp(other, irOp(Opcode.Cast), r, target))
        }
        val regs = ArrayList<String>()
        regs.add(out.asNonNull(a))
        regs.add(other)
        lowerer.calls.emitMethodCall(q.cls, fn, d, regs)
        out.emitJmp(end)
        out.switchTo(no)
        out.eConst(d, prog.types.boolT, 0L)
        out.emitJmp(end)
        out.switchTo(end)
    }

    // `dst` = the struct or primitive value of `e`, boxed (null if it is absent).
    internal fun genBox(e: Expr, dst: String) {
        val boxed = e.type
        val t = e.unboxed!!
        e.type = t
        e.unboxed = null
        var v = lowerer.lower(e)
        e.type = boxed
        e.unboxed = t
        if (dst.isEmpty()) return
        var end: IrBlock? = null
        if (t.nullable) {
            val absent = out.newBlock("boxnull")
            val present = out.newBlock("boxval")
            end = out.newBlock("boxed")
            out.emitNullTest(v, absent, present)
            out.switchTo(absent)
            out.eConst(dst, boxed, 0L)
            out.emitJmp(end)
            out.switchTo(present)
            v = out.asNonNull(v)
        }
        val ir = irTypeOf(prog.types.nonNull(t))
        val box = irBoxClassOf(ir)
        val obj = out.temp(IrRefType(IrNamed(box, false), false))
        val boxParts = IrQualName.parse(box)  // `Pair.__box<i32, i64>` for a generic struct's
        out.emit(IrNewOp(obj, boxParts).withSite(out.site()))
        out.emit(IrFieldStore(irStorageOp(Opcode.FieldStore, ir), obj, IrMemberRef(box, "value"), v))
        out.eMov(dst, obj)
        if (end != null) {
            out.emitJmp(end)
            out.switchTo(end)
        }
    }

    internal fun emitIsType(dst: String, v: String, targetType: SemType, negated: Boolean) {
        if (lowerer.errors.testsMembers(targetType)) {
            lowerer.errors.emitIsError(dst, v, targetType)
            if (negated) out.eUnary(irOp(Opcode.Not), dst, dst)
            return
        }
        // null is never an instance; tested separately
        val targetIr = if (!targetType.nullable && (targetType.isStruct() || targetType.isPrimitiveKind()))
                IrRefType(IrNamed(irBoxClassOf(irTypeOf(targetType)), false), false)
            else irTypeValueOf(targetType).nonNull()
        if (targetType.nullable) {
            val isNull = out.temp(IrPrim.Bool)
            out.eBinary(irOp(Opcode.Eq, TypeKind.Ref), isNull, v, out.nullReg(IrPrim.RefNull))
            val isT = out.temp(IrPrim.Bool)
            out.emit(IrTypeOp(isT, irOp(Opcode.IsType), v, targetIr))
            out.eBinary(irOp(Opcode.Or, TypeKind.Bool), dst, isNull, isT)
        } else {
            out.emit(IrTypeOp(dst, irOp(Opcode.IsType), v, targetIr))
        }
        if (negated) out.eUnary(irOp(Opcode.Not), dst, dst)
    }

    internal fun genIs(e: IsExpr, dst: String) {
        if (e.type.isNothing()) {
            lowerer.gen(e.operand, "")
            return
        }
        val v = lowerer.lower(e.operand)
        if (!dst.isEmpty()) emitIsType(dst, v, e.targetType!!, e.negated)
    }

    internal fun genCast(e: CastExpr, dst: String) {
        if (e.type.isNothing()) {
            lowerer.gen(e.operand, "")
            return
        }
        val v = lowerer.lower(e.operand)
        val targetIr = irTypeOf(e.targetType!!)
        val targetVal = irTypeValueOf(e.targetType!!)
        val unboxes = e.targetType!!.isStruct() || (e.targetType!!.isPrimitiveKind() && !e.targetType!!.nullable)
        if (unboxes && e.safe) {  // test the box, then lift the copy
            val okBb = out.newBlock("castok")
            val failBb = out.newBlock("castnull")
            val endBb = out.newBlock("endcast")
            val ok = out.temp(IrPrim.Bool)
            emitIsType(ok, v, e.targetType!!, false)
            out.emitBr(ok, okBb, failBb)
            out.switchTo(okBb)
            if (!dst.isEmpty()) {
                val s = out.temp(targetIr)
                out.emitUnbox(s, v, targetIr)
                out.eUnary(irOp(Opcode.OptLift), dst, s)
            }
            out.emitJmp(endBb)
            out.switchTo(failBb)
            if (!dst.isEmpty()) out.emit(IrNullary(dst, irOp(Opcode.OptNone)))
            out.emitJmp(endBb)
            out.switchTo(endBb)
            return
        }
        if (unboxes) {
            val d = if (!dst.isEmpty()) dst else out.temp(targetIr)
            out.emitUnbox(d, if (e.operand.type.nullable) out.asNonNull(v) else v, targetIr)
            return
        }
        if (e.safe) {
            val okBb = out.newBlock("castok")
            val failBb = out.newBlock("castnull")
            val endBb = out.newBlock("endcast")
            val ok = out.temp(IrPrim.Bool)
            out.emit(IrTypeOp(ok, irOp(Opcode.IsType), v, targetVal))
            out.emitBr(ok, okBb, failBb)
            out.switchTo(okBb)
            if (!dst.isEmpty()) out.emit(IrTypeOp(dst, irOp(Opcode.Cast), v, targetVal))
            out.emitJmp(endBb)
            out.switchTo(failBb)
            if (!dst.isEmpty()) out.eConst(dst, e.type, 0L)
            out.emitJmp(endBb)
            out.switchTo(endBb)
            return
        }
        val src = if (!e.targetType!!.nullable && e.operand.type.nullable) out.asNonNull(v) else v
        val d = if (!dst.isEmpty()) dst else out.temp(targetIr)
        out.emit(IrTypeOp(d, irOp(Opcode.Cast), src, targetVal))
    }
}
