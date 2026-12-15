// Function-level IR verification: header/params/captures/extern checks,
// registers, CFG/block labels/terminators, definite assignment dataflow,
// and readonly-field initialization rules.

fun isTerminatorOp(op: Opcode): Boolean {
    if (isTryCall(op)) return true
    val shape = irOpLookup(op, TypeKind.Void)
    // Terminators are unparameterized, so mod = 0 always succeeds for them.
    if (shape == null) return false
    val s = shape.shape
    return when (s) {
        Shape.Jmp, Shape.Br, Shape.Switch, Shape.Ret, Shape.Trap -> true
        else -> false
    }
}

private fun isValidUtf8String(s: String): Boolean {
    var i = 0
    val n = s.length
    while (i < n) {
        val b0 = s.byteAt(i).toInt()
        if (b0 <= 0x7F) {
            i++
        } else if (b0 in 0xC2..0xDF) {
            if (i + 1 >= n) return false
            val b1 = s.byteAt(i + 1).toInt()
            if ((b1 and 0xC0) != 0x80) return false
            i += 2
        } else if (b0 in 0xE0..0xEF) {
            if (i + 2 >= n) return false
            val b1 = s.byteAt(i + 1).toInt()
            val b2 = s.byteAt(i + 2).toInt()
            if ((b1 and 0xC0) != 0x80 || (b2 and 0xC0) != 0x80) return false
            if (b0 == 0xE0 && b1 < 0xA0) return false
            if (b0 == 0xED && b1 >= 0xA0) return false
            i += 3
        } else if (b0 in 0xF0..0xF4) {
            if (i + 3 >= n) return false
            val b1 = s.byteAt(i + 1).toInt()
            val b2 = s.byteAt(i + 2).toInt()
            val b3 = s.byteAt(i + 3).toInt()
            if ((b1 and 0xC0) != 0x80 || (b2 and 0xC0) != 0x80 || (b3 and 0xC0) != 0x80) return false
            if (b0 == 0xF0 && b1 < 0x90) return false
            if (b0 == 0xF4 && b1 > 0x8F) return false
            i += 4
        } else {
            return false
        }
    }
    return true
}

fun verifyFunction(vc: VerifyContext, fnIdx: Int) {
    val fn = vc.img.functions[fnIdx]
    val errorsBefore = vc.errors.size()
    vc.fn = fn
    vc.fnIndex = fnIdx
    vc.block = null
    vc.instr = null
    vc.ctx = fn.typeParams

    if (fn.numParams > fn.regs.size()) vc.error("num_params exceeds number of registers")
    if (fn.regs.size() > kVerifyMaxRegs) vc.error("too many registers")
    checkTypeParams(vc, fn.typeParams, "function")
    checkReceiverParams(vc, fn)
    checkTypeWf(vc, fn.ret, "return value")
    if (verifyIsByref(fn.ret)) vc.error("a function cannot return a byref")

    for (i in 0 until fn.captures.size()) {
        val ct = fn.captures[i]
        if (!verifyIsRegisterType(ct) || verifyIsByref(ct)) {
            vc.error("capture $i has type ${ct.render()}")
        }
        checkTypeWf(vc, ct, "capture $i")
    }
    if (!fn.captures.isEmpty() && (fn.numParams == 0 || fn.regs.isEmpty() || !verifyIsUntypedRef(fn.regs[0].type))) {
        vc.error("capturing function must take '%env: ref' as its first parameter")
    }

    val regNames = HashSet<String>()
    for (r in fn.regs) {
        if (!verifyIsRegisterType(r.type)) vc.error("register %${r.name} has type ${r.type.render()}")
        checkTypeWf(vc, r.type, "register %${r.name}")
        if (!regNames.add(r.name)) vc.error("duplicate register %${r.name}")
    }

    if (fn.isExtern) {
        if (fn.fallible) vc.error("extern function cannot be fallible")
        var hasWide = verifyIsWide(fn.ret)
        if (!hasWide) {
            for (r in fn.regs) {
                if (verifyIsWide(r.type)) {
                    hasWide = true
                    break
                }
            }
        }
        if (hasWide) vc.error("extern function cannot take or return structs or byrefs")
        if (!fn.typeParams.isEmpty()) vc.error("extern function cannot be generic")
        if (!fn.captures.isEmpty()) vc.error("extern function cannot have captures")
        if (fn.regs.size() != fn.numParams) vc.error("extern function cannot declare local registers")
        if (!fn.blocks.isEmpty() || !fn.calls.isEmpty() || !fn.members.isEmpty() || !fn.globals.isEmpty() ||
            !fn.typeOps.isEmpty() || !fn.strings.isEmpty() || !fn.switches.isEmpty() || !fn.handlers.isEmpty()) {
            vc.error("extern function cannot have a body")
        }
        vc.fn = null
        vc.fnIndex = -1
        vc.ctx = null
        return
    }

    for (s in fn.strings) {
        if (!isValidUtf8String(s)) vc.error("string literal is not valid UTF-8")
    }
    if (fn.blocks.isEmpty()) vc.error("function has no blocks")
    val labels = HashSet<String>()
    for (b in fn.blocks) {
        if (!labels.add(b.label)) vc.error("duplicate block label '${b.label}'")
    }

    for (b in fn.blocks) {
        vc.block = b
        vc.instr = null
        if (b.instrs.isEmpty()) {
            vc.error("empty block (must end in a terminator)")
            continue
        }
        for (i in 0 until b.instrs.size()) {
            val ins = b.instrs[i]
            vc.instr = ins
            val last = i + 1 == b.instrs.size()
            val term = isTerminatorOp(ins.op)
            if (term && !last) vc.error("terminator in the middle of a block")
            if (!term && last) vc.error("block does not end in a terminator (jmp/br/switch/ret/trap)")
            verifyInstr(vc, ins)
        }
    }

    vc.block = null
    vc.instr = null
    checkHandlers(vc, fn)

    if (vc.errors.size() == errorsBefore) checkDefiniteAssignment(vc, fn)
    if (vc.errors.size() == errorsBefore) checkDefaults(vc, fn)
    vc.fn = null
    vc.fnIndex = -1
    vc.block = null
    vc.instr = null
    vc.ctx = null
}

// Each exception handler names a block range, a handler block other than the entry, a class that is neither
// generic nor an interface, and a register that can hold an instance of it.
private fun checkHandlers(vc: VerifyContext, fn: ImgFunction) {
    val nblocks = fn.blocks.size()
    for (i in 0 until fn.handlers.size()) {
        val h = fn.handlers[i]
        if (h.startBlock < 0 || h.startBlock >= h.endBlock || h.endBlock > nblocks) {
            vc.error("handler $i: invalid block range [${h.startBlock}, ${h.endBlock}) of $nblocks blocks")
        }
        if (h.handlerBlock < 0 || h.handlerBlock >= nblocks) {
            vc.error("handler $i: handler block ${h.handlerBlock} out of range")
        } else if (h.handlerBlock == 0) {
            vc.error("handler $i: the entry block cannot be a handler block")
        }
        val cIdx = vc.findClass(h.catchClass)
        if (cIdx < 0) {
            vc.error("handler $i: catch of unknown class '${h.catchClass}'")
            continue
        }
        val c = vc.img.classes[cIdx]
        if (c.isInterface) vc.error("handler $i: cannot catch the interface '${h.catchClass}'")
        if (!c.typeParams.isEmpty()) vc.error("handler $i: cannot catch the generic class '${h.catchClass}'")
        if (c.isInterface || !c.typeParams.isEmpty()) continue
        if (h.exReg !in 0..<fn.regs.size()) {
            vc.error("handler $i: exception register out of range")
        } else {
            val caught = verifyClassSelfType(c)
            val t = fn.regs[h.exReg].type
            if (!verifyIsUntypedRef(t) && !verifyIsSubtype(vc, caught, t)) {
                vc.error("handler $i: register %${fn.regs[h.exReg].name} has type ${t.render()}, " +
                    "which cannot hold a ${caught.render()}")
            }
        }
    }
}

private fun checkReceiverParams(vc: VerifyContext, fn: ImgFunction) {
    if (fn.numThisTparams == 0) return
    if (fn.numThisTparams > fn.typeParams.size()) {
        vc.error("more 'this' type parameters than type parameters")
        return
    }
    var cIdx = -1
    if (fn.numParams > 0 && !fn.regs.isEmpty() && verifyIsClass(fn.regs[0].type)) {
        cIdx = vc.findClass(verifyClassName(fn.regs[0].type))
    }
    var ok = cIdx >= 0 && vc.img.classes[cIdx].typeParams.size() == fn.numThisTparams
    if (ok) {
        val c = vc.img.classes[cIdx]
        var i = 0
        while (ok && i < fn.numThisTparams) {
            ok = verifyTypeParamsEqual(c.typeParams[i], fn.typeParams[i])
            i++
        }
        if (ok) {
            ok = verifyTypeEquals(verifyNonNull(fn.regs[0].type), verifyClassSelfType(c))
        }
    }
    if (!ok) {
        val got = if (fn.numParams > 0 && !fn.regs.isEmpty()) fn.regs[0].type.render() else "no parameters"
        vc.error("'this' type parameters need a first parameter of type ref<C<...>> whose class C declares exactly these type parameters (got $got)")
    }
}

private fun collectReads(fn: ImgFunction, ins: ImgInstr, out: ArrayList<Int>) {
    out.clear()
    val s = ins.info.shape
    when (s) {
        Shape.Mov, Shape.Unary, Shape.Br, Shape.Switch, Shape.FieldLoad, Shape.GlobalStore, Shape.TypeOp, Shape.Effect, Shape.ClosureCap -> {
            out.add(ins.a)
        }
        Shape.Ret -> {
            if (ins.a != kImgNoReg) out.add(ins.a)
        }
        Shape.Binary -> {
            out.add(ins.a)
            if (!ins.immB) out.add(ins.b)
        }
        Shape.Store -> {
            out.add(ins.a)
            if (!ins.immB) out.add(ins.b)
            out.add(ins.c)
        }
        Shape.FieldStore, Shape.RefStore -> {
            out.add(ins.a)
            out.add(ins.c)
        }
        Shape.Call, Shape.ClosureNew -> {
            for (r in fn.calls[ins.imm].args) out.add(r)
        }
        Shape.ClosureCall -> {
            out.add(ins.a)
            for (r in fn.calls[ins.imm].args) out.add(r)
        }
        Shape.Const, Shape.Jmp, Shape.Trap, Shape.ConstStr, Shape.New, Shape.GlobalLoad -> {}
    }
}

private fun collectSuccessors(fn: ImgFunction, b: ImgBlock, out: ArrayList<Int>) {
    out.clear()
    val t = b.instrs[b.instrs.size() - 1]
    if (isTryCall(t.op)) {
        if (t.imm in 0..<fn.calls.size()) {
            val ci = fn.calls[t.imm]
            out.add(ci.okBlock)
            out.add(ci.errBlock)
        }
        return
    }
    val s = t.info.shape
    when (s) {
        Shape.Jmp -> {
            out.add(t.b)
        }
        Shape.Br -> {
            out.add(t.b)
            out.add(t.c)
        }
        Shape.Switch -> {
            if (t.imm in 0..<fn.switches.size()) {
                val sw = fn.switches[t.imm]
                out.add(sw.defaultBlock)
                for (c in sw.cases) out.add(c.target)
            }
        }
        Shape.Const, Shape.Mov, Shape.Unary, Shape.Binary, Shape.Store, Shape.Call, Shape.Ret, Shape.Trap, Shape.ConstStr, Shape.New, Shape.FieldLoad, Shape.FieldStore, Shape.GlobalLoad, Shape.GlobalStore, Shape.TypeOp, Shape.Effect, Shape.ClosureNew, Shape.ClosureCap, Shape.ClosureCall, Shape.RefStore -> {}
    }
}

// The register a block's terminator writes on its `succ`th edge: a fallible
// call's result on the `ok` edge and its error on the error edge.
private fun edgeDef(fn: ImgFunction, b: ImgBlock, succ: Int): Int {
    val t = b.instrs[b.instrs.size() - 1]
    if (!isTryCall(t.op)) return kImgNoReg
    if (succ == 0) return t.dst
    return fn.calls[t.imm].errReg ?: kImgNoReg
}

private fun needsDefiniteAssignment(t: IrType): Boolean =
    ((verifyIsRef(t) || verifyIsParam(t)) && !verifyIsNullable(t)) || verifyIsByref(t)

private fun bitSet(bits: ArrayList<ULong>, r: Int) {
    val w = r / 64
    val bit = 1uL shl (r % 64)
    bits[w] = bits[w] or bit
}

private fun bitTest(bits: ArrayList<ULong>, r: Int): Boolean {
    val w = r / 64
    val bit = 1uL shl (r % 64)
    return (bits[w] and bit) != 0uL
}

// Narrows the registers assigned on entry of block `s` to those in `from`, plus `def`, and queues it on change.
private fun assignmentFlow(
    s: Int, from: ArrayList<ULong>, def: Int, nregs: Int, inBits: ArrayList<ArrayList<ULong>>,
    reached: ArrayList<Boolean>, queued: ArrayList<Boolean>, work: ArrayList<Int>
) {
    var changed = !reached[s]
    reached[s] = true
    val targetBits = inBits[s]
    for (w in 0 until from.size()) {
        var bits = from[w]
        if (def in 0..<nregs && def / 64 == w) bits = bits or (1uL shl (def % 64))
        val v = targetBits[w] and bits
        if (v != targetBits[w]) changed = true
        targetBits[w] = v
    }
    if (changed && !queued[s]) {
        queued[s] = true
        work.add(s)
    }
}

private fun checkDefiniteAssignment(vc: VerifyContext, fn: ImgFunction) {
    val nregs = fn.regs.size()
    val nwords = (nregs + 63) / 64
    val nblocks = fn.blocks.size()
    if (nblocks == 0) return

    val allOnes = 0uL.inv()
    val inBits = ArrayList<ArrayList<ULong>>()
    val reached = ArrayList<Boolean>()
    val queued = ArrayList<Boolean>()
    for (bi in 0 until nblocks) {
        val wordList = ArrayList<ULong>()
        for (w in 0 until nwords) wordList.add(allOnes)
        inBits.add(wordList)
        reached.add(false)
        queued.add(false)
    }

    val entryBits = ArrayList<ULong>()
    for (w in 0 until nwords) entryBits.add(0uL)
    for (r in 0 until fn.numParams) bitSet(entryBits, r)
    inBits[0] = entryBits
    reached[0] = true

    val work = ArrayList<Int>()
    work.add(0)
    queued[0] = true
    val succ = ArrayList<Int>()

    while (!work.isEmpty()) {
        val b = work[work.size() - 1]
        work.removeAt(work.size() - 1)
        queued[b] = false

        val cur = ArrayList<ULong>()
        for (w in 0 until nwords) cur.add(inBits[b][w])
        for (ins in fn.blocks[b].instrs) {
            // A fallible call writes its result on the `ok` edge only.
            if (!isTryCall(ins.op) && ins.dst != kImgNoReg && ins.dst < nregs) bitSet(cur, ins.dst)
        }
        collectSuccessors(fn, fn.blocks[b], succ)
        for (si in 0 until succ.size()) assignmentFlow(succ[si], cur, edgeDef(fn, fn.blocks[b], si), nregs, inBits, reached, queued, work)
        // Exceptional edges: a covered block may be left from its first instruction on, so a handler sees
        // what was assigned on entry of the block, plus the exception.
        for (h in fn.handlers) {
            if (b >= h.startBlock && b < h.endBlock) assignmentFlow(h.handlerBlock, inBits[b], h.exReg, nregs, inBits, reached, queued, work)
        }
    }

    val reads = ArrayList<Int>()
    for (bi in 0 until nblocks) {
        if (!reached[bi]) continue
        vc.block = fn.blocks[bi]
        val cur = ArrayList<ULong>()
        for (w in 0 until nwords) cur.add(inBits[bi][w])
        for (ins in fn.blocks[bi].instrs) {
            vc.instr = ins
            collectReads(fn, ins, reads)
            for (r in reads) {
                if (r in 0..<nregs && !bitTest(cur, r) && needsDefiniteAssignment(fn.regs[r].type)) {
                    vc.error("register %${fn.regs[r].name} may be read before it is written")
                    bitSet(cur, r)
                }
            }
            if (ins.dst != kImgNoReg && ins.dst < nregs) bitSet(cur, ins.dst)
        }
    }
    vc.block = null
    vc.instr = null
}

// `default` puts null in a register whose type says it is never null. Such a
// register may only clear storage, where every load checks what it reads.
private fun checkDefaults(vc: VerifyContext, fn: ImgFunction) {
    val cleared = HashSet<Int>()
    for (b in fn.blocks) {
        for (ins in b.instrs) {
            val r = ins.dst
            if (ins.op != Opcode.Default || r !in 0..<fn.regs.size()) continue
            val t = fn.regs[r].type
            if ((verifyIsRef(t) || verifyIsParam(t)) && !verifyIsNullable(t)) cleared.add(r)
        }
    }
    if (cleared.isEmpty()) return
    val reads = ArrayList<Int>()
    for (b in fn.blocks) {
        vc.block = b
        for (ins in b.instrs) {
            vc.instr = ins
            collectReads(fn, ins, reads)
            val s = ins.info.shape
            // The stored value is the last read of both store shapes.
            val stored = ins.op == Opcode.FieldStore || ins.op == Opcode.ArrayStore
            val n = if (stored) reads.size() - 1 else reads.size()
            for (i in 0 until n) {
                val r = reads[i]
                if (cleared.contains(r)) {
                    vc.error("register %${fn.regs[r].name} of non-null type holds 'default': " +
                        "it may only be stored to a field or array element")
                }
            }
        }
    }
    vc.block = null
    vc.instr = null
}

// --- Readonly fields ---

private fun classOfMember(vc: VerifyContext, fn: ImgFunction, suffix: String): Int {
    if (!fn.name.endsWith(suffix)) return -1
    val cname = fn.name.substring(0, fn.name.length - suffix.length)
    return vc.findClass(cname)
}

private fun hasReadonlyFields(vc: VerifyContext, startCi: Int): Boolean {
    var ci = startCi
    var steps = 0
    val n = vc.img.classes.size()
    while (ci in 0..<n && steps < n) {
        val c = vc.img.classes[ci]
        for (f in c.fields) {
            if (f.readonly) return true
        }
        ci = vc.classInfos[ci].parentIndex
        steps++
    }
    return false
}

fun restrictedInitBody(vc: VerifyContext, fn: ImgFunction): Int {
    val ci = classOfMember(vc, fn, "::__init_body")
    if (ci < 0) return -1
    return if (hasReadonlyFields(vc, ci)) ci else -1
}

private fun isErrorTarget(fn: ImgFunction, ins: ImgInstr, r: Int): Boolean =
    isTryCall(ins.op) && ins.imm in 0..<fn.calls.size() && fn.calls[ins.imm].errReg == r

private fun isExceptionTarget(fn: ImgFunction, r: Int): Boolean {
    for (h in fn.handlers) if (h.exReg == r) return true
    return false
}

private fun writesRegister(fn: ImgFunction, r: Int): Boolean {
    if (isExceptionTarget(fn, r)) return true
    for (b in fn.blocks) {
        for (ins in b.instrs) {
            if (ins.dst == r || isErrorTarget(fn, ins, r)) return true
        }
    }
    return false
}

private fun holdsNewObject(fn: ImgFunction, r: Int, cName: String): Boolean {
    if (r < fn.numParams || isExceptionTarget(fn, r)) return false
    for (b in fn.blocks) {
        for (ins in b.instrs) {
            if (isErrorTarget(fn, ins, r)) return false
            if (ins.dst != r) continue
            if (ins.op == Opcode.NewInline) {  // the class is the register's type
                if (verifyClassName(fn.regs[r].type) != cName) return false
                continue
            }
            if (ins.op != Opcode.New || ins.imm !in 0..<fn.members.size() ||
                fn.members[ins.imm].cls != cName) {
                return false
            }
        }
    }
    return true
}

private fun holdsReceiver(fn: ImgFunction, r: Int): Boolean =
    r == 0 && fn.numParams > 0 && !writesRegister(fn, 0)

fun checkReadonlyStore(vc: VerifyContext, ins: ImgInstr, cIdx: Int, f: ImgField) {
    val fn = vc.fn!!
    val c = vc.img.classes[cIdx]
    if (classOfMember(vc, fn, "::init") == cIdx && holdsNewObject(fn, ins.a, c.name)) return
    if (classOfMember(vc, fn, "::__init_body") == cIdx && holdsReceiver(fn, ins.a)) return
    vc.error("field ${c.name}.${f.name} is readonly: only ${c.name}::init may store to it, on the object it allocates, and ${c.name}::__init_body, on its first parameter")
}

fun checkInitBodyCall(vc: VerifyContext, ci: ImgCall, callee: ImgFunction) {
    val pIdx = restrictedInitBody(vc, callee)
    if (pIdx < 0 || ci.args.isEmpty()) return
    val fn = vc.fn!!
    val p = vc.img.classes[pIdx]
    val kIdx = classOfMember(vc, fn, "::init")
    if (kIdx >= 0) {
        val kExtendsP = kIdx == pIdx || vc.classInfos[kIdx].parentIndex == pIdx
        if (kExtendsP && holdsNewObject(fn, ci.args[0], vc.img.classes[kIdx].name)) return
    }
    val ibIdx = classOfMember(vc, fn, "::__init_body")
    if (ibIdx >= 0 && vc.classInfos[ibIdx].parentIndex == pIdx && holdsReceiver(fn, ci.args[0])) return
    vc.error("'${callee.name}' initializes readonly fields: only a constructor of '${p.name}' or of a direct subclass may call it, on the object being constructed")
}
