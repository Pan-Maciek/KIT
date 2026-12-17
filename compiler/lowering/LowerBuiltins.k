// Builtin functions, primitive methods, arrays and integer conversions.

import kit.collection.*

import kit.core.*

private fun bitwiseOp(b: Builtin, k: SemTypeKind): IrOpInfo {
    val opcode = when (b) {
        Builtin.Or -> Opcode.Or
        Builtin.Xor -> Opcode.Xor
        Builtin.Shl -> Opcode.Shl
        Builtin.Shr -> Opcode.Shr
        Builtin.Ushr -> Opcode.Ushr
        else -> Opcode.And
    }
    return irOp(opcode, if (k == SemTypeKind.Boolean) TypeKind.Bool else arithMod(k))
}

// Operations the language provides without a declaration to call.
internal class BuiltinLowering(private val lowerer: FnLowerer, private val out: FnEmitter) {
    internal fun isArrayMethod(b: Builtin): Boolean =
        b == Builtin.ArrayFreeze || b == Builtin.ArrayToImmutable || b == Builtin.ArrayToArray

    // `d` = the mutable array `arr`, made immutable in place.
    private fun emitFreeze(d: String, arr: String, elem: SemType) {
        val immutableIr = IrRefType.array(irInnerType(elem), ArrayKind.Immutable)
        // array.freeze needs exactly that register type.
        val dt = out.regType(d)
        val direct = dt != null && dt.nonNull() == immutableIr
        val frozen = if (direct) d else out.temp(immutableIr)
        out.eUnary(irOp(Opcode.ArrayFreeze), frozen, arr)
        if (!direct) out.eMov(d, frozen)
    }

    // A fresh mutable array with the elements of `src`.
    private fun emitArrayCopy(src: String, elem: SemType): String {
        val len = out.temp(IrPrim.I32)
        out.eUnary(irOp(Opcode.ArrayLen), len, src)
        val arr = out.temp(IrRefType.array(irInnerType(elem), ArrayKind.Mutable))
        out.emit(IrUnary(arr, irStorageOp(Opcode.ArrayNew, elem), len).withSite(out.site()))
        val i = out.temp(IrPrim.I32)
        out.emit(IrConst(i, irOp(Opcode.ConstI32), IrIntImm(0L)))
        val test = out.newBlock("copy")
        val body = out.newBlock("copybody")
        val exit = out.newBlock("copyend")
        out.switchTo(test)
        val cmp = out.temp(IrPrim.Bool)
        out.eBinary(irOp(Opcode.Lt, TypeKind.I32), cmp, i, len)
        out.emitBr(cmp, body, exit)
        out.switchTo(body)
        val x = out.temp(irTypeOf(elem))
        out.emitArrayLoad(x, src, i, null, elem)
        out.emit(IrStore(irStorageOp(Opcode.ArrayStore, elem), arr, IrOperand.reg(i), out.coerce(x, irTypeOf(elem))))
        out.eBinaryImm(irOp(Opcode.Add, TypeKind.I32), i, i, IrIntImm(1L))
        out.emitJmp(test)
        out.switchTo(exit)
        return arr
    }

    // unsafeFreeze(), toImmutableArray() and toArray() on the array in `r`.
    internal fun emitArrayMethod(mc: MemberCallExpr, r: String, dst: String) {
        // The receiver may be nullable here (`a?.toArray()`); `src` is not.
        val from = mc.receiver.type as ArrayType
        val elem = from.elem
        val src = out.asNonNull(r)
        val d = if (!dst.isEmpty()) dst else out.temp(mc.type)
        if (mc.builtin == Builtin.ArrayFreeze) {
            emitFreeze(d, src, elem)
        } else if (mc.builtin == Builtin.ArrayToArray) {
            out.eMov(d, emitArrayCopy(src, elem))
        } else if (from.arrayKind == ArrayKind.Immutable) {
            out.eMov(d, src)
        } else if (from.arrayKind == ArrayKind.Mutable) {
            emitFreeze(d, emitArrayCopy(src, elem), elem)
        } else {
            // A read-only view of an immutable array needs no copy.
            val immutableIr = IrRefType.array(irInnerType(elem), ArrayKind.Immutable)
            val same = out.newBlock("immsame")
            val copy = out.newBlock("immcopy")
            val done = out.newBlock("immdone")
            val ok = out.temp(IrPrim.Bool)
            out.emit(IrTypeOp(ok, irOp(Opcode.IsType), src, IrRefType.array(irInnerType(elem), ArrayKind.Immutable)))
            out.emitBr(ok, same, copy)
            out.switchTo(same)
            val cast = out.temp(immutableIr)
            out.emit(IrTypeOp(cast, irOp(Opcode.Cast), src, IrRefType.array(irInnerType(elem), ArrayKind.Immutable)))
            out.eMov(d, cast)
            out.emitJmp(done)
            out.switchTo(copy)
            emitFreeze(d, emitArrayCopy(src, elem), elem)
            out.emitJmp(done)
            out.switchTo(done)
        }
    }

    // --- Integer conversions ---
    // `k` is the kind of the source register `r`. Narrow registers widen into
    // i32 (and unsigned ones into u32) by themselves.

    // `r`, of an unsigned 32- or 64-bit kind, as the signed type of its width.
    private fun asSigned(r: String, k: SemTypeKind): String {
        val from = opTypeName(k)
        val to = if (k == SemTypeKind.ULong) IrPrim.I64 else IrPrim.I32
        val t = out.temp(to)
        out.eUnary(irConvertOp(from, to.render()), t, r)
        return t
    }

    // The low 32 bits of the integer `r`, or the integer itself if narrower.
    private fun asI32(r: String, k: SemTypeKind): String {
        if (k == SemTypeKind.UInt) return asSigned(r, k)
        if (k == SemTypeKind.Long) {
            val t = out.temp(IrPrim.I32)
            out.eUnary(irOp(Opcode.I64ToI32), t, r)
            return t
        }
        if (k == SemTypeKind.ULong) {
            val low = out.temp(IrPrim.U32)
            out.eUnary(irOp(Opcode.U64ToU32), low, r)
            return asSigned(low, SemTypeKind.UInt)
        }
        return r
    }

    private fun emitNarrowTo(dst: String, r: String, k: SemTypeKind, to: SemTypeKind, ir: IrType) {
        if (k == to) out.eMov(dst, r)
        else out.eUnary(irConvertOp("i32", ir.render()), dst, asI32(r, k))
    }

    private fun emitToUInt(dst: String, r: String, k: SemTypeKind) {
        if (k == SemTypeKind.Double) out.eUnary(irOp(Opcode.F64ToU32), dst, r)
        else if (k == SemTypeKind.ULong) out.eUnary(irOp(Opcode.U64ToU32), dst, r)
        else if (k == SemTypeKind.UInt || k == SemTypeKind.UByte || k == SemTypeKind.UShort) out.eMov(dst, r)
        else out.eUnary(irOp(Opcode.I32ToU32), dst, asI32(r, k))
    }

    // Unsigned sources zero-extend, signed ones sign-extend.
    private fun emitToLong(dst: String, r: String, k: SemTypeKind) {
        if (k == SemTypeKind.Double) out.eUnary(irOp(Opcode.F64ToI64), dst, r)
        else if (k == SemTypeKind.ULong) out.eUnary(irOp(Opcode.U64ToI64), dst, r)
        else if (k == SemTypeKind.Long) out.eMov(dst, r)
        else if (k == SemTypeKind.UInt) out.eUnary(irOp(Opcode.U32ToI64), dst, r)
        else out.eUnary(irOp(Opcode.I32ToI64), dst, r)
    }

    private fun emitToULong(dst: String, r: String, k: SemTypeKind) {
        if (k == SemTypeKind.Double) out.eUnary(irOp(Opcode.F64ToU64), dst, r)
        else if (k == SemTypeKind.ULong) out.eMov(dst, r)
        else if (k == SemTypeKind.UInt || k == SemTypeKind.UByte || k == SemTypeKind.UShort)
            out.eUnary(irOp(Opcode.U32ToU64), dst, r)
        else {
            val wide = out.temp(IrPrim.I64)
            emitToLong(wide, r, k)
            out.eUnary(irOp(Opcode.I64ToU64), dst, wide)
        }
    }

    internal fun genBuiltinCall(c: CallExpr, bt: CallBuiltin, dst: String) {
        when (bt.kind) {
            Builtin.Println -> {
                if (c.args.isEmpty()) {
                    val s = out.temp(IrPrim.string())
                    out.emit(IrConst(s, irOp(Opcode.ConstStr), IrStrImm("")))
                    out.emit(IrEffect(irOp(Opcode.Print, TypeKind.Ref), IrArgs.of(s)))
                    return
                }
                val a = bt.printed ?: c.args[0]
                val t = a.type
                if (t.isKind(SemTypeKind.Null)) {
                    lowerer.gen(a, "")
                    out.emit(IrEffect(irOp(Opcode.Print, TypeKind.Ref), IrArgs.of(out.nullReg(IrPrim.string(true)))))
                    return
                }
                val v = lowerer.lower(a)
                val op = when (t.kind) {
                    SemTypeKind.Int, SemTypeKind.Byte, SemTypeKind.UByte, SemTypeKind.Short,
                    SemTypeKind.UShort -> irOp(Opcode.Print, TypeKind.I32)
                    SemTypeKind.Long -> irOp(Opcode.Print, TypeKind.I64)
                    SemTypeKind.UInt -> irOp(Opcode.Print, TypeKind.U32)
                    SemTypeKind.ULong -> irOp(Opcode.Print, TypeKind.U64)
                    SemTypeKind.Double -> irOp(Opcode.Print, TypeKind.F64)
                    SemTypeKind.Boolean -> irOp(Opcode.Print, TypeKind.Bool)
                    else -> irOp(Opcode.Print, TypeKind.Ref)
                }
                out.emit(IrEffect(op, IrArgs.of(v)))
            }
            Builtin.NewArray, Builtin.AllocArray -> {
                val n = lowerer.lower(c.args[0])
                val t = c.type as ArrayType
                val d = out.need(dst, c.type)
                // array.new needs a mutable array register: `dst` may be an
                // `Any` or read-only one, and ImmutableArray<T>(n) freezes.
                val mutableIr = IrRefType.array(irInnerType(t.elem), ArrayKind.Mutable)
                val dt = out.regType(d)
                val direct = dt != null && dt.nonNull() == mutableIr
                val arr = if (direct) d else out.temp(mutableIr)
                out.emit(IrUnary(arr, irStorageOp(Opcode.ArrayNew, t.elem), n).withSite(out.site()))
                if (t.arrayKind == ArrayKind.Immutable) emitFreeze(d, arr, t.elem)
                else if (!direct) out.eMov(d, arr)
            }
            Builtin.ArrayInit -> {
                val n = lowerer.lowerLhs(c.args[0], c.args[1])
                var fnReg = out.asNonNull(lowerer.lower(c.args[1]))
                if (out.isVar(fnReg)) {
                    val ft = out.temp(c.args[1].type)
                    out.eMov(ft, fnReg)
                    fnReg = ft
                }
                val t = c.type as ArrayType
                val elem = t.elem
                val st = irTypeOf(elem)
                val arr = out.temp(IrRefType.array(irInnerType(elem), ArrayKind.Mutable))
                out.emit(IrUnary(arr, irStorageOp(Opcode.ArrayNew, elem), n).withSite(out.site()))
                val lenR = out.temp(IrPrim.I32)
                out.eUnary(irOp(Opcode.ArrayLen), lenR, arr)
                val i = out.temp(IrPrim.I32)
                out.emit(IrConst(i, irOp(Opcode.ConstI32), IrIntImm(0L)))
                val test = out.newBlock("arrinit")
                val body = out.newBlock("arrbody")
                val exit = out.newBlock("arrend")
                out.switchTo(test)
                val cmp = out.temp(IrPrim.Bool)
                out.eBinary(irOp(Opcode.Lt, TypeKind.I32), cmp, i, lenR)
                out.emitBr(cmp, body, exit)
                out.switchTo(body)
                val valR = out.temp(irTypeOf(elem))
                out.emit(IrCall(valR, irOp(Opcode.ClosureCall), IrRegTarget(fnReg), IrArgs.of(i)).withSite(out.site()))
                val cv = out.coerce(valR, st)
                out.emit(IrStore(irStorageOp(Opcode.ArrayStore, elem), arr, IrOperand.reg(i), cv))
                out.eBinaryImm(irOp(Opcode.Add, TypeKind.I32), i, i, IrIntImm(1L))
                out.emitJmp(test)
                out.switchTo(exit)
                if (t.arrayKind == ArrayKind.Immutable) emitFreeze(out.need(dst, c.type), arr, elem)
                else out.eMov(dst, arr)
            }
            Builtin.SizeOf, Builtin.AlignOf -> {
                val cls = bt.layoutStruct!!
                val v = if (bt.kind == Builtin.SizeOf) cls.structSize else cls.structAlign
                if (!dst.isEmpty()) out.eConst(dst, c.type, v.toLong())
            }
            Builtin.DefaultValue -> {
                if (!dst.isEmpty()) out.eConst(dst, c.type, 0L)
            }
            Builtin.ArrayOf -> {
                val elem = (c.type as ArrayType).elem
                val want = ArrayList<IrType>()
                for (i in 0 until c.args.size()) want.add(irTypeOf(elem))
                val vals = lowerer.lowerOperands(c.args, want)
                val lenR = out.temp(IrPrim.I32)
                out.emit(IrConst(lenR, irOp(Opcode.ConstI32), IrIntImm(c.args.size().toLong())))
                val arr = out.temp(c.type)
                out.emit(IrUnary(arr, irStorageOp(Opcode.ArrayNew, elem), lenR).withSite(out.site()))
                for (i in 0 until vals.size()) {
                    out.emit(IrStore(irStorageOp(Opcode.ArrayStore, elem), arr, IrOperand.imm(IrIntImm(i.toLong())), vals[i]))
                }
                out.eMov(dst, arr)
            }
            Builtin.HashOf -> {
                val a = c.args[0]
                val t = a.type
                if (t.isKind(SemTypeKind.Null)) {
                    lowerer.gen(a, "")
                    if (!dst.isEmpty()) out.eConst(dst, c.type, 0L)
                    return
                }
                val v = lowerer.lower(a)
                val d = out.need(dst, c.type)
                if (t.isParam() || t.kind == SemTypeKind.Struct || t.isNullablePrimitive()) {
                    out.emit(IrCall(d, irOp(Opcode.CallT), IrMemberTarget.anyHashCode(), IrArgs.of(v)).withSite(out.site()))  // as the type defines it
                } else if (t.isKind(SemTypeKind.Int) || t.isNarrowInt() || t.isKind(SemTypeKind.Char) ||
                    t.isKind(SemTypeKind.UInt)) {
                    val w = if (t.isKind(SemTypeKind.UInt)) asSigned(v, t.kind) else v
                    out.eUnary(irOp(Opcode.Hash, TypeKind.I32), d, w)
                } else if (t.isKind(SemTypeKind.Long) || t.isKind(SemTypeKind.ULong)) {
                    val w = if (t.isKind(SemTypeKind.ULong)) asSigned(v, t.kind) else v
                    out.eUnary(irOp(Opcode.Hash, TypeKind.I64), d, w)
                } else if (t.isKind(SemTypeKind.Boolean)) {
                    out.eUnary(irOp(Opcode.Hash, TypeKind.Bool), d, v)
                } else if (t.isKind(SemTypeKind.Double)) {
                    out.eUnary(irOp(Opcode.Hash, TypeKind.F64), d, v)
                } else {
                    val hfn = bt.hashFn
                    if (hfn != null) {
                        val regs = ArrayList<String>()
                        regs.add(v)
                        if (t.nullable) {
                            val onNull = out.newBlock("hnull")
                            val nonNull = out.newBlock("hval")
                            val join = out.newBlock("hdone")
                            out.emitNullTest(v, onNull, nonNull)
                            out.switchTo(onNull)
                            out.eConst(d, c.type, 0L)
                            out.emitJmp(join)
                            out.switchTo(nonNull)
                            lowerer.calls.emitMethodCall(bt.hashOwner, hfn, d, regs)
                            out.emitJmp(join)
                            out.switchTo(join)
                        } else {
                            lowerer.calls.emitMethodCall(bt.hashOwner, hfn, d, regs)
                        }
                    } else {  // arrays and function values: `Any`'s own
                        out.emit(IrCall(d, irOp(Opcode.CallT), IrMemberTarget.anyHashCode(), IrArgs.of(v)).withSite(out.site()))
                    }
                }
            }
            else -> {}
        }
    }

    internal fun emitPrimitiveCall(m: MemberCallExpr, r: String, dst: String) {
        val k = m.receiver.type.kind
        if (dst.isEmpty()) {
            for (a in m.args) lowerer.gen(a, "")
            return
        }
        when (m.builtin) {
            Builtin.ToByte -> emitNarrowTo(dst, r, k, SemTypeKind.Byte, IrPrim.I8)
            Builtin.ToUByte -> emitNarrowTo(dst, r, k, SemTypeKind.UByte, IrPrim.U8)
            Builtin.ToShort -> emitNarrowTo(dst, r, k, SemTypeKind.Short, IrPrim.I16)
            Builtin.ToUShort -> emitNarrowTo(dst, r, k, SemTypeKind.UShort, IrPrim.U16)
            Builtin.ToInt -> {
                if (k == SemTypeKind.Double) out.eUnary(irOp(Opcode.F64ToI32), dst, r)
                else out.eMov(dst, asI32(r, k))
            }
            Builtin.ToUInt -> emitToUInt(dst, r, k)
            Builtin.ToLong -> emitToLong(dst, r, k)
            Builtin.ToULong -> emitToULong(dst, r, k)
            Builtin.ToDouble -> {
                val from = if (k == SemTypeKind.Double) "" else opTypeName(k)
                if (from.isEmpty()) out.eMov(dst, r)
                else out.eUnary(irConvertOp(from, "f64"), dst, r)
            }
            Builtin.ToChar -> emitNarrowTo(dst, r, k, SemTypeKind.Char, IrPrim.Char)
            Builtin.Inv -> {
                val ones = if (k == SemTypeKind.UInt) IrIntImm(4294967295L)
                    else if (k == SemTypeKind.ULong) IrIntImm.unsigned(-1L) else IrIntImm(-1L)
                out.eBinaryImm(irOp(Opcode.Xor, arithMod(k)), dst, r, ones)
            }
            Builtin.Not -> out.eUnary(irOp(Opcode.Not), dst, r)
            Builtin.And, Builtin.Or, Builtin.Xor, Builtin.Shl, Builtin.Shr, Builtin.Ushr -> {
                val op = bitwiseOp(m.builtin, k)
                val arg = m.args[0]
                val shift = m.builtin == Builtin.Shl || m.builtin == Builtin.Shr || m.builtin == Builtin.Ushr
                // The shift count is an Int; the op wants its own type.
                if (shift && k != SemTypeKind.Int && literalImm(arg) == null) {
                    val count = out.temp(opType(k))
                    val n = lowerer.lower(arg)
                    if (k == SemTypeKind.UInt) emitToUInt(count, n, SemTypeKind.Int)
                    else if (k == SemTypeKind.ULong) emitToULong(count, n, SemTypeKind.Int)
                    else emitToLong(count, n, SemTypeKind.Int)
                    out.eBinary(op, dst, r, count)
                } else {
                    lowerer.exprs.emitBinop(op, dst, r, arg)
                }
            }
            else -> {}
        }
    }
}
