// Function-level IR verification: header/params/captures/extern checks,
// registers, CFG/block labels/terminators, definite assignment dataflow,
// and readonly-field initialization rules (the structural construction proof).

import kit.collection.*

import kit.core.*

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

private fun cScalarType(t: IrType): Boolean = when (t.render()) {
    "i32", "u32", "i64", "u64", "f64" -> true
    else -> false
}

// A NativeBuffer parameter (nullable passes NULL), passed as its payload pointer. Never a result.
private fun cBorrowedBuffer(t: IrType): Boolean =
    t.render() == "ref<[std]NativeBuffer>" || t.render() == "ref<[std]NativeBuffer?>"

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

    if (fn.bindingKind == BindingKind.C) {
        if (!verifyIsVoid(fn.ret) && !cScalarType(fn.ret)) vc.error("unsupported C result type")
        for (r in fn.regs) if (!cScalarType(r.type) && !cBorrowedBuffer(r.type)) vc.error("unsupported C parameter type")
    } else if (fn.bindingKind == BindingKind.Intrinsic) {
        val intrinsic = lookupIntrinsic(fn.bindingName)
        if (intrinsic == null) vc.error("unknown intrinsic '${fn.bindingName}'")
        else if (fn.numParams != 1 || fn.regs.isEmpty() || fn.regs[0].type.render() != intrinsic.parameter ||
            fn.ret.render() != intrinsic.result)
            vc.error("intrinsic '${intrinsic.symbol}' requires (${intrinsic.parameter}): ${intrinsic.result}")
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
            val shape = ins.info.shape
            val term = isTryCall(ins.op) || shape == Shape.Jmp || shape == Shape.Br ||
                shape == Shape.Switch || shape == Shape.Ret || shape == Shape.Trap
            if (term && !last) vc.error("terminator in the middle of a block")
            if (!term && last) vc.error("block does not end in a terminator (jmp/br/switch/ret/trap)")
            verifyInstr(vc, ins)
        }
    }

    vc.block = null
    vc.instr = null
    checkHandlers(vc, fn)

    if (vc.errors.size() == errorsBefore) checkDefiniteAssignment(vc, fn)
    if (vc.errors.size() == errorsBefore) checkConstruction(vc, fn)
    if (vc.errors.size() == errorsBefore) checkDefaults(vc, fn)
    vc.fn = null
    vc.fnIndex = -1
    vc.block = null
    vc.instr = null
    vc.ctx = null
}

// Each exception handler names a block range, a handler block other than the entry, a class (or trait) that is
// not generic, and a register that can hold an instance of it.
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
        if (!c.typeParams.isEmpty()) vc.error("handler $i: cannot catch the generic class '${h.catchClass}'")
        if (!c.typeParams.isEmpty()) continue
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
    var anyNeeds = false
    for (r in fn.regs) {
        if (needsDefiniteAssignment(r.type)) {
            anyNeeds = true
            break
        }
    }
    if (!anyNeeds) return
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
            // The stored value is the last read of both store shapes.
            val stored = ins.op == Opcode.FieldStore || ins.op == Opcode.ArrayStore
            val n = if (stored) reads.size() - 1 else reads.size()
            for (i in 0 until n) {
                val r = reads[i]
                if (r in cleared) {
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
//
// A readonly field (and an inline ImmutableArray) is written only while its object is constructed.
// Two paths allow a store:
//
//  - Legacy: in `C::init`, on a register whose every write is `new C` / `new.inline C` (primary
//    constructors still run `init { ... }` blocks and trait field helpers there). Unproven beyond that.
//  - Structural: in any other function, on a *fresh* register (every write is `new C` / `new.inline C`).
//    `checkConstruction` runs a forward dataflow over such registers and proves that each readonly
//    field is stored at most once, no store follows an escape of the object, and no escape happens
//    before every readonly field is stored.
//
// `checkReadonlyStore` (per instruction) rejects every other store and defers fresh registers to the pass.
//
// The initializer of an immortal class (docs/internals/ir.md "Immortal classes") stores to objects it did not
// allocate. A singleton's (`immortal 1`) receiver is tracked by the same dataflow, fresh on entry: every readonly
// field must also be stored before it returns. An initializer of several instances stores to registers it loads
// from the array it is given; like `C::init`, that path is unproven.

private fun classOfMember(vc: VerifyContext, fn: ImgFunction, suffix: String): Int {
    if (!fn.name.endsWith(suffix)) return -1
    val cname = fn.name.substring(0, fn.name.length - suffix.length)
    return vc.findClass(cname)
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

// Every write to `r` loads an element of the array parameter, which is never reassigned.
private fun holdsImmortalEntry(fn: ImgFunction, r: Int): Boolean {
    if (r < fn.numParams || isExceptionTarget(fn, r) || writesRegister(fn, 0)) return false
    for (b in fn.blocks) {
        for (ins in b.instrs) {
            if (isErrorTarget(fn, ins, r)) return false
            if (ins.dst == r && (ins.op != Opcode.ArrayLoad || ins.a != 0)) return false
        }
    }
    return true
}

fun checkReadonlyStore(vc: VerifyContext, ins: ImgInstr, cIdx: Int, f: ImgField) {
    val fn = vc.fn!!
    val c = vc.img.classes[cIdx]
    if (vc.immortalInitClass() == cIdx) {
        if (c.immortalCount == 1 && ins.a == 0 && !writesRegister(fn, 0)) return  // proven by checkConstruction
        if (c.immortalCount > 1 && holdsImmortalEntry(fn, ins.a)) return
    }
    if (classOfMember(vc, fn, "::init") == cIdx && holdsNewObject(fn, ins.a, c.name)) return
    // A fresh register is proven by checkConstruction (it also rejects a store with no allocation).
    if (holdsNewObject(fn, ins.a, c.name) && writesRegister(fn, ins.a)) return
    vc.error("field ${c.name}.${f.name} is readonly: it may only be stored once, before the object escapes, " +
        "on a register that holds only objects this function allocates with 'new ${c.name}' (or in ${c.name}::init)")
}

// One register tracked by the construction proof: every write to it allocates the class `cls`.
private class CtorTrack(
    val reg: Int,
    val cls: Int,
    val off: Int,                     // where its words start in a state
    val nro: Int,                     // readonly scalar fields (the ones that need a single store)
    val nw: Int,                      // words of a bitset over them
    val ords: ArrayList<Int>,         // field index -> readonly ordinal, or -1
    val names: ArrayList<String>,     // readonly ordinal -> field name
    val immutableInline: Boolean,     // the class has an inline ImmutableArray / ReadOnlyArray
    val receiver: Boolean             // a singleton initializer's parameter: live on entry, complete on return
)

// A state is, per tracked register at `off`: a flags word (bit 0: may hold a live fresh object, bit 1: may
// have escaped), `nw` words of fields that may have been stored and `nw` words of fields that must have been.

private fun ctorBitSet(st: ArrayList<ULong>, base: Int, i: Int) {
    val w = base + i / 64
    st[w] = st[w] or (1uL shl (i % 64))
}

private fun ctorBitTest(st: ArrayList<ULong>, base: Int, i: Int): Boolean =
    (st[base + i / 64] and (1uL shl (i % 64))) != 0uL

private fun ctorCopy(src: ArrayList<ULong>): ArrayList<ULong> {
    val out = ArrayList<ULong>()
    for (w in src) out.add(w)
    return out
}

// Joins `from` into `into` for one register: the object may be live and escaped on either path, may have had a
// field stored on either path, but must have had it stored on both. A path with no live object adds nothing.
private fun ctorMergeTrack(into: ArrayList<ULong>, from: ArrayList<ULong>, tr: CtorTrack): Boolean {
    val off = tr.off
    if ((from[off] and 1uL) == 0uL) return false
    if ((into[off] and 1uL) == 0uL) {
        for (i in 0 until 1 + 2 * tr.nw) into[off + i] = from[off + i]
        return true
    }
    var changed = false
    val flags = into[off] or from[off]
    if (flags != into[off]) {
        into[off] = flags
        changed = true
    }
    for (w in 0 until tr.nw) {
        val may = into[off + 1 + w] or from[off + 1 + w]
        if (may != into[off + 1 + w]) {
            into[off + 1 + w] = may
            changed = true
        }
        val must = into[off + 1 + tr.nw + w] and from[off + 1 + tr.nw + w]
        if (must != into[off + 1 + tr.nw + w]) {
            into[off + 1 + tr.nw + w] = must
            changed = true
        }
    }
    return changed
}

private fun ctorMerge(into: ArrayList<ULong>, from: ArrayList<ULong>, tracks: ArrayList<CtorTrack>): Boolean {
    var changed = false
    for (tr in tracks) {
        if (ctorMergeTrack(into, from, tr)) changed = true
    }
    return changed
}

private fun ctorFlow(
    s: Int, from: ArrayList<ULong>, tracks: ArrayList<CtorTrack>, inStates: ArrayList<ArrayList<ULong>>,
    reached: ArrayList<Boolean>, queued: ArrayList<Boolean>, work: ArrayList<Int>
) {
    var changed = !reached[s]
    reached[s] = true
    if (ctorMerge(inStates[s], from, tracks)) changed = true
    if (changed && !queued[s]) {
        queued[s] = true
        work.add(s)
    }
}

private fun containsReg(regs: ArrayList<Int>, r: Int): Boolean {
    for (x in regs) if (x == r) return true
    return false
}

// The class each register is a fresh object of: its name when every write to the register is `new C` or
// `new.inline C`, "" when it is never written, "!" otherwise (a parameter, an exception or error target, ...).
private fun freshClassNames(fn: ImgFunction): ArrayList<String> {
    val n = fn.regs.size()
    val names = ArrayList<String>()
    for (r in 0 until n) names.add(if (r < fn.numParams) "!" else "")
    for (h in fn.handlers) {
        if (h.exReg in 0..<n) names[h.exReg] = "!"
    }
    for (b in fn.blocks) {
        for (ins in b.instrs) {
            if (isTryCall(ins.op)) {
                if (ins.dst in 0..<n) names[ins.dst] = "!"
                if (ins.imm in 0..<fn.calls.size()) {
                    val e = fn.calls[ins.imm].errReg ?: kImgNoReg
                    if (e in 0..<n) names[e] = "!"
                }
                continue
            }
            val d = ins.dst
            if (d !in 0..<n) continue
            var cls = "!"
            if (ins.op == Opcode.New && ins.imm in 0..<fn.members.size()) {
                cls = fn.members[ins.imm].cls
            } else if (ins.op == Opcode.NewInline) {
                cls = verifyClassName(fn.regs[d].type)
            }
            if (cls.isEmpty()) cls = "!"
            val cur = names[d]
            if (cur.isEmpty()) {
                names[d] = cls
            } else if (cur != cls) {
                names[d] = "!"
            }
        }
    }
    return names
}

// The fresh registers of the function whose class has a readonly field or an inline ImmutableArray, other
// than registers of `C` in `C::init` (the legacy path).
private fun ctorTracks(vc: VerifyContext, fn: ImgFunction): ArrayList<CtorTrack> {
    val tracks = ArrayList<CtorTrack>()
    val names = freshClassNames(fn)
    val initIdx = classOfMember(vc, fn, "::init")
    var off = 0
    for (r in fn.numParams until fn.regs.size()) {
        val name = names[r]
        if (name.isEmpty() || name == "!") continue
        val ci = vc.findClass(name)
        if (ci < 0 || ci == initIdx) continue
        val c = vc.img.classes[ci]
        val ords = ArrayList<Int>()
        val fieldNames = ArrayList<String>()
        for (f in c.fields) {
            if (f.readonly && !f.inlineArray) {
                ords.add(fieldNames.size())
                fieldNames.add(f.name)
            } else {
                ords.add(-1)
            }
        }
        val ii = inlineFieldIndex(c)
        val immutableInline = ii >= 0 && verifyArrayKind(c.fields[ii].type) != ArrayKind.Mutable
        if (fieldNames.isEmpty() && !immutableInline) continue
        val nw = (fieldNames.size() + 63) / 64
        tracks.add(CtorTrack(r, ci, off, fieldNames.size(), nw, ords, fieldNames, immutableInline, false))
        off += 1 + 2 * nw
    }
    addReceiverTrack(vc, fn, tracks, off)
    return tracks
}

// Tracks `%this` of a singleton's initializer, if its class has readonly fields.
private fun addReceiverTrack(vc: VerifyContext, fn: ImgFunction, tracks: ArrayList<CtorTrack>, off: Int) {
    val ci = vc.immortalInitClass()
    if (ci < 0) return
    val c = vc.img.classes[ci]
    if (c.immortalCount != 1 || fn.numParams != 1) return
    val ords = ArrayList<Int>()
    val names = ArrayList<String>()
    for (f in c.fields) {
        if (f.readonly && !f.inlineArray) {
            ords.add(names.size())
            names.add(f.name)
        } else {
            ords.add(-1)
        }
    }
    if (names.isEmpty()) return
    if (writesRegister(fn, 0)) {
        vc.error("the initializer of '${c.name}' cannot assign its receiver %${fn.regs[0].name}")
        return
    }
    tracks.add(CtorTrack(0, ci, off, names.size(), (names.size() + 63) / 64, ords, names, false, true))
}

private fun ctorNotFresh(vc: VerifyContext, tr: CtorTrack, what: String) {
    val fn = vc.fn!!
    vc.error("$what: %${fn.regs[tr.reg].name} does not hold an object allocated by 'new ${vc.img.classes[tr.cls].name}' here")
}

// The effect of one instruction on every tracked register; with `report`, also its errors.
private fun ctorTransfer(
    vc: VerifyContext, fn: ImgFunction, tracks: ArrayList<CtorTrack>, st: ArrayList<ULong>,
    ins: ImgInstr, report: Boolean, reads: ArrayList<Int>
) {
    collectReads(fn, ins, reads)
    for (tr in tracks) {
        val r = tr.reg
        val c = vc.img.classes[tr.cls]
        val regName = fn.regs[r].name
        val mayBase = tr.off + 1
        val mustBase = tr.off + 1 + tr.nw
        val allocated = (st[tr.off] and 1uL) != 0uL
        val escaped = (st[tr.off] and 2uL) != 0uL
        var handled = false

        if (ins.op == Opcode.FieldStore && ins.a == r && ins.c != r) {
            val fInfo = vc.fnInfos[vc.fnIndex]
            if (fInfo.memberClassIndices[ins.imm] == tr.cls) {
                handled = true
                val fi = fInfo.memberFieldIndices[ins.imm]
                val o = if (fi in 0..<tr.ords.size()) tr.ords[fi] else -1
                if (o >= 0 && allocated) {
                    val what = "field ${c.name}.${tr.names[o]} is readonly"
                    if (report) {
                        if (escaped) {
                            vc.error("$what: it is stored after the object in %$regName escaped")
                        } else if (ctorBitTest(st, mayBase, o)) {
                            vc.error("$what: it may already have been stored on the object in %$regName")
                        }
                    }
                    ctorBitSet(st, mayBase, o)
                    ctorBitSet(st, mustBase, o)
                } else if (o >= 0 && report) {
                    ctorNotFresh(vc, tr, "field ${c.name}.${tr.names[o]} is readonly")
                }
            }
        } else if (ins.op == Opcode.FieldArrayStore && ins.a == r && ins.c != r) {
            handled = true
            if (tr.immutableInline && report) {
                val ii = inlineFieldIndex(c)
                val what = "inline array ${c.name}.${c.fields[ii].name} is immutable"
                if (!allocated) {
                    ctorNotFresh(vc, tr, what)
                } else if (escaped) {
                    vc.error("$what: it is stored after the object in %$regName escaped")
                }
            }
        } else if (ins.op == Opcode.FieldArrayLen && ins.a == r) {
            handled = true  // the length is fixed by new.inline
        }

        val returns = tr.receiver && ins.op == Opcode.Ret
        if (!handled && allocated && (returns || containsReg(reads, r))) {
            // Any other use lets the object be seen: its readonly fields must all be stored by now.
            var missing = ""
            for (o in 0 until tr.nro) {
                if (!ctorBitTest(st, mustBase, o)) {
                    missing = if (missing.isEmpty()) tr.names[o] else "$missing, ${tr.names[o]}"
                    ctorBitSet(st, mustBase, o)  // reported once
                }
            }
            if (report && !missing.isEmpty()) {
                val how = if (returns) "is returned from its initializer" else "escapes"
                vc.error("the ${c.name} object in %$regName $how before its readonly field(s) are stored: $missing")
            }
            st[tr.off] = st[tr.off] or 2uL
        }

        if (ins.dst == r && (ins.op == Opcode.New || ins.op == Opcode.NewInline)) {
            st[tr.off] = 1uL
            for (w in 0 until 2 * tr.nw) st[tr.off + 1 + w] = 0uL
        }
    }
}

// Proves, for every fresh object a function allocates (other than in `C::init`), that its readonly fields are
// each stored once, before the object escapes, and that no field is stored to it after it escapes.
private fun checkConstruction(vc: VerifyContext, fn: ImgFunction) {
    val nblocks = fn.blocks.size()
    if (nblocks == 0) return
    val tracks = ctorTracks(vc, fn)
    if (tracks.isEmpty()) return
    var total = 0
    for (tr in tracks) total += 1 + 2 * tr.nw

    val inStates = ArrayList<ArrayList<ULong>>()
    val reached = ArrayList<Boolean>()
    val queued = ArrayList<Boolean>()
    for (bi in 0 until nblocks) {
        val st = ArrayList<ULong>()
        for (i in 0 until total) st.add(0uL)
        inStates.add(st)
        reached.add(false)
        queued.add(false)
    }
    reached[0] = true
    for (tr in tracks) if (tr.receiver) inStates[0][tr.off] = 1uL

    val work = ArrayList<Int>()
    work.add(0)
    queued[0] = true
    val succ = ArrayList<Int>()
    val reads = ArrayList<Int>()

    while (!work.isEmpty()) {
        val b = work[work.size() - 1]
        work.removeAt(work.size() - 1)
        queued[b] = false

        var covered = false
        for (h in fn.handlers) {
            if (b >= h.startBlock && b < h.endBlock) covered = true
        }
        val cur = ctorCopy(inStates[b])
        // A handler sees the object as it was at any point of a block it covers, since a call may throw anywhere.
        val acc = ctorCopy(cur)
        for (ins in fn.blocks[b].instrs) {
            ctorTransfer(vc, fn, tracks, cur, ins, false, reads)
            if (covered) ctorMerge(acc, cur, tracks)
        }
        collectSuccessors(fn, fn.blocks[b], succ)
        for (si in 0 until succ.size()) ctorFlow(succ[si], cur, tracks, inStates, reached, queued, work)
        for (h in fn.handlers) {
            if (b >= h.startBlock && b < h.endBlock) ctorFlow(h.handlerBlock, acc, tracks, inStates, reached, queued, work)
        }
    }

    // An unreachable block starts with no live object, so it cannot store to a fresh one it never allocates.
    for (bi in 0 until nblocks) {
        vc.block = fn.blocks[bi]
        val cur = ctorCopy(inStates[bi])
        for (ins in fn.blocks[bi].instrs) {
            vc.instr = ins
            ctorTransfer(vc, fn, tracks, cur, ins, true, reads)
        }
    }
    vc.block = null
    vc.instr = null
}
