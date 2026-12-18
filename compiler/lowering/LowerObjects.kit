// Object literals (docs/design/object-construction.md): `Person { name = n, age }` in a `constructor fun`.

// One value an object literal evaluates before it allocates. `srcOwner`: the expression names another object's
// `inline` array, and its register is that object.

import kit.collection.*

import kit.core.*

internal class LitOp(val expr: Expr, val want: IrType, val srcOwner: Boolean)

// Lowers an object literal. Every value (the fields as written, then the defaults of those left out) is computed
// first; only then is the object allocated, its fields stored once each and its `inline` array filled, so that the
// object is complete before anything else can see it.
internal class ObjectLowering(private val lowerer: FnLowerer, private val out: FnEmitter) {
    internal fun genObjectLit(e: ObjectLitExpr, dst: String) {
        val c = e.cls!!
        val plan = ArrayList<LitOp>()
        val storeProps = ArrayList<PropSym>()
        val storeAt = ArrayList<Int>()
        var inlineAt = 0
        var inlineLam: LambdaExpr? = null
        val fill = e.inlineField
        for (fi in e.fields) {
            val p = fi.prop!!
            if (fi === fill) {
                inlineAt = plan.size()
                inlineLam = planInline(e, plan)
                continue
            }
            val v = fi.expr!!
            storeProps.add(p)
            storeAt.add(plan.size())
            plan.add(LitOp(v, irTypeOf(p.type!!), false))
        }
        for (j in 0..<e.defaultProps.size()) {
            val p = e.defaultProps[j]
            storeProps.add(p)
            storeAt.add(plan.size())
            plan.add(LitOp(e.defaultInits[j], irTypeOf(p.type!!), false))
        }
        val all = ArrayList<Expr>()
        for (op in plan) all.add(op.expr)
        if (lowerer.anyNothing(all)) {
            lowerer.genUntilNothing(all)
            return
        }
        val mark = out.mark()
        val regs = evaluate(plan)
        val self = out.addLocalReg(if (c.isStruct()) "lit" else "obj", irTypeOf(c.type), true)
        if (c.isStruct()) {
            val r = out.temp(byrefIr(c.type))
            out.eUnary(irOp(Opcode.RefLocal), r, self)
            for (k in 0..<storeProps.size()) lowerer.places.emitFieldStore(r, storeProps[k], regs[storeAt[k]])
            if (!dst.isEmpty()) out.eMov(dst, self)
            out.release(mark)
            return
        }
        if (e.inlineKind != InlineInit.None) {
            val len = inlineLength(e, regs, inlineAt)
            out.emit(IrUnary(self, irOp(Opcode.NewInline), len).withSite(out.site()))
        } else {
            out.emit(IrNewOp(self, LowerNames.ofClass(c)).withSite(out.site()))
        }
        for (k in 0..<storeProps.size()) lowerer.places.emitFieldStore(self, storeProps[k], regs[storeAt[k]])
        if (e.inlineKind != InlineInit.None) fillInline(e, self, regs, inlineAt, inlineLam)
        var ti = c.allInterfaces.size() - 1
        while (ti >= 0) {  // the `init` blocks of the traits, those they extend first
            val t = c.allInterfaces[ti]
            ti--
            if (c.isDelegated(t)) continue
            val tin = t.traitInit ?: continue
            val targs = ArrayList<String>()
            targs.add(self)
            lowerer.calls.emitCall(tin, "", targs)
        }
        if (!dst.isEmpty()) out.eMov(dst, self)
        out.release(mark)
    }

    // The operands of the `inline` field's value, in the order written. A lambda that can run in place is not one.
    private fun planInline(e: ObjectLitExpr, plan: ArrayList<LitOp>): LambdaExpr? {
        val kind = e.inlineKind
        var inlined: LambdaExpr? = null
        for (k in 0..<e.inlineArgs.size()) {
            val a = e.inlineArgs[k]
            if (kind == InlineInit.SizedInit && k == 1) {
                val lam = inlinableLambda(a)
                if (lam != null) {
                    inlined = lam
                    continue
                }
                plan.add(LitOp(a, irTypeOf(a.type), false))
                continue
            }
            val isSource = (kind == InlineInit.CopyOf && k == 0) || kind == InlineInit.CopyConcat
            if (isSource && isInlineArray(a)) {
                plan.add(LitOp((a as MemberExpr).receiver, IrPrim.Void, true))
                // The receiver is the operand; the source is read from it.
                continue
            }
            plan.add(LitOp(a, if (isSource) irTypeOf(a.type) else IrPrim.I32, false))
        }
        return inlined
    }

    private fun isInlineArray(a: Expr): Boolean {
        if (a !is MemberExpr) return false
        val p = a.prop
        return p != null && p.isInline()
    }

    // The initializer lambda of `Array<T>(n) { i -> ... }` if it is written out and can be lowered where it is
    // (no `closure.new`, no `closure.call`): it does not return from itself, cannot fail, and takes its index as a
    // plain value.
    internal fun inlinableLambda(a: Expr): LambdaExpr? {
        if (a !is LambdaExpr || a.hasReturn || a.paramSyms.size() != 1) return null
        val ft = a.type
        if (ft !is FuncType || ft.errors != null) return null
        val ps = a.paramSyms[0]
        if (ps.boxed || ps.isRef) return null
        return a
    }

    // Evaluates the operands in order. A later one that assigns a variable an earlier one read forces a copy.
    private fun evaluate(plan: ArrayList<LitOp>): ArrayList<String> {
        val n = plan.size()
        val laterMut = Array<Boolean>(n)
        var i = n - 1
        while (i > 0) {
            laterMut[i - 1] = laterMut[i] || plan[i].expr.mutates
            i--
        }
        val regs = ArrayList<String>()
        for (k in 0..<n) {
            val op = plan[k]
            var r = ""
            if (op.srcOwner) {
                // The object whose inline array is read: its register, copied when later operands could change it.
                r = lowerer.places.lowerReceiver(op.expr, false)
                if (laterMut[k] && out.isVar(r)) {
                    val t = out.temp(op.expr.type)
                    out.eMov(t, r)
                    r = t
                }
            } else {
                r = lowerer.lower(op.expr, op.want)
                if (laterMut[k] && out.isVar(r)) {
                    val t = out.temp(op.expr.type)
                    out.eMov(t, r)
                    r = t
                }
            }
            regs.add(r)
        }
        return regs
    }

    // The element count of a source: `array.len`, or `field.array.len` of the object that holds an inline array.
    private fun lengthOf(a: Expr, r: String): String {
        val len = out.temp(IrPrim.I32)
        out.eUnary(if (isInlineArray(a)) irOp(Opcode.FieldArrayLen) else irOp(Opcode.ArrayLen), len, r)
        return len
    }

    // The length of the inline array to allocate, before the object exists.
    private fun inlineLength(e: ObjectLitExpr, regs: ArrayList<String>, at: Int): String {
        when (e.inlineKind) {
            InlineInit.Sized, InlineInit.SizedInit -> return regs[at]
            InlineInit.CopyOf -> return regs[at + 2]
            else -> {
                val la = lengthOf(e.inlineArgs[0], regs[at])
                val lb = lengthOf(e.inlineArgs[1], regs[at + 1])
                val total = out.temp(IrPrim.I32)
                out.eBinary(irOp(Opcode.Add, TypeKind.I32), total, la, lb)
                return total
            }
        }
    }

    private fun fillInline(e: ObjectLitExpr, self: String, regs: ArrayList<String>, at: Int, inlined: LambdaExpr?) {
        val elem = (e.inlineField!!.prop!!.type as ArrayType).elem
        when (e.inlineKind) {
            InlineInit.SizedInit -> fillWithLambda(e, self, regs, at, inlined, elem)
            InlineInit.CopyOf -> {
                val src = regs[at]
                val from = regs[at + 1]
                val len = regs[at + 2]
                val zero = out.temp(IrPrim.I32)
                out.emit(IrConst(zero, irOp(Opcode.ConstI32), IrIntImm(0L)))
                copyRange(self, e.inlineArgs[0], src, from, len, zero, elem)
            }
            InlineInit.CopyConcat -> {
                val zero = out.temp(IrPrim.I32)
                out.emit(IrConst(zero, irOp(Opcode.ConstI32), IrIntImm(0L)))
                val lenA = lengthOf(e.inlineArgs[0], regs[at])
                val lenB = lengthOf(e.inlineArgs[1], regs[at + 1])
                copyRange(self, e.inlineArgs[0], regs[at], zero, lenA, zero, elem)
                copyRange(self, e.inlineArgs[1], regs[at + 1], zero, lenB, lenA, elem)
            }
        }
    }

    // `self[to + i] = src[from + i]` for `i` in `0..<len`; each load checks its bounds.
    private fun copyRange(
        self: String, srcExpr: Expr, src: String, from: String, len: String, to: String, elem: SemType
    ) {
        val i = out.temp(IrPrim.I32)
        out.emit(IrConst(i, irOp(Opcode.ConstI32), IrIntImm(0L)))
        val test = out.newBlock("arrcopy")
        val body = out.newBlock("arrcbody")
        val exit = out.newBlock("arrcend")
        out.switchTo(test)
        val cmp = out.temp(IrPrim.Bool)
        out.eBinary(irOp(Opcode.Lt, TypeKind.I32), cmp, i, len)
        out.emitBr(cmp, body, exit)
        out.switchTo(body)
        val from2 = out.temp(IrPrim.I32)
        out.eBinary(irOp(Opcode.Add, TypeKind.I32), from2, from, i)
        val to2 = out.temp(IrPrim.I32)
        out.eBinary(irOp(Opcode.Add, TypeKind.I32), to2, to, i)
        val x = out.temp(irTypeOf(elem))
        if (isInlineArray(srcExpr)) out.emitFieldArrayLoad(x, src, from2, null, elem)
        else out.emitArrayLoad(x, src, from2, null, elem)
        out.emitFieldArrayStore(self, to2, null, x, elem)
        out.eBinaryImm(irOp(Opcode.Add, TypeKind.I32), i, i, IrIntImm(1L))
        out.emitJmp(test)
        out.switchTo(exit)
    }

    // The value of the lambda body with its parameter bound to register `i`, evaluated where it is.
    private fun lowerInPlace(lam: LambdaExpr, i: String, elem: SemType): String {
        val mark = out.mark()
        lowerer.bindVar(lam.paramSyms[0], i)
        val v = lowerer.lower(lam.body, irTypeOf(elem))
        val valR = out.temp(irTypeOf(elem))
        out.eMov(valR, v)
        out.release(mark)
        return valR
    }

    // `String.create(len) { i -> ... }` with the lambda written out: what the constructor function does (allocate
    // the object with its inline array, fill it) with the lambda body lowered in place, so no closure is made and
    // there is no call per element. `lam` is `inlinableLambda(m.args[1])`.
    internal fun genInlineCreate(m: MemberCallExpr, lam: LambdaExpr, dst: String) {
        val elem = (lam.type as FuncType).ret
        val mark = out.mark()
        var len = lowerer.lower(m.args[0], IrPrim.I32)
        if (out.isVar(len)) {  // the lambda may assign the variable the length was read from
            val t = out.temp(IrPrim.I32)
            out.eMov(t, len)
            len = t
        }
        val self = out.addLocalReg("obj", irTypeOf(m.type), true)
        out.emit(IrUnary(self, irOp(Opcode.NewInline), len).withSite(out.site()))
        val lenR = out.temp(IrPrim.I32)
        out.eUnary(irOp(Opcode.FieldArrayLen), lenR, self)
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
        val valR = lowerInPlace(lam, i, elem)
        out.emitFieldArrayStore(self, i, null, valR, elem)
        out.eBinaryImm(irOp(Opcode.Add, TypeKind.I32), i, i, IrIntImm(1L))
        out.emitJmp(test)
        out.switchTo(exit)
        if (!dst.isEmpty()) out.eMov(dst, self)
        out.release(mark)
    }

    // `Array<T>(n) { i -> ... }`: the lambda body runs in place for each index (or, if it cannot, is called).
    private fun fillWithLambda(
        e: ObjectLitExpr, self: String, regs: ArrayList<String>, at: Int, inlined: LambdaExpr?, elem: SemType
    ) {
        var fnReg = ""
        if (inlined == null) {
            fnReg = out.asNonNull(regs[at + 1])
            if (out.isVar(fnReg)) {
                val ft = out.temp(e.inlineArgs[1].type)
                out.eMov(ft, fnReg)
                fnReg = ft
            }
        }
        val lenR = out.temp(IrPrim.I32)
        out.eUnary(irOp(Opcode.FieldArrayLen), lenR, self)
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
        var valR = ""
        if (inlined != null) {
            valR = lowerInPlace(inlined, i, elem)
        } else {
            valR = out.temp(irTypeOf(elem))
            out.emit(IrCall(valR, irOp(Opcode.ClosureCall), IrRegTarget(fnReg), IrArgs.of(i)).withSite(out.site()))
        }
        out.emitFieldArrayStore(self, i, null, valR, elem)
        out.eBinaryImm(irOp(Opcode.Add, TypeKind.I32), i, i, IrIntImm(1L))
        out.emitJmp(test)
        out.switchTo(exit)
    }
}
