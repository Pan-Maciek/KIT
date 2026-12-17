// Conditions, `if`, `when` and loops.

import kit.collection.*

import kit.core.*

private type LoopTargets = (brk: IrBlock, cont: IrBlock)

// A constant `when` condition's i32 `switch` key (`Int?` is not supported yet,
// so "no key" is a null SwitchKey).
private class SwitchKey(val value: Int)

// Branching control flow; owns the targets of `break` and `continue`.
internal class ControlFlowLowering(private val lowerer: FnLowerer, private val out: FnEmitter) {
    // Enclosing loops, innermost last.
    private val loops: ArrayList<LoopTargets> = ArrayList<LoopTargets>()

    internal fun genBreak() {
        out.emitJmp(loops.last().brk)
    }

    internal fun genContinue() {
        out.emitJmp(loops.last().cont)
    }

    internal fun genIf(e: IfExpr, dstIn: String) {
        val dst = if (e.usedAsValue) dstIn else ""
        val eb = e.elseBranch
        if (eb == null) {
            val t = out.newBlock("then")
            val end = out.newBlock("endif")
            lowerCond(e.cond, t, end)
            out.switchTo(t)
            lowerer.gen(e.thenBranch, "")
            out.emitJmp(end)
            out.switchTo(end)
            return
        }
        val t = out.newBlock("then")
        val f = out.newBlock("else")
        val end = out.newBlock("endif")
        lowerCond(e.cond, t, f)
        out.switchTo(t)
        lowerer.gen(e.thenBranch, dst)
        out.emitJmp(end)
        out.switchTo(f)
        lowerer.gen(eb, dst)
        out.emitJmp(end)
        out.switchTo(end)
    }

    // Kinds whose values a `switch` scrutinee may have (docs/internals/ir.md): i32/u32,
    // char and the narrower integers (widened into those 32-bit forms), and an
    // enum, which switches on its ordinal.
    private fun isSwitchScalar(t: SemType): Boolean = when (t.kind) {
        SemTypeKind.Int, SemTypeKind.Char, SemTypeKind.Byte, SemTypeKind.UByte,
        SemTypeKind.Short, SemTypeKind.UShort, SemTypeKind.UInt -> true
        SemTypeKind.Class -> !t.nullable && (t as ClassType).cls.isEnum
        else -> false
    }

    // The i32 key of a constant `when` condition on a subject of type
    // `subType`, or null if the condition is not one `switch` can take.
    private fun switchKeyOf(e: Expr, subType: SemType): SwitchKey? {
        if (subType.isKind(SemTypeKind.Class)) {
            if (e is MemberExpr) {
                val g = e.enumRef
                if (g != null && !g.isEntries()) return SwitchKey(g.ordinal)
            }
            return null
        }
        val raw = when (e) {
            is IntLitExpr -> e.signedValue()
            is CharLitExpr -> e.value.toLong()
            else -> return null
        }
        return SwitchKey(switchKey(raw, subType.kind))
    }

    // `v` narrowed to the 32 bits the IR holds for a value of kind `k`: narrow
    // integers are sign- or zero-extended, as their registers are.
    private fun switchKey(v: Long, k: SemTypeKind): Int = when (k) {
        SemTypeKind.Byte -> (v.toInt() shl 24) shr 24
        SemTypeKind.UByte -> v.toInt() and 0xFF
        SemTypeKind.Short -> (v.toInt() shl 16) shr 16
        SemTypeKind.UShort -> v.toInt() and 0xFFFF
        else -> v.toInt()
    }

    // The switch keys of each branch (none for `else`) when `e` can lower to a
    // single `switch`, or null to use the compare chain. Fewer than three keys
    // stays a chain: a `switch` would not be shorter.
    private fun switchPlan(e: WhenExpr, subType: SemType?): ArrayList<ArrayList<Int>>? {
        if (subType == null || subType.nullable || !isSwitchScalar(subType)) return null
        val plan = ArrayList<ArrayList<Int>>()
        val seen = HashSet<Int>()
        var total = 0
        for (br in e.branches) {
            val keys = ArrayList<Int>()
            if (!br.isElse) {
                for (c in br.conds) {
                    if (c.kind != WhenCondKind.Value) return null
                    val k = switchKeyOf(c.expr!!, subType) ?: return null
                    // A repeated key keeps the chain's first-match order.
                    if (!seen.add(k.value)) return null
                    keys.add(k.value)
                }
                total = total + keys.size()
            }
            plan.add(keys)
        }
        if (total < 3) return null
        return plan
    }

    // `e` as one `switch` terminator. The unmatched path of an exhaustive
    // `when` without `else` cannot be taken (Sema proved it), so it traps.
    private fun genWhenSwitch(
        e: WhenExpr,
        dst: String,
        subRegIn: String,
        subType: SemType,
        plan: ArrayList<ArrayList<Int>>
    ) {
        var subReg = subRegIn
        if (subType.isKind(SemTypeKind.Class)) {
            val ord = out.temp(IrPrim.I32)
            lowerer.places.emitFieldLoad(ord, subReg, (subType as ClassType).cls.propsByName["ordinal"]!!)
            subReg = ord
        }
        val end = out.newBlock("endwhen")
        var elseIdx = -1
        val bodies = ArrayList<IrBlock>()
        for (i in 0 until e.branches.size()) {
            if (e.branches[i].isElse) elseIdx = i
            bodies.add(out.newBlock("wbody"))
        }
        val defBb = if (elseIdx >= 0) bodies[elseIdx] else out.newBlock("wdefault")
        val cases = ArrayList<IrSwitchCase>()
        for (i in 0 until plan.size()) {
            if (i == elseIdx) continue
            for (key in plan[i]) cases.add(IrSwitchCase(key, bodies[i].label))
        }
        out.emitTerm(IrSwitch(subReg, defBb.label, cases))
        for (i in 0 until e.branches.size()) {
            out.at(bodies[i])
            lowerer.gen(e.branches[i].body, dst)
            out.emitJmp(end)
        }
        if (elseIdx < 0) {
            out.at(defBb)
            if (!dst.isEmpty()) out.emitTrap("unreachable: 'when' matched no branch")
            else out.emitJmp(end)
        }
        out.at(end)
    }

    internal fun genWhen(e: WhenExpr, dstIn: String) {
        val dst = if (e.usedAsValue) dstIn else ""
        var subReg = ""
        var subType: SemType? = null
        val sv = e.subjectVar
        val se = e.subject
        if (sv != null) {
            subReg = lowerer.varReg(sv.sym!!)
            lowerer.gen(sv.init, subReg)
            subType = sv.sym!!.type
        } else if (se != null) {
            subType = se.type
            subReg = lowerer.lower(se)
            if (out.isVar(subReg)) {
                val copy = out.temp(subType)
                out.eMov(copy, subReg)
                subReg = copy
            }
        }
        val plan = switchPlan(e, subType)
        if (plan != null) {
            genWhenSwitch(e, dst, subReg, subType!!, plan)
            return
        }
        var testReg = subReg  // what `is` conditions test
        val box = e.testBox
        if (box != null) {  // the box the subject was unboxed from, not a fresh one
            testReg = out.temp(box.type)
            lowerer.genLocalRead(box, box.type, testReg)
        }
        val end = out.newBlock("endwhen")
        var hasElse = false
        for (i in 0 until e.branches.size()) {
            val br = e.branches[i]
            if (br.isElse) {
                hasElse = true
                lowerer.gen(br.body, dst)
                out.emitJmp(end)
                break
            }
            val bodyBb = out.newBlock("wbody")
            val nextBb = out.newBlock("wnext")
            for (ci in 0 until br.conds.size()) {
                val c = br.conds[ci]
                val lastCond = ci + 1 == br.conds.size()
                val failBb = if (lastCond) nextBb else out.newBlock("wcond")
                if (c.kind == WhenCondKind.Is || c.kind == WhenCondKind.NotIs) {
                    val mark = out.mark()
                    val cmp = out.temp(IrPrim.Bool)
                    lowerer.exprs.emitIsType(cmp, testReg, c.resolvedType!!, c.kind == WhenCondKind.NotIs)
                    out.release(mark)
                    out.emitBr(cmp, bodyBb, failBb)
                } else if (c.kind == WhenCondKind.In || c.kind == WhenCondKind.NotIn) {
                    val contains = c.opCall
                    var yes = bodyBb
                    var no = failBb
                    if (c.kind == WhenCondKind.NotIn) {
                        yes = failBb
                        no = bodyBb
                    }
                    if (contains != null) {
                        c.opArg!!.reg = subReg
                        val mark = out.mark()
                        val found = lowerer.lower(contains)
                        out.release(mark)
                        out.emitBr(found, yes, no)
                    } else {
                        genIn(subReg, c.expr as RangeExpr, yes, no)
                    }
                } else if (subType != null) {
                    val ce = c.expr!!
                    val mark = out.mark()
                    val cmp = out.temp(IrPrim.Bool)
                    lowerer.exprs.genEqualTo(subReg, subType, ce, c.equality, false, cmp)
                    out.release(mark)
                    out.emitBr(cmp, bodyBb, failBb)
                } else {
                    lowerCond(c.expr!!, bodyBb, failBb)
                }
                if (!lastCond) out.switchTo(failBb)
            }
            out.switchTo(bodyBb)
            lowerer.gen(br.body, dst)
            out.emitJmp(end)
            out.switchTo(nextBb)
        }
        // An exhaustive `when` without `else`: Sema proved this path dead (a
        // `when` used as a value must be exhaustive), so trap instead of
        // inventing a value for dst.
        if (!hasElse && !dst.isEmpty()) out.emitTrap("unreachable: 'when' matched no branch")
        out.switchTo(end)
    }

    internal fun lowerCond(e: Expr, t: IrBlock, f: IrBlock) {
        if (e is BoolLitExpr) {
            out.emitJmp(if (e.value) t else f)
            return
        }
        if (e is UnaryExpr && e.op == UnaryOp.Not && e.opCall == null) {
            lowerCond(e.operand, f, t)
            return
        }
        if (e is BinaryExpr) {
            if (e.op == BinaryOp.AndAnd) {
                val mid = out.newBlock("and")
                lowerCond(e.lhs, mid, f)
                out.switchTo(mid)
                lowerCond(e.rhs, t, f)
                return
            }
            if (e.op == BinaryOp.OrOr) {
                val mid = out.newBlock("or")
                lowerCond(e.lhs, t, mid)
                out.switchTo(mid)
                lowerCond(e.rhs, t, f)
                return
            }
            if ((e.op == BinaryOp.In || e.op == BinaryOp.NotIn) && e.opCall == null) {
                val r = e.rhs as RangeExpr
                var x = lowerer.lower(e.lhs)
                if (r.mutates && out.isVar(x)) {
                    val tmp = out.temp(e.lhs.type)
                    out.eMov(tmp, x)
                    x = tmp
                }
                if (e.op == BinaryOp.In) genIn(x, r, t, f)
                else genIn(x, r, f, t)
                return
            }
        }
        if (e is ChainExpr && !e.type.isNothing()) {
            lowerChain(e, t, f)
            return
        }
        val mark = out.mark()
        val c = lowerer.lower(e)
        out.release(mark)
        out.emitBr(c, t, f)
    }

    // Compares pair by pair, leaving for `f` at the first that fails; the operands
    // after it are not evaluated.
    private fun lowerChain(e: ChainExpr, t: IrBlock, f: IrBlock) {
        val n = e.operands.size()
        val mark = out.mark()
        var a = keepOperand(e, lowerer.lower(e.operands[0]), 0, 1)
        for (i in 0 until n - 1) {
            val rhs = e.operands[i + 1]
            if (rhs.type.isNothing()) {
                lowerer.gen(rhs, "")
                break
            }
            val call = e.calls[i]
            val c = out.temp(IrPrim.Bool)
            if (i + 2 == n) {
                if (call == null) lowerer.exprs.emitBinop(arithOp(e.ops[i], e.operands[i].type.kind), c, a, rhs)
                else compareLink(call, e.ops[i], c, a, lowerer.lower(rhs))
                out.emitBr(c, t, f)
            } else {
                val b = keepOperand(e, lowerer.lower(rhs), i + 1, i + 2)
                if (call == null) out.eBinary(arithOp(e.ops[i], e.operands[i].type.kind), c, a, b)
                else compareLink(call, e.ops[i], c, a, b)
                val next = out.newBlock("chain")
                out.emitBr(c, next, f)
                out.switchTo(next)
                a = b
            }
        }
        out.release(mark)
    }

    // `dst = a.compareTo(b) <op> 0`; `call`'s receiver and argument are temps.
    private fun compareLink(call: MemberCallExpr, op: BinaryOp, dst: String, a: String, b: String) {
        (call.receiver as TempExpr).reg = a
        (call.args[0] as TempExpr).reg = b
        val order = lowerer.lower(call)
        out.eBinary(arithOp(op, SemTypeKind.Int), dst, order, out.constI32(0))
    }

    // Operand `i`, held in `r`: copied if `r` is a variable that an operand from
    // index `from` on may reassign before the last use.
    private fun keepOperand(e: ChainExpr, r: String, i: Int, from: Int): String {
        if (!out.isVar(r)) return r
        for (k in from until e.operands.size()) {
            if (e.operands[k].mutates) {
                val tmp = out.temp(e.operands[i].type)
                out.eMov(tmp, r)
                return tmp
            }
        }
        return r
    }

    private fun genIn(x: String, r: RangeExpr, t: IrBlock, f: IrBlock) {
        if (r.type.isNothing()) {
            val ops = ArrayList<Expr>()
            ops.add(r.start)
            ops.add(r.end)
            lowerer.genUntilNothing(ops)
            return
        }
        val b0 = r.start
        val b1 = r.end
        val imm0 = literalImm(b0)
        val imm1 = literalImm(b1)
        var r0 = ""
        var r1 = ""
        if (imm0 == null && imm1 == null) {
            val ops = ArrayList<Expr>()
            ops.add(b0)
            ops.add(b1)
            val rs = lowerer.lowerOperands(ops, null)
            r0 = rs[0]
            r1 = rs[1]
        } else {
            if (imm0 == null) r0 = lowerer.lower(b0)
            if (imm1 == null) r1 = lowerer.lower(b1)
        }
        val k = b0.type.kind
        val down = r.rangeKind == RangeKind.DownTo
        val loReg = if (down) r1 else r0
        val loImm = if (down) imm1 else imm0
        val hiReg = if (down) r0 else r1
        val hiImm = if (down) imm0 else imm1
        val hiOp = if (r.rangeKind == RangeKind.Until) BinaryOp.Lt else BinaryOp.Le

        val mid = out.newBlock("inrange")
        val c = out.temp(IrPrim.Bool)
        if (loImm != null) out.eBinaryImm(arithOp(BinaryOp.Ge, k), c, x, loImm)
        else out.eBinary(arithOp(BinaryOp.Ge, k), c, x, loReg)
        out.emitBr(c, mid, f)
        out.switchTo(mid)
        if (hiImm != null) out.eBinaryImm(arithOp(hiOp, k), c, x, hiImm)
        else out.eBinary(arithOp(hiOp, k), c, x, hiReg)
        out.emitBr(c, t, f)
    }

    internal fun lowerWhile(w: WhileStmt) {
        val cond = out.newBlock("while")
        val body = out.newBlock("body")
        val exit = out.newBlock("endwhile")
        out.switchTo(cond)
        lowerCond(w.cond, body, exit)
        out.switchTo(body)
        loops.add((exit, cond))
        lowerer.gen(w.body, "")
        loops.pop()
        out.emitJmp(cond)
        out.switchTo(exit)
    }

    internal fun lowerDoWhile(w: DoWhileStmt) {
        val body = out.newBlock("do")
        val cond = out.newBlock("dowhile")
        val exit = out.newBlock("enddo")
        out.switchTo(body)
        loops.add((exit, cond))
        lowerer.gen(w.body, "")
        loops.pop()
        out.switchTo(cond)
        lowerCond(w.cond, body, exit)
        out.switchTo(exit)
    }

    private fun emitMod(x: String, c: String, k: SemTypeKind): String {
        val r = out.temp(opType(k))
        val neg = out.temp(IrPrim.Bool)
        out.eBinary(arithOp(BinaryOp.Rem, k), r, x, c)
        out.eBinaryImm(arithOp(BinaryOp.Lt, k), neg, r, IrIntImm(0L))
        val fix = out.newBlock("modfix")
        val done = out.newBlock("moddone")
        out.emitBr(neg, fix, done)
        out.switchTo(fix)
        out.eBinary(arithOp(BinaryOp.Add, k), r, r, c)
        out.switchTo(done)
        return r
    }

    internal fun lowerFor(f: ForStmt) {
        if (!f.sym!!.type.hasValue()) {
            val iter = f.iterable
            if (iter is RangeExpr) {
                val ops = ArrayList<Expr>()
                ops.add(iter.start)
                ops.add(iter.end)
                val st = iter.step
                if (st != null) ops.add(st)
                lowerer.genUntilNothing(ops)
                return
            }
            if (iter is MemberExpr && iter.builtin == Builtin.ArrayIndices) {
                lowerer.gen(iter.receiver, "")
                return
            }
            lowerer.gen(iter, "")
            return
        }
        if (f.iterable is RangeExpr) {
            lowerForRange(f)
            return
        }
        if (f.iterSizeFn != null) {
            lowerForList(f)
            return
        }
        lowerForArray(f)
    }

    private fun lowerForList(f: ForStmt) {
        val col = out.temp(f.iterable.type)
        lowerer.gen(f.iterable, col)
        val len = out.temp(IrPrim.I32)
        val szRegs = ArrayList<String>()
        szRegs.add(col)
        lowerer.calls.emitMethodCall(f.iterOwner, f.iterSizeFn!!, len, szRegs)
        val i = out.temp(IrPrim.I32)
        val x = lowerer.varReg(f.sym!!)
        out.emit(IrConst(i, irOp(Opcode.ConstI32), IrIntImm(0L)))
        val test = out.newBlock("for")
        val body = out.newBlock("forbody")
        val cont = out.newBlock("forcont")
        val exit = out.newBlock("endfor")
        out.switchTo(test)
        val c = out.temp(IrPrim.Bool)
        out.eBinary(irOp(Opcode.Lt, TypeKind.I32), c, i, len)
        out.emitBr(c, body, exit)
        out.switchTo(body)
        val gRegs = ArrayList<String>()
        gRegs.add(col)
        gRegs.add(i)
        lowerer.calls.emitMethodCall(f.iterOwner, f.iterGetFn!!, x, gRegs)
        loops.add((exit, cont))
        lowerer.gen(f.body, "")
        loops.pop()
        out.switchTo(cont)
        out.eBinaryImm(irOp(Opcode.Add, TypeKind.I32), i, i, IrIntImm(1L))
        out.emitJmp(test)
        out.switchTo(exit)
    }

    private fun lowerForArray(f: ForStmt) {
        val iter = f.iterable
        val indices = iter is MemberExpr && iter.builtin == Builtin.ArrayIndices
        val arrExpr = if (iter is MemberExpr && indices) iter.receiver else iter
        val owner = lowerer.inlineOwner(arrExpr, true)
        val inl = owner != null
        val arr = if (owner != null) owner else out.temp(arrExpr.type)
        if (!inl) lowerer.gen(arrExpr, arr)
        val len = out.temp(IrPrim.I32)
        out.eUnary(if (inl) irOp(Opcode.FieldArrayLen) else irOp(Opcode.ArrayLen), len, arr)
        val i = if (indices) lowerer.varReg(f.sym!!) else out.temp(IrPrim.I32)
        val x = if (indices) "" else lowerer.varReg(f.sym!!)
        out.emit(IrConst(i, irOp(Opcode.ConstI32), IrIntImm(0L)))
        val test = out.newBlock("for")
        val body = out.newBlock("forbody")
        val cont = out.newBlock("forcont")
        val exit = out.newBlock("endfor")
        out.switchTo(test)
        val c = out.temp(IrPrim.Bool)
        out.eBinary(irOp(Opcode.Lt, TypeKind.I32), c, i, len)
        out.emitBr(c, body, exit)
        out.switchTo(body)
        if (!indices) {
            if (inl) out.emitFieldArrayLoad(x, arr, i, null, f.sym!!.type)
            else out.emitArrayLoad(x, arr, i, null, f.sym!!.type)
        }
        loops.add((exit, cont))
        lowerer.gen(f.body, "")
        loops.pop()
        out.switchTo(cont)
        out.eBinaryImm(irOp(Opcode.Add, TypeKind.I32), i, i, IrIntImm(1L))
        out.emitJmp(test)
        out.switchTo(exit)
    }

    private fun lowerForRange(f: ForStmt) {
        val r = f.iterable as RangeExpr
        val k = r.start.type.kind
        val irT = opType(k)
        val down = r.rangeKind == RangeKind.DownTo

        val i = lowerer.varReg(f.sym!!)
        lowerer.gen(r.start, i)
        val last = out.temp(irT)
        lowerer.gen(r.end, last)
        var step = ""
        val stepExpr = r.step
        if (stepExpr != null) {
            step = out.temp(irT)
            lowerer.gen(stepExpr, step)
            val ok = out.newBlock("stepok")
            val bad = out.newBlock("badstep")
            val c = out.temp(IrPrim.Bool)
            out.eBinaryImm(arithOp(BinaryOp.Gt, k), c, step, IrIntImm(0L))
            out.emitBr(c, ok, bad)
            out.switchTo(bad)
            val z = out.temp(irT)
            out.eBinaryImm(arithOp(BinaryOp.Div, k), z, step, IrIntImm(0L))
            out.switchTo(ok)
        }

        val body = out.newBlock("for")
        val cont = out.newBlock("forcont")
        val exit = out.newBlock("endfor")
        val needsPre = r.rangeKind == RangeKind.Until || stepExpr != null
        val pre = if (needsPre) out.newBlock("forinit") else body
        val c = out.temp(IrPrim.Bool)
        val testOp = if (down) BinaryOp.Ge else if (r.rangeKind == RangeKind.Until) BinaryOp.Lt else BinaryOp.Le
        out.eBinary(arithOp(testOp, k), c, i, last)
        out.emitBr(c, pre, exit)
        if (needsPre) out.switchTo(pre)
        if (r.rangeKind == RangeKind.Until) out.eBinaryImm(arithOp(BinaryOp.Sub, k), last, last, IrIntImm(1L))
        if (stepExpr != null) {
            val a = emitMod(if (down) i else last, step, k)
            val b = emitMod(if (down) last else i, step, k)
            val d = out.temp(irT)
            out.eBinary(arithOp(BinaryOp.Sub, k), d, a, b)
            // (a - b) mod step. Unsigned a - b wraps when a < b, so it is
            // corrected from the operands instead of from its sign.
            var m = d
            if (k == SemTypeKind.UInt || k == SemTypeKind.ULong) {
                val less = out.temp(IrPrim.Bool)
                out.eBinary(arithOp(BinaryOp.Lt, k), less, a, b)
                val wrapped = out.newBlock("modwrap")
                val done = out.newBlock("modwrapped")
                out.emitBr(less, wrapped, done)
                out.switchTo(wrapped)
                out.eBinary(arithOp(BinaryOp.Add, k), d, d, step)
                out.switchTo(done)
            } else {
                m = emitMod(d, step, k)
            }
            out.eBinary(arithOp(if (down) BinaryOp.Add else BinaryOp.Sub, k), last, last, m)
        }
        out.switchTo(body)
        loops.add((exit, cont))
        lowerer.gen(f.body, "")
        loops.pop()
        out.switchTo(cont)
        out.eBinary(arithOp(BinaryOp.Eq, k), c, i, last)
        val inc = out.newBlock("forinc")
        out.emitBr(c, exit, inc)
        out.switchTo(inc)
        val stepOp = arithOp(if (down) BinaryOp.Sub else BinaryOp.Add, k)
        if (k == SemTypeKind.Char) {
            val wide = out.temp(IrPrim.I32)
            if (!step.isEmpty()) out.eBinary(stepOp, wide, i, step)
            else out.eBinaryImm(stepOp, wide, i, IrIntImm(1L))
            out.eUnary(irOp(Opcode.I32ToChar), i, wide)
        } else if (!step.isEmpty()) {
            out.eBinary(stepOp, i, i, step)
        } else {
            out.eBinaryImm(stepOp, i, i, IrIntImm(1L))
        }
        out.emitJmp(body)
        out.switchTo(exit)
    }
}
