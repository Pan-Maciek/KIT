// Addresses, loads and stores of variables' cells, fields, globals and structs.

// An optional struct that can be written through (PlaceLowering.optionalPlace).

import kit.collection.*

import kit.core.*

internal class OptionalPlace(val value: String, val ref: String)

// Where values live, and how to read, write and take a byref to them.
internal class PlaceLowering(private val lowerer: FnLowerer, private val out: FnEmitter) {
    private val prog: Program = lowerer.prog
    private val cellClass: String = cellClassName(lowerer.prog)

    // The cell class holding a captured `var` of type `t`.
    private fun cellName(t: SemType): IrQualName {
        val args = ArrayList<IrType>()
        args.add(irInnerType(t))
        return IrQualName(cellClass, args)
    }

    // `r` = a new cell for a captured `var` of type `t`.
    internal fun emitCellNew(r: String, t: SemType) {
        out.emit(IrNewOp(r, cellName(t)).withSite(out.site()))
    }

    internal fun cellIrType(t: SemType): IrType = IrRefType(IrNamed(cellName(t).render(), false), false)

    // The `v` field of the cell holding a captured `var` of type `t`.
    private fun cellMember(t: SemType): IrMemberRef = IrMemberRef(cellName(t).render(), "v")

    // A byref to the struct value `e`: to where it is stored, if that can be
    // written through or `forCall` is false and it cannot change anyway, else
    // to a copy (a method must not write a `val`).
    internal fun structAddr(e: Expr, forCall: Boolean): String {
        if (e is TempExpr) {
            val source = e.source ?: e
            if (source.byRef) return source.reg
        }
        if (e is NameExpr) {
            val sym = e.sym
            // (A smart cast from `Any` gives a copy.)
            // (Also a smart cast from `P?`: the struct is inside the optional.)
            if (sym != null && sym.type.kind == SemTypeKind.Struct) {
                val r = lowerer.lookupVar(sym)
                if (sym.isRef) return r
                if (sym.boxed) {  // the struct lives in the cell
                    val d = out.temp(byrefIr(e.type))
                    out.emit(IrFieldOp(d, irOp(Opcode.RefField), r, cellMember(sym.type)))
                    return d
                }
                return refLocal(r, e.type, forCall && sym.isVal)
            }
            val prop = e.prop
            if (prop != null && stableField(prop, forCall)) return refField(lowerer.thisReg(), prop)
            val g = e.global
            if (g != null && !(forCall && g.isVal)) return globalRef(g)
        }
        if (e is ThisExpr) return lowerer.lookupVar(e.sym!!)
        if (e is NotNullExpr) {
            val place = optionalPlace(e.operand, forCall)
            if (place != null) {
                out.eUnary(irOp(Opcode.OptUnwrap), out.temp(e.type), place.value)  // traps if absent
                return place.ref
            }
            if (e.operand.type.isStruct()) return structAddr(e.operand, forCall)
        }
        if (e is MemberExpr) {
            val q = e.qualified
            if (q != null) return structAddr(q, forCall)
            val prop = e.prop
            if (prop != null && !e.safe && stableField(prop, forCall))
                return refField(lowerReceiver(e.receiver, forCall), prop)
        }
        if (e is IndexExpr && e.getCall == null) {
            val t = e.target.type
            if (t is ArrayType && t.arrayKind == ArrayKind.Mutable) {
                val arr = lowerer.lowerLhs(e.target, e.args[0])
                val idx = lowerer.lower(e.args[0])
                val d = out.temp(byrefIr(e.type))
                out.eBinary(irOp(Opcode.RefElem), d, arr, idx)
                return d
            }
        }
        if (e is MemberCallExpr && e.builtin == Builtin.StructView) {
            val arr = lowerer.lowerLhs(e.receiver, e.args[0])
            val off = lowerer.lower(e.args[0])
            val d = out.temp(byrefIr(e.type))
            out.eBinary(irOp(Opcode.RefView), d, arr, off)
            return d
        }
        val v = lowerer.lower(e)
        return refLocal(v, e.type, out.isVar(v))
    }

    // The `P?` stored at `e`, if it can be written through (and `forCall` need
    // not keep it): its value, and a byref to the struct inside it.
    internal fun optionalPlace(e: Expr, forCall: Boolean): OptionalPlace? {
        if (e is NameExpr) {
            val sym = e.sym
            if (sym != null) {
                if (!sym.type.isValueOptional() || sym.isVal) return null
                val r = lowerer.lookupVar(sym)
                val d = out.temp(byrefIr(prog.types.nonNull(sym.type)))
                if (!sym.boxed) {
                    out.eUnary(irOp(Opcode.RefLocal), d, r)
                    return OptionalPlace(r, d)
                }
                val value = out.temp(sym.type)
                emitCellLoad(value, r, sym.type)
                out.emit(IrFieldOp(d, irOp(Opcode.RefField), r, cellMember(sym.type)))
                return OptionalPlace(value, d)
            }
            val prop = e.prop
            if (prop != null) return optionalField(lowerer.thisReg(), prop)
            val g = e.global
            if (g == null || g.isVal || !g.type!!.isValueOptional()) return null
            val value = out.temp(g.type!!)
            emitGlobalLoad(value, g)
            return OptionalPlace(value, globalRef(g))
        }
        if (e is MemberExpr) {
            val q = e.qualified
            if (q != null) return optionalPlace(q, forCall)
            val prop = e.prop ?: return null
            if (e.safe || prop.isVal || !prop.type!!.isValueOptional()) return null
            return optionalField(lowerReceiver(e.receiver, forCall), prop)
        }
        if (e is IndexExpr && e.getCall == null) {
            val t = e.target.type
            if (t is ArrayType && t.arrayKind == ArrayKind.Mutable && t.elem.isValueOptional()) {
                val arr = lowerer.lowerLhs(e.target, e.args[0])
                val idx = lowerer.lower(e.args[0])
                val value = out.temp(t.elem)
                out.eBinary(irOp(Opcode.ArrayLoad, TypeKind.Param), value, arr, idx)
                val d = out.temp(byrefIr(prog.types.nonNull(t.elem)))
                out.eBinary(irOp(Opcode.RefElem), d, arr, idx)
                return OptionalPlace(value, d)
            }
        }
        return null
    }

    internal fun optionalField(obj: String, p: PropSym): OptionalPlace? {
        if (p.isVal || p.isAccessor() || !p.type!!.isValueOptional()) return null
        val value = out.temp(p.type!!)
        emitFieldLoad(value, obj, p)
        return OptionalPlace(value, refInside(obj, p))
    }

    // Whether a byref to property `p` is as good as a copy: a `var`, or a
    // struct's `val` field that is only read. (A class's `readonly` field has
    // no byref.)
    private fun stableField(p: PropSym, forCall: Boolean): Boolean =
        !p.isAccessor() && (!p.isVal || (p.owner.isStruct() && !forCall))

    internal fun refLocal(reg: String, t: SemType, copy: Boolean): String {
        var r = reg
        if (copy) {
            r = out.temp(t)
            out.eMov(r, reg)
        }
        val d = out.temp(byrefIr(t))
        out.eUnary(irOp(Opcode.RefLocal), d, r)
        return d
    }

    private fun refField(obj: String, p: PropSym): String = refMember(obj, p, p.type!!)

    // A byref to the struct inside the field `p` of type `P?`.
    private fun refInside(obj: String, p: PropSym): String = refMember(obj, p, prog.types.nonNull(p.type!!))

    private fun refMember(obj: String, p: PropSym, t: SemType): String {
        val d = out.temp(byrefIr(t))
        out.emit(IrFieldOp(d, irOp(Opcode.RefField), obj, IrMemberRef(classIrRef(p.owner), p.name)))
        return d
    }

    // The receiver of a member of `e`: a byref for a struct.
    internal fun lowerReceiver(e: Expr, forCall: Boolean): String =
        if (e.type.isStruct()) structAddr(e, forCall) else lowerer.lower(e)

    // A trait's property is read and written through its accessor slots; so is a computed one of a class, which is
    // not stored (and not overridable: a direct call).
    private fun accessorDispatch(p: PropSym): ClassSym? = if (p.owner.isInterface) p.owner else null

    internal fun emitFieldLoad(dst: String, obj: String, p: PropSym) {
        val getter = p.getter
        if (getter != null) {
            val regs = ArrayList<String>()
            regs.add(obj)
            lowerer.calls.emitMethodCall(accessorDispatch(p), getter, dst, regs)
            return
        }
        val t = p.type!!
        if (p.owner.isStruct()) {
            val f = refField(obj, p)
            out.emit(IrUnary(dst, irStorageOp(Opcode.RefLoad, t), f))
            return
        }
        if (p.isLateinit()) {
            val raw = out.temp(irTypeOf(prog.types.nullable(t)))
            out.emit(IrFieldOp(raw, irStorageOp(Opcode.FieldLoad, t), obj, IrMemberRef(classIrRef(p.owner), p.name)))
            out.eMov(dst, out.asNonNull(raw))
            return
        }
        out.emit(IrFieldOp(dst, irStorageOp(Opcode.FieldLoad, t), obj, IrMemberRef(classIrRef(p.owner), p.name)))
    }

    internal fun emitFieldStore(obj: String, p: PropSym, v: String) {
        val setter = p.setter
        if (setter != null) {
            val regs = ArrayList<String>()
            regs.add(obj)
            regs.add(out.coerce(v, irTypeOf(p.type!!)))
            lowerer.calls.emitMethodCall(accessorDispatch(p), setter, "", regs)
            return
        }
        val t = p.type!!
        val st = irTypeOf(t)
        if (p.owner.isStruct()) {
            val f = refField(obj, p)
            out.emit(IrEffect(irStorageOp(Opcode.RefStore, t), IrArgs.of(f, v)))
            return
        }
        out.emit(IrFieldStore(irStorageOp(Opcode.FieldStore, t), obj, IrMemberRef(classIrRef(p.owner), p.name), out.coerce(v, st)))
    }

    internal fun emitCellLoad(dst: String, cellReg: String, t: SemType) {
        if (dst.isEmpty()) return
        out.emit(IrFieldOp(dst, irStorageOp(Opcode.FieldLoad, t), cellReg, cellMember(t)))
    }

    internal fun emitCellStore(cellReg: String, t: SemType, v: String) {
        val cv = out.coerce(v, irTypeOf(t))
        out.emit(IrFieldStore(irStorageOp(Opcode.FieldStore, t), cellReg, cellMember(t), cv))
    }

    // A struct or optional-value global is kept in a one-element array.
    private fun globalCell(g: GlobalSym): String {
        val arr = out.temp(prog.types.arrayOf(g.type!!))
        out.emit(IrGlobalLoad(arr, irOp(Opcode.GlobalLoad, TypeKind.Ref), g.ir()))
        return arr
    }

    private fun globalRef(g: GlobalSym): String {
        val arr = globalCell(g)
        val d = out.temp(byrefIr(prog.types.nonNull(g.type!!)))
        out.eBinary(irOp(Opcode.RefElem), d, arr, out.constI32(0))
        return d
    }

    internal fun emitGlobalLoad(dst: String, g: GlobalSym) {
        if (inGlobalCell(g.type!!)) {
            val arr = globalCell(g)
            out.emitArrayLoad(dst, arr, out.constI32(0), null, g.type!!)
            return
        }
        out.emit(IrGlobalLoad(dst, irStorageOp(Opcode.GlobalLoad, g.type!!), g.ir()))
    }

    internal fun emitGlobalStore(g: GlobalSym, v: String) {
        val st = irTypeOf(g.type!!)
        if (inGlobalCell(g.type!!)) {
            val arr = globalCell(g)
            out.emit(IrStore(irStorageOp(Opcode.ArrayStore, g.type!!), arr, IrOperand.imm(IrIntImm(0L)), out.coerce(v, st)))
            return
        }
        out.emit(IrGlobalStore(irStorageOp(Opcode.GlobalStore, g.type!!), g.ir(), out.coerce(v, st)))
    }

    internal fun emitGlobalInit(g: GlobalSym, v: String) {
        if (inGlobalCell(g.type!!)) {
            val st = irTypeOf(g.type!!)
            val arr = out.temp(prog.types.arrayOf(g.type!!))
            out.emit(IrUnary(arr, irStorageOp(Opcode.ArrayNew, g.type!!), out.constI32(1)).withSite(out.site()))
            out.emit(IrStore(irStorageOp(Opcode.ArrayStore, g.type!!), arr, IrOperand.imm(IrIntImm(0L)), out.coerce(v, st)))
            out.emit(IrGlobalStore(irOp(Opcode.GlobalStore, TypeKind.Ref), g.ir(), arr))
            return
        }
        emitGlobalStore(g, v)
    }
}
