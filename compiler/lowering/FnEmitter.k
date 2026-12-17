// Registers, blocks and instruction emission of one IR function.

// The class of the boxes of the struct or primitive of IR type `ir`.

import kit.collection.*

import kit.core.*

internal fun irBoxClassOf(ir: IrType): String {
    if (ir is IrStructType) return boxClassName(ir)
    val text = if (ir is IrNamed) ir.text else ""
    val name = when (text) {
        "i8" -> "Byte"
        "u8" -> "UByte"
        "i16" -> "Short"
        "u16" -> "UShort"
        "i32" -> "Int"
        "u32" -> "UInt"
        "i64" -> "Long"
        "u64" -> "ULong"
        "char" -> "Char"
        "bool" -> "Boolean"
        else -> "Double"
    }
    return "$name.__box"
}

// Owns the function being built: register allocation and types, the current
// block and the order blocks are emitted in, and the `!site` numbering. It
// knows nothing about the AST.
internal class FnEmitter(fnName: String, retIr: IrType) {
    private val irFn: IrFunction = IrFunction(fnName, retIr, BindingKind.None)
    internal val retIrType: IrType = retIr
    private var curBlock: IrBlock? = null
    private var open: Boolean = false
    private val names: HashSet<String> = HashSet<String>()
    // base -> the next `.N` suffix to try for it (all below are taken).
    private val nextSuffix: HashMap<String, SuffixCounter> = HashMap<String, SuffixCounter>()
    private val isVarReg: HashSet<String> = HashSet<String>()
    private val tempType: HashMap<String, IrType> = HashMap<String, IrType>()
    private val regTypes: HashMap<String, IrType> = HashMap<String, IrType>()
    private val freePool: HashMap<IrType, ArrayList<String>> = HashMap<IrType, ArrayList<String>>()
    private val live: ArrayList<String> = ArrayList<String>()
    private val nullsByType: HashMap<IrType, String> = HashMap<IrType, String>()
    private val orderedBlocks: ArrayList<IrBlock> = ArrayList<IrBlock>()
    private val visitedBlocks: HashSet<String> = HashSet<String>()
    private var tempCounter: Int = 0
    private var labelCounter: Int = 0
    private var siteCounter: Int = 0

    // The source position of what is being lowered: emitted instructions get it.
    internal var loc: Span = noSpan()

    // Moves to the position of `at`, if it is one; returns the previous position, to restore.
    internal fun enterLoc(at: Span): Span {
        val previous = loc
        if (at.isValid()) loc = at
        return previous
    }

    // --- Function signature ---

    // Creates the `entry` block and makes it current.
    internal fun beginEntry() {
        val entry = IrBlock("entry")
        irFn.blocks.add(entry)
        at(entry)
    }

    internal fun setFallible() {
        irFn.fallible = true
    }

    internal fun isFallible(): Boolean = irFn.fallible

    internal fun setTypeParams(typeParams: ArrayList<IrTypeParam>) {
        irFn.typeParams = typeParams
    }

    internal fun addCapture(irT: IrType) {
        irFn.captures.add(irT)
    }

    // --- Register queries ---

    // The number of temps in use; `release` frees those taken since.
    internal fun mark(): Int = live.size()

    // The IR type of register `r`, or null if unknown.
    internal fun regType(r: String): IrType? = regTypes[r]

    // Whether `r` is a variable's register, which later code may overwrite.
    internal fun isVar(r: String): Boolean = r in isVarReg

    // Whether the current block still takes instructions.
    internal fun isOpen(): Boolean = open

    // --- Registers ---

    private fun uniqueName(base: String): String {
        if (names.add(base)) {
            return base
        }
        var c = nextSuffix[base]
        if (c == null) {
            c = SuffixCounter(1)
            nextSuffix[base] = c
        }
        while (true) {
            val n = "$base.${c.next}"
            c.next++
            if (names.add(n)) return n
        }
    }

    internal fun addParam(base: String, irT: IrType): String {
        val n = uniqueName(base)
        irFn.params.add(IrReg(n, irT))
        regTypes[n] = irT
        isVarReg.add(n)
        return n
    }

    internal fun addLocalReg(base: String, irT: IrType, isVar: Boolean): String {
        val n = uniqueName(base)
        irFn.locals.add(IrReg(n, irT))
        regTypes[n] = irT
        if (isVar) isVarReg.add(n)
        return n
    }

    internal fun temp(irT: IrType): String {
        var pool = freePool[irT]
        if (pool == null) {
            pool = ArrayList<String>()
            freePool[irT] = pool
        }
        val r = if (!pool.isEmpty()) {
            pool.pop()
        } else {
            val n = addLocalReg("t.$tempCounter", irT, false)
            tempCounter++
            tempType[n] = irT
            n
        }
        live.add(r)
        return r
    }

    internal fun temp(t: SemType): String = temp(irTypeOf(t))

    internal fun release(mark: Int) {
        while (live.size() > mark) {
            val r = live.pop()
            val irT = tempType[r]!!
            freePool[irT]!!.add(r)
        }
    }

    internal fun nullReg(irT: IrType): String {
        val existing = nullsByType[irT]
        if (existing != null) return existing
        val r = addLocalReg("null", irT, true)
        nullsByType[irT] = r
        irFn.entryPrefix.add(IrNullary(r, if (irT.isOptional()) irOp(Opcode.OptNone) else irOp(Opcode.ConstNull)))
        return r
    }

    internal fun need(dst: String, t: SemType): String = if (!dst.isEmpty()) dst else temp(t)

    // --- Blocks & Emission ---

    internal fun newBlock(prefix: String): IrBlock {
        val lbl = "$prefix.$labelCounter"
        labelCounter++
        val b = IrBlock(lbl)
        irFn.blocks.add(b)
        return b
    }

    // The block emitted last so far.
    internal fun lastBlock(): IrBlock = orderedBlocks.last()

    // Faults and throws in the blocks from `first` through `last` (in emission
    // order) that take `catchClass` resume at `handler`, the object in `exReg`.
    // Inner handlers are added before the ones around them.
    internal fun addHandler(catchClass: String, first: IrBlock, last: IrBlock, handler: IrBlock, exReg: String) {
        irFn.handlers.add(IrHandler(catchClass, first.label, last.label, handler.label, exReg))
    }

    internal fun at(b: IrBlock) {
        curBlock = b
        open = true
        if (visitedBlocks.add(b.label)) {
            orderedBlocks.add(b)
        }
    }

    private fun ensureOpen() {
        if (open) return
        at(newBlock("dead"))
    }

    internal fun emit(instr: IrInstr) {
        ensureOpen()
        instr.loc = loc
        curBlock!!.add(instr)
    }

    internal fun emitTerm(instr: IrInstr) {
        if (!open) return
        instr.loc = loc
        val b = curBlock!!
        b.add(instr)
        b.terminated = true
        open = false
    }

    // A `.try` call ends its block; its result is defined in `ok`.
    internal fun emitTry(call: IrInstr, ok: IrBlock) {
        ensureOpen()
        emitTerm(call)
        at(ok)
    }

    internal fun switchTo(b: IrBlock) {
        if (open) emitTerm(IrJmp(b.label))
        at(b)
    }

    internal fun emitJmp(b: IrBlock) {
        emitTerm(IrJmp(b.label))
    }

    internal fun emitBr(condReg: String, t: IrBlock, f: IrBlock) {
        emitTerm(IrBr(condReg, t.label, f.label))
    }

    internal fun emitRet(reg: String) {
        if (!open) return
        if (reg.isEmpty()) emitTerm(IrRet(null))
        else emitTerm(IrRet(coerce(reg, retIrType)))
    }

    internal fun eConst(dst: String, t: SemType, raw: Long) {
        when (t.kind) {
            SemTypeKind.Int ->
                emit(IrConst(dst, irOp(Opcode.ConstI32), IrIntImm(raw.toInt().toLong())))
            SemTypeKind.Char -> eSizedConst(dst, "i32", "char", raw.toInt().toLong())
            SemTypeKind.Byte -> eSizedConst(dst, "i32", "i8", raw.toInt().toLong())
            SemTypeKind.Long ->
                emit(IrConst(dst, irOp(Opcode.ConstI64), IrIntImm(raw)))
            SemTypeKind.UByte -> eSizedConst(dst, "i32", "u8", raw.toInt().toLong())
            SemTypeKind.Short -> eSizedConst(dst, "i32", "i16", raw.toInt().toLong())
            SemTypeKind.UShort -> eSizedConst(dst, "i32", "u16", raw.toInt().toLong())
            SemTypeKind.UInt -> eSizedConst(dst, "i32", "u32", raw.toInt().toLong())
            SemTypeKind.ULong -> eSizedConst(dst, "i64", "u64", raw)
            SemTypeKind.Double ->
                emit(IrConst(dst, irOp(Opcode.ConstF64), IrF64Imm(raw.toDouble())))
            SemTypeKind.Boolean ->
                emit(IrConst(dst, irOp(Opcode.ConstBool), IrBoolImm(raw != 0L)))
            SemTypeKind.Param -> emit(IrNullary(dst, irOp(Opcode.Default)))  // null for T?
            else -> {
                if (t.isRef()) {
                    val dt = regTypes[dst]
                    // `default` gives null for a non-null type too: only for
                    // defaultValue<T>() of a non-null T (std collections
                    // clearing slots), whose result goes into fields and
                    // array elements (docs/internals/ir.md "default").
                    if (dt != null && dt.isNonNullRef()) emit(IrNullary(dst, irOp(Opcode.Default)))
                    else emit(IrNullary(dst, irOp(Opcode.ConstNull)))
                }
            }
        }
    }

    // There are constants of i32 and i64 only: other widths convert one.
    private fun eSizedConst(dst: String, from: String, to: String, raw: Long) {
        val t = temp(IrNamed(from, false))
        val constOp = if (from == "i64") irOp(Opcode.ConstI64) else irOp(Opcode.ConstI32)
        emit(IrConst(t, constOp, IrIntImm(raw)))
        eUnary(irConvertOp(from, to), dst, t)
    }

    internal fun eMov(dst: String, src: String) {
        if (dst == src || dst.isEmpty() || src.isEmpty()) return
        val dstT = regTypes[dst]
        var op = if (isNullableReg(src) && dstT != null && dstT.isNonNullRef()) irOp(Opcode.NonNull) else irOp(Opcode.Mov)
        if (isOptionalReg(dst) && !isNullableReg(src)) op = irOp(Opcode.OptLift)
        else if (isOptionalReg(src) && !isNullableReg(dst)) op = irOp(Opcode.OptUnwrap)
        emit(IrUnary(dst, op, src))
    }

    // --- Nullability ---
    // Sema proves non-null-ness flow-sensitively (smart casts, null tests);
    // the IR verifier does not. Where a nullable register flows into a
    // non-null slot, a `nonnull` re-types it (and traps if Sema was wrong).

    internal fun isNullableReg(r: String): Boolean {
        val t = regTypes[r] ?: return false
        return t.isNullable()
    }

    internal fun isOptionalReg(r: String): Boolean {
        val t = regTypes[r] ?: return false
        return t.isOptional()
    }

    // True if register `r` is nullable and `want` is a non-null ref type.
    private fun needsNonNull(r: String, want: IrType): Boolean = isNullableReg(r) && want.isNonNullRef()

    // `r` re-typed as non-null: `r` itself if already non-null, else a new temp.
    internal fun asNonNull(r: String): String {
        val t = regTypes[r] ?: return r
        if (!t.isNullable()) return r
        val d = temp(t.nonNull())
        eUnary(if (t.isOptional()) irOp(Opcode.OptUnwrap) else irOp(Opcode.NonNull), d, r)
        return d
    }

    // `r` made fit for a slot of IR type `want` (only nullability is adjusted).
    internal fun coerce(r: String, want: IrType): String {
        if (needsNonNull(r, want)) return asNonNull(r)
        if (r.isEmpty()) return r
        if (want.isOptional() && !isNullableReg(r)) {
            val d = temp(want)
            eUnary(irOp(Opcode.OptLift), d, r)
            return d
        }
        if (isOptionalReg(r) && !want.isNullable()) return asNonNull(r)
        return r
    }

    internal fun site(): Int {
        val s = siteCounter
        siteCounter++
        return s
    }

    internal fun eUnary(op: IrOpInfo, dst: String, a: String) {
        emit(IrUnary(dst, op, a))
    }

    internal fun eBinary(op: IrOpInfo, dst: String, a: String, b: String) {
        emit(IrBinary(dst, op, a, IrOperand.reg(b)))
    }

    internal fun eBinaryImm(op: IrOpInfo, dst: String, a: String, imm: IrImm) {
        emit(IrBinary(dst, op, a, IrOperand.imm(imm)))
    }

    internal fun emitNullTest(r: String, isNull: IrBlock, notNull: IrBlock) {
        val c = temp(IrPrim.Bool)
        if (isOptionalReg(r)) eUnary(irOp(Opcode.OptIsNone), c, r)
        else eBinary(irOp(Opcode.Eq, TypeKind.Ref), c, r, nullReg(IrPrim.RefNull))
        emitBr(c, isNull, notNull)
    }

    internal fun emitNpe() {
        val t = temp(IrPrim.I32)
        eUnary(irOp(Opcode.StringLen), t, nullReg(IrPrim.string(true)))
        open = false
    }

    // After a call that returns Nothing, and at the end of a path that yields no
    // value: neither is reached.
    internal fun emitNoReturn() {
        if (!open) return
        if (retIrType.isVoid()) emitRet("")
        else emitTrap(kNoResultTrap)
    }

    // A `trap` terminator: raise a runtime error with `msg` and a kit stack
    // trace (docs/internals/ir.md). For IR paths that cannot be taken.
    internal fun emitTrap(msg: String) {
        emitTerm(IrTrap(msg))
    }

    // dst = r cast to the narrower class type nt (a smart cast after `is`).
    internal fun emitNarrowCast(dst: String, r: String, ntType: IrType) {
        if (ntType is IrStructType || ntType.isPrimitive()) {
            emitUnbox(dst, r, ntType)
            return
        }
        val src = if (ntType.isNonNullRef()) asNonNull(r) else r
        emit(IrTypeOp(dst, irOp(Opcode.Cast), src, ntType))
    }

    // The struct or primitive of IR type `nt` in the box `r`.
    internal fun emitUnbox(dst: String, r: String, nt: IrType) {
        val box = irBoxClassOf(nt)
        val src = asNonNull(r)
        val obj = temp(IrRefType(IrNamed(box, false), false))
        emit(IrTypeOp(obj, irOp(Opcode.Cast), src, IrRefType(IrNamed(box, false), false)))
        emit(IrFieldOp(dst, irStorageOp(Opcode.FieldLoad, nt), obj, IrMemberRef(box, "value")))
    }

    internal fun constI32(n: Int): String {
        val r = temp(IrPrim.I32)
        emit(IrConst(r, irOp(Opcode.ConstI32), IrIntImm(n.toLong())))
        return r
    }

    internal fun emitArrayLoad(dst: String, arr: String, idx: String, imm: IrImm?, elem: SemType) {
        val op = irStorageOp(Opcode.ArrayLoad, elem)
        if (imm != null) eBinaryImm(op, dst, arr, imm)
        else eBinary(op, dst, arr, idx)
    }

    // An element of the inline array of `obj`'s class.
    internal fun emitFieldArrayLoad(dst: String, obj: String, idx: String, imm: IrImm?, elem: SemType) {
        val op = irStorageOp(Opcode.FieldArrayLoad, elem)
        if (imm != null) eBinaryImm(op, dst, obj, imm)
        else eBinary(op, dst, obj, idx)
    }

    internal fun emitFieldArrayStore(obj: String, idx: String, imm: IrImm?, v: String, elem: SemType) {
        val op = irStorageOp(Opcode.FieldArrayStore, elem)
        val cv = coerce(v, irTypeOf(elem))
        if (imm != null) emit(IrStore(op, obj, IrOperand.imm(imm), cv))
        else emit(IrStore(op, obj, IrOperand.reg(idx), cv))
    }

    internal fun finalize(): IrFunction {
        for (b in irFn.blocks) {
            if (b.label !in visitedBlocks) orderedBlocks.add(b)
        }
        irFn.blocks.clear()
        for (b in orderedBlocks) {
            if (!b.terminated) {
                if (retIrType.isVoid()) b.add(IrRet(null))
                else b.add(IrTrap(kNoResultTrap))
                b.terminated = true
            }
            irFn.blocks.add(b)
        }
        return irFn
    }
}
