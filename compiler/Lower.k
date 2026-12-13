// AST -> kit IR lowering for the self-hosted compiler.

private fun arithOpName(op: BinaryOp, k: SemTypeKind): String {
    if (k == SemTypeKind.Boolean) return if (op == BinaryOp.Eq) "eq.bool" else "ne.bool"
    val name = when (op) {
        BinaryOp.Sub -> "sub"
        BinaryOp.Mul -> "mul"
        BinaryOp.Div -> "div"
        BinaryOp.Rem -> "rem"
        BinaryOp.Eq -> "eq"
        BinaryOp.Ne -> "ne"
        BinaryOp.Lt -> "lt"
        BinaryOp.Le -> "le"
        BinaryOp.Gt -> "gt"
        BinaryOp.Ge -> "ge"
        else -> "add"
    }
    return "$name.${opType(k)}"
}

// The IR type the arithmetic on kind `k` works in; narrow integers and Char
// widen into i32.
private fun opType(k: SemTypeKind): String = when (k) {
    SemTypeKind.UInt -> "u32"
    SemTypeKind.Long -> "i64"
    SemTypeKind.ULong -> "u64"
    SemTypeKind.Double -> "f64"
    else -> "i32"
}

private fun bitwiseOpName(b: Builtin, k: SemTypeKind): String {
    val name = when (b) {
        Builtin.Or -> "or"
        Builtin.Xor -> "xor"
        Builtin.Shl -> "shl"
        Builtin.Shr -> "shr"
        Builtin.Ushr -> "ushr"
        else -> "and"
    }
    return if (k == SemTypeKind.Boolean) "$name.bool" else "$name.${opType(k)}"
}

private fun literalImmStr(e: Expr): String? = when (e) {
    is IntLitExpr -> {
        if (e.type.isKind(SemTypeKind.Double)) stringOf(e.signedValue().toDouble())
        else if (e.type.isKind(SemTypeKind.ULong)) stringOf(e.magnitude.toULong())
        else stringOf(e.signedValue())
    }
    is DoubleLitExpr -> stringOf(e.value)
    is BoolLitExpr -> if (e.value) "true" else "false"
    is CharLitExpr -> stringOf(e.value)
    else -> null
}

private fun isLateinitRead(e: Expr): Boolean {
    var p: PropSym? = null
    if (e is NameExpr) p = e.prop
    else if (e is MemberExpr) p = e.prop
    return p != null && p.isLateinit()
}

private fun isSafeAccess(e: Expr): Boolean = when (e) {
    is MemberExpr -> e.safe
    is MemberCallExpr -> e.safe
    else -> false
}

private fun receiverOf(e: Expr): Expr = when (e) {
    is MemberExpr -> e.receiver
    is MemberCallExpr -> e.receiver
    else -> e
}

private fun isPlainNullableRef(e: Expr): Boolean =
    e.type.nullable && e.type.isRef() && !e.type.isKind(SemTypeKind.Null) && !isSafeAccess(e)

private type LoopTargets = (brk: IrBlock, cont: IrBlock)

// An assignable place, with its receiver and index already evaluated.
private sealed class LVal(val type: SemType)

private class LocalLVal(type: SemType, val reg: String) : LVal(type)

// A `ref var`: `reg` is the byref to the struct.
private class RefLVal(type: SemType, val reg: String) : LVal(type)

// A captured `var`, boxed in a cell.
private class CellLVal(type: SemType, val cell: String) : LVal(type)

private class FieldLVal(type: SemType, val obj: String, val prop: PropSym) : LVal(type)

private class GlobalLVal(type: SemType, val global: GlobalSym) : LVal(type)

// An array element; the index is the literal `imm`, or else the register `idx`.
private class ElemLVal(type: SemType, val arr: String, val idx: String, val imm: String?) : LVal(type)

// `obj[idx]` through `get`/`set` methods (`getFn` only if it is also read).
private class IndexedLVal(
    type: SemType,
    val obj: String,
    val idx: String,
    val getFn: FunSym?,
    val setFn: FunSym,
    val dispatchOwner: ClassSym?
) : LVal(type)

// A constant `when` condition's i32 `switch` key (`Int?` is not supported yet,
// so "no key" is a null SwitchKey).
private class SwitchKey(val value: Int)

class SuffixCounter(var next: Int)

// The IR class used for captured mutable locals (`__kit_cell<T>`; prefixed by
// the module in a separate compilation).
var cellClass: String = "__kit_cell"

private fun funAllTypeParams(fn: FunSym?): ArrayList<TypeParamSym> {
    val out = ArrayList<TypeParamSym>()
    if (fn == null) return out
    val own = fn.owner
    if (own != null && own.isGenericDef()) out.addAll(own.typeParams)
    out.addAll(fn.ownTypeParams)
    return out
}

private fun irEnclosingTypeArgs(tps: ArrayList<TypeParamSym>): String {
    if (tps.isEmpty()) return ""
    val sb = StringBuilder()
    sb.append("<")
    for (i in 0 until tps.size()) {
        if (i > 0) sb.append(", ")
        sb.append(tps[i].name)
    }
    sb.append(">")
    return sb.toString()
}

// Open signature types use the declaration's flattened class-then-method
// parameter ordinals, independently of parameter spelling and call-site
// substitution (structured linking L1).
private fun openIrParam(tp: TypeParamSym, tps: ArrayList<TypeParamSym>): String {
    for (i in 0 until tps.size()) if (tps[i] === tp) return "#$i"
    return "#${tp.index}"
}

private fun openIrTypeArgs(args: ArrayList<SemType>, tps: ArrayList<TypeParamSym>): String {
    if (args.isEmpty()) return ""
    val sb = StringBuilder()
    sb.append("<")
    for (i in 0 until args.size()) {
        if (i > 0) sb.append(", ")
        sb.append(openIrArrayInner(args[i], tps))
    }
    sb.append(">")
    return sb.toString()
}

private fun openIrRegElem(t: SemType, tps: ArrayList<TypeParamSym>): String = when (t.kind) {
    SemTypeKind.Unit, SemTypeKind.Nothing -> "void"
    else -> openIrArrayInner(t, tps)
}

private fun openIrArrayInner(t: SemType, tps: ArrayList<TypeParamSym>): String {
    val base = when (t) {
        is ClassType -> "${t.cls.irBase()}${openIrTypeArgs(t.cls.typeArgs, tps)}"
        is ParamType -> openIrParam(t.tp, tps)
        is StructType -> "struct<${t.cls.irBase()}>"
        is ArrayType -> "${arrayTypeName(t.arrayKind)}<${openIrArrayInner(t.elem, tps)}>"
        is FuncType -> {
            val sb = StringBuilder()
            sb.append("fn<(")
            for (i in 0 until t.params.size()) {
                if (i > 0) sb.append(", ")
                sb.append(openIrRegElem(t.params[i], tps))
            }
            sb.append(") -> ")
            sb.append(openIrRegElem(t.ret, tps))
            sb.append(">")
            sb.toString()
        }
        is RangeType -> "void"
        is SimpleType -> when (t.kind) {
            SemTypeKind.Int -> "i32"
            SemTypeKind.Char -> "char"
            SemTypeKind.Byte -> "i8"
            SemTypeKind.Long -> "i64"
            SemTypeKind.UByte -> "u8"
            SemTypeKind.Short -> "i16"
            SemTypeKind.UShort -> "u16"
            SemTypeKind.UInt -> "u32"
            SemTypeKind.ULong -> "u64"
            SemTypeKind.Double -> "f64"
            SemTypeKind.Boolean -> "bool"
            SemTypeKind.String -> "String"
            SemTypeKind.Any -> "Any"
            SemTypeKind.Null -> return "ref?"
            else -> "void"
        }
    }
    return if (t.nullable && t.isRef()) "$base?" else base
}

private fun openIrType(t: SemType, tps: ArrayList<TypeParamSym>): String = when (t.kind) {
    SemTypeKind.Int -> "i32"
    SemTypeKind.Char -> "char"
    SemTypeKind.Byte -> "i8"
    SemTypeKind.Long -> "i64"
    SemTypeKind.UByte -> "u8"
    SemTypeKind.Short -> "i16"
    SemTypeKind.UShort -> "u16"
    SemTypeKind.UInt -> "u32"
    SemTypeKind.ULong -> "u64"
    SemTypeKind.Double -> "f64"
    SemTypeKind.Boolean -> "bool"
    SemTypeKind.String, SemTypeKind.Class, SemTypeKind.Array, SemTypeKind.Func,
    SemTypeKind.Any -> "ref<${openIrArrayInner(t, tps)}>"
    SemTypeKind.Null -> "ref?"
    SemTypeKind.Struct -> openIrArrayInner(t, tps)
    SemTypeKind.Param -> {
        val p = openIrParam((t as ParamType).tp, tps)
        if (t.nullable) "$p?" else p
    }
    else -> "void"
}

private fun openIrSignature(parts: ArrayList<String>): String {
    val sb = StringBuilder()
    sb.append("[")
    for (i in 0 until parts.size()) {
        if (i > 0) sb.append(", ")
        sb.append(parts[i])
    }
    sb.append("]")
    return sb.toString()
}

// A direct function signature includes the receiver and hidden enum
// constructor parameters; a virtual declaration signature excludes both.
private fun openIrFunctionSignature(fn: FunSym, direct: Boolean): String {
    val d = fn.definition()
    val tps = funAllTypeParams(d)
    val parts = ArrayList<String>()
    if (direct) {
        val tv = d.thisVar
        if (tv != null && !d.isCtor) {
            val receiver = openIrType(tv.type, tps)
            parts.add(if (tv.type.isStruct()) "byref<$receiver>" else receiver)
        }
        if (d.isCtor && d.owner!!.isEnum) {
            parts.add("ref<String>")
            parts.add("i32")
        }
    }
    for (p in d.params) parts.add(openIrType(p.type, tps))
    return openIrSignature(parts)
}

// The stable KIR reference to the open definition selected for `fn`.
fun irFunctionRef(fn: FunSym): String {
    val d = fn.definition()
    return "${d.irName}${openIrFunctionSignature(d, true)}"
}

private fun irCallRef(fn: FunSym): String {
    val d = fn.definition()
    return "${d.irName}${irTypeArgs(fn.callTypeArgs())}${openIrFunctionSignature(d, true)}"
}

private fun irVirtualRef(fn: FunSym): String {
    val d = fn.definition()
    return "${d.name}${openIrFunctionSignature(d, false)}"
}

// The open signature of the virtual declaration `fn`, in its declaring class.
private fun irVirtualSig(fn: FunSym): String = openIrFunctionSignature(fn.definition(), false)

// The ancestor of `c` (or `c`) that declares the virtual method `fn`, with its type arguments. A call names it, so
// that it cannot be taken for a method with the same open signature declared further down.
private fun declaringAncestor(c: ClassSym, fn: FunSym): ClassSym {
    val base = irDeclaringClass(fn)
    var cur: ClassSym? = c
    while (cur != null) {
        if (cur.irBase() == base) return cur
        cur = cur.parent
    }
    return c
}

// The class that declares the virtual method `fn` (without type arguments).
private fun irDeclaringClass(fn: FunSym): String = fn.definition().owner!!.irBase()

private fun cellIrType(t: SemType): String =
    "ref<$cellClass<${irArrayInner(t)}>>"

class FnLowerer(
    val prog: Program,
    val fnSym: FunSym?,
    fnName: String,
    retIr: String,
    val lamBase: String,
    val lamCounter: SuffixCounter,
    val extraFns: ArrayList<IrFunction>,
    val enclosingTps: ArrayList<TypeParamSym>
) {
    private val irFn: IrFunction = IrFunction(fnName, retIr, false)
    private val retIrType: String = retIr
    private var curBlock: IrBlock? = null
    private var open: Boolean = false
    private val vars: HashMap<VarSym, String> = HashMap<VarSym, String>()
    private val names: HashSet<String> = HashSet<String>()
    // base -> the next `.N` suffix to try for it (all below are taken).
    private val nextSuffix: HashMap<String, SuffixCounter> = HashMap<String, SuffixCounter>()
    private val isVarReg: HashSet<String> = HashSet<String>()
    private val tempType: HashMap<String, String> = HashMap<String, String>()
    private val regTypes: HashMap<String, String> = HashMap<String, String>()
    private val freePool: HashMap<String, ArrayList<String>> = HashMap<String, ArrayList<String>>()
    private val live: ArrayList<String> = ArrayList<String>()
    private val nullsByType: HashMap<String, String> = HashMap<String, String>()
    private val loops: ArrayList<LoopTargets> = ArrayList<LoopTargets>()
    private val orderedBlocks: ArrayList<IrBlock> = ArrayList<IrBlock>()
    private val visitedBlocks: HashSet<String> = HashSet<String>()
    private var zeroRegName: String = ""
    private var enumNameParam: String = ""
    private var enumOrdinalParam: String = ""
    private var tempCounter: Int = 0
    private var labelCounter: Int = 0
    private var siteCounter: Int = 0
    private val sb: StringBuilder = StringBuilder()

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

    private fun addParam(base: String, irT: String): String {
        val n = uniqueName(base)
        irFn.params.add(IrReg(n, irT))
        regTypes[n] = irT
        isVarReg.add(n)
        return n
    }

    private fun addLocalReg(base: String, irT: String, isVar: Boolean): String {
        val n = uniqueName(base)
        irFn.locals.add(IrReg(n, irT))
        regTypes[n] = irT
        if (isVar) isVarReg.add(n)
        return n
    }

    private fun varReg(v: VarSym): String {
        val t = if (v.boxed) cellIrType(v.type) else if (v.isRef) byrefIr(v.type) else irTypeOf(v.type)
        if (t == "void") return ""
        val r = addLocalReg(v.name, t, true)
        vars[v] = r
        return r
    }

    private fun lookupVar(v: VarSym): String = vars[v] ?: ""

    private fun thisReg(): String = lookupVar(fnSym!!.thisVar!!)

    private fun temp(irT: String): String {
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

    private fun temp(t: SemType): String = temp(irTypeOf(t))

    private fun release(mark: Int) {
        while (live.size() > mark) {
            val r = live.pop()
            val irT = tempType[r]!!
            freePool[irT]!!.add(r)
        }
    }

    private fun nullReg(irT: String): String {
        val existing = nullsByType[irT]
        if (existing != null) return existing
        val r = addLocalReg("null", irT, true)
        nullsByType[irT] = r
        irFn.entryPrefix.add("%$r = const.null")
        return r
    }

    private fun zeroReg(): String {
        if (zeroRegName.isEmpty()) {
            // Read on paths the IR cannot see are dead (after a call that
            // returns Nothing), so it is written once up front: the verifier's
            // definite-assignment check covers non-null registers.
            zeroRegName = addLocalReg("zero", retIrType, true)
            irFn.entryPrefix.add("%$zeroRegName = default")
        }
        return zeroRegName
    }

    // --- Blocks & Emission ---

    private fun newBlock(prefix: String): IrBlock {
        val lbl = "$prefix.$labelCounter"
        labelCounter++
        val b = IrBlock(lbl)
        irFn.blocks.add(b)
        return b
    }

    private fun at(b: IrBlock) {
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

    private fun emit(line: String) {
        ensureOpen()
        curBlock!!.instrs.add(line)
    }

    private fun emitTerm(line: String) {
        if (!open) return
        val b = curBlock!!
        b.instrs.add(line)
        b.terminated = true
        open = false
    }

    private fun switchTo(b: IrBlock) {
        if (open) emitTerm("jmp ${b.label}")
        at(b)
    }

    private fun emitJmp(b: IrBlock) {
        emitTerm("jmp ${b.label}")
    }

    private fun emitBr(condReg: String, t: IrBlock, f: IrBlock) {
        emitTerm("br %$condReg, ${t.label}, ${f.label}")
    }

    private fun emitRet(reg: String) {
        if (!open) return
        if (reg.isEmpty()) emitTerm("ret")
        else emitTerm("ret %${coerce(reg, retIrType)}")
    }

    private fun eConst(dst: String, t: SemType, raw: Long) {
        when (t.kind) {
            SemTypeKind.Int ->
                emit("%$dst = const.i32 ${raw.toInt()}")
            SemTypeKind.Char -> eSizedConst(dst, "i32", "char", raw.toInt().toLong())
            SemTypeKind.Byte -> eSizedConst(dst, "i32", "i8", raw.toInt().toLong())
            SemTypeKind.Long ->
                emit("%$dst = const.i64 $raw")
            SemTypeKind.UByte -> eSizedConst(dst, "i32", "u8", raw.toInt().toLong())
            SemTypeKind.Short -> eSizedConst(dst, "i32", "i16", raw.toInt().toLong())
            SemTypeKind.UShort -> eSizedConst(dst, "i32", "u16", raw.toInt().toLong())
            SemTypeKind.UInt -> eSizedConst(dst, "i32", "u32", raw.toInt().toLong())
            SemTypeKind.ULong -> eSizedConst(dst, "i64", "u64", raw)
            SemTypeKind.Double ->
                emit("%$dst = const.f64 ${raw.toDouble()}")
            SemTypeKind.Boolean ->
                emit("%$dst = const.bool ${if (raw != 0L) "true" else "false"}")
            SemTypeKind.Param -> emit("%$dst = default")  // null for T?
            else -> {
                if (t.isRef()) {
                    val dt = regTypes[dst] ?: ""
                    // `default` gives null for a non-null type too: only for
                    // defaultValue<T>() of a non-null T (std collections
                    // clearing slots), whose result goes into fields and
                    // array elements (docs/ir.md "default").
                    if (irIsNonNullRef(dt)) emit("%$dst = default")
                    else emit("%$dst = const.null")
                }
            }
        }
    }

    // There are constants of i32 and i64 only: other widths convert one.
    private fun eSizedConst(dst: String, from: String, to: String, raw: Long) {
        val t = temp(from)
        emit("%$t = const.$from $raw")
        eUnary("$from.to.$to", dst, t)
    }

    private fun eMov(dst: String, src: String) {
        if (dst == src || dst.isEmpty() || src.isEmpty()) return
        sb.clear()
        sb.append("%").append(dst)
        if (isNullableReg(src) && irIsNonNullRef(regTypes[dst] ?: "")) sb.append(" = nonnull %")
        else sb.append(" = mov %")
        sb.append(src)
        emit(sb.toString())
    }

    // --- Nullability ---
    // Sema proves non-null-ness flow-sensitively (smart casts, null tests);
    // the IR verifier does not. Where a nullable register flows into a
    // non-null slot, a `nonnull` re-types it (and traps if Sema was wrong).

    private fun isNullableReg(r: String): Boolean {
        val t = regTypes[r] ?: return false
        return irIsNullable(t)
    }

    // True if register `r` is nullable and `want` is a non-null ref type.
    private fun needsNonNull(r: String, want: String): Boolean = isNullableReg(r) && irIsNonNullRef(want)

    // `r` re-typed as non-null: `r` itself if already non-null, else a new temp.
    private fun asNonNull(r: String): String {
        val t = regTypes[r] ?: return r
        if (!irIsNullable(t)) return r
        val d = temp(irNonNull(t))
        eUnary("nonnull", d, r)
        return d
    }

    // `r` made fit for a slot of IR type `want` (only nullability is adjusted).
    private fun coerce(r: String, want: String): String =
        if (needsNonNull(r, want)) asNonNull(r) else r

    private fun site(): String {
        val s = " !site $siteCounter"
        siteCounter++
        return s
    }

    private fun eUnary(op: String, dst: String, a: String) {
        sb.clear()
        sb.append("%").append(dst).append(" = ").append(op).append(" %").append(a)
        emit(sb.toString())
    }

    private fun eBinary(op: String, dst: String, a: String, b: String) {
        sb.clear()
        sb.append("%").append(dst).append(" = ").append(op).append(" %").append(a).append(", %").append(b)
        emit(sb.toString())
    }

    private fun eBinaryImm(op: String, dst: String, a: String, imm: String) {
        sb.clear()
        sb.append("%").append(dst).append(" = ").append(op).append(" %").append(a).append(", ").append(imm)
        emit(sb.toString())
    }

    private fun emitNullTest(r: String, isNull: IrBlock, notNull: IrBlock) {
        val c = temp("bool")
        eBinary("eq.ref", c, r, nullReg("ref?"))
        emitBr(c, isNull, notNull)
    }

    private fun emitNpe() {
        val t = temp("i32")
        eUnary("string.len", t, nullReg("ref<String?>"))
        open = false
    }

    // A `trap` terminator: raise a runtime error with `msg` and a kit stack
    // trace (docs/ir.md). For IR paths that cannot be taken.
    private fun emitTrap(msg: String) {
        emitTerm("trap ${encodeIrString(msg)}")
    }

    // dst = r cast to the narrower class type nt (a smart cast after `is`).
    private fun emitNarrowCast(dst: String, r: String, nt: String) {
        if (nt.startsWith("struct<")) {
            emitUnbox(dst, r, nt)
            return
        }
        val src = if (irIsNonNullRef(nt)) asNonNull(r) else r
        emit("%$dst = cast %$src, $nt")
    }

    // --- Integer conversions ---
    // `k` is the kind of the source register `r`. Narrow registers widen into
    // i32 (and unsigned ones into u32) by themselves.

    // `r`, of an unsigned 32- or 64-bit kind, as the signed type of its width.
    private fun asSigned(r: String, k: SemTypeKind): String {
        val from = opType(k)
        val to = if (k == SemTypeKind.ULong) "i64" else "i32"
        val t = temp(to)
        eUnary("$from.to.$to", t, r)
        return t
    }

    // The low 32 bits of the integer `r`, or the integer itself if narrower.
    private fun asI32(r: String, k: SemTypeKind): String {
        if (k == SemTypeKind.UInt) return asSigned(r, k)
        if (k == SemTypeKind.Long) {
            val t = temp("i32")
            eUnary("i64.to.i32", t, r)
            return t
        }
        if (k == SemTypeKind.ULong) {
            val low = temp("u32")
            eUnary("u64.to.u32", low, r)
            return asSigned(low, SemTypeKind.UInt)
        }
        return r
    }

    private fun emitNarrowTo(dst: String, r: String, k: SemTypeKind, to: SemTypeKind, ir: String) {
        if (k == to) eMov(dst, r)
        else eUnary("i32.to.$ir", dst, asI32(r, k))
    }

    private fun emitToUInt(dst: String, r: String, k: SemTypeKind) {
        if (k == SemTypeKind.Double) eUnary("f64.to.u32", dst, r)
        else if (k == SemTypeKind.ULong) eUnary("u64.to.u32", dst, r)
        else if (k == SemTypeKind.UInt || k == SemTypeKind.UByte || k == SemTypeKind.UShort) eMov(dst, r)
        else eUnary("i32.to.u32", dst, asI32(r, k))
    }

    // Unsigned sources zero-extend, signed ones sign-extend.
    private fun emitToLong(dst: String, r: String, k: SemTypeKind) {
        if (k == SemTypeKind.Double) eUnary("f64.to.i64", dst, r)
        else if (k == SemTypeKind.ULong) eUnary("u64.to.i64", dst, r)
        else if (k == SemTypeKind.Long) eMov(dst, r)
        else if (k == SemTypeKind.UInt) eUnary("u32.to.i64", dst, r)
        else eUnary("i32.to.i64", dst, r)
    }

    private fun emitToULong(dst: String, r: String, k: SemTypeKind) {
        if (k == SemTypeKind.Double) eUnary("f64.to.u64", dst, r)
        else if (k == SemTypeKind.ULong) eMov(dst, r)
        else if (k == SemTypeKind.UInt || k == SemTypeKind.UByte || k == SemTypeKind.UShort)
            eUnary("u32.to.u64", dst, r)
        else {
            val wide = temp("i64")
            emitToLong(wide, r, k)
            eUnary("i64.to.u64", dst, wide)
        }
    }

    private fun formatArgList(regs: ArrayList<String>): String {
        val sb = StringBuilder()
        for (i in 0 until regs.size()) {
            if (i > 0) sb.append(", ")
            sb.append("%")
            sb.append(regs[i])
        }
        return sb.toString()
    }

    // Re-types nullable arguments that go to non-null parameters (Sema proved
    // them non-null). A receiver before the declared parameters is the
    // non-null `this` of a direct method call.
    private fun coerceArgs(fn: FunSym, regs: ArrayList<String>, receiverMayBeNull: Boolean) {
        val off = regs.size() - fn.params.size()
        for (i in 0 until regs.size()) {
            if (!isNullableReg(regs[i])) continue
            if (i < off) {
                if (!receiverMayBeNull) regs[i] = asNonNull(regs[i])
            } else if (!fn.params[i - off].type.nullable) {
                regs[i] = asNonNull(regs[i])
            }
        }
    }

    private fun emitCall(fn: FunSym, dst: String, regs: ArrayList<String>) {
        val rIr = irTypeOf(fn.ret!!)
        val d = if (rIr != "void") dst else ""
        val prefix = if (!d.isEmpty()) "%$d = " else ""
        coerceArgs(fn, regs, false)
        emit("${prefix}call ${irCallRef(fn)}(${formatArgList(regs)})${site()}")
        if (fn.ret!!.isNothing()) {
            emitRet(if (retIrType == "void") "" else zeroReg())
        }
    }

    // The interface listing `fn`'s slot; others may use the same slot name for
    // other parameter types.
    private fun findIfaceSlotOwner(iface: ClassSym, fn: FunSym): ClassSym {
        val own = iface.vtableByName[fn.slotName]
        if (own != null && sameParams(own.decl, fn)) return iface
        for (si in iface.allInterfaces) {
            val s = si.vtableByName[fn.slotName]
            if (s != null && sameParams(s.decl, fn)) return si
        }
        return iface
    }

    private fun emitMethodCall(
        dispatchCls: ClassSym?, fn: FunSym, isSuper: Boolean,
        dst: String, regs: ArrayList<String>
    ) {
        if (isSuper || dispatchCls == null) {
            emitCall(fn, dst, regs)
            return
        }
        val rIr = irTypeOf(fn.ret!!)
        val d = if (rIr != "void") dst else ""
        val prefix = if (!d.isEmpty()) "%$d = " else ""
        // An interface has Any's methods without listing them.
        val any = prog.anyClass
        if (dispatchCls.isInterface && any != null && fn.owner === any) {
            emitMethodCall(any, fn, isSuper, dst, regs)
            return
        }
        // A class has no slot for a method it only gets from an interface; a subclass may still override it.
        val owner = fn.owner!!
        val inherited = owner.isInterface && fn.ownTypeParams.isEmpty()
        if (dispatchCls.isInterface || inherited) {
            val slotOwner = findIfaceSlotOwner(if (dispatchCls.isInterface) dispatchCls else owner, fn)
            coerceArgs(fn, regs, true)
            emit("${prefix}call.iface ${classIrRef(slotOwner)}::${irVirtualRef(fn)}(${formatArgList(regs)})${site()}")
            if (fn.ret!!.isNothing()) emitRet(if (retIrType == "void") "" else zeroReg())
            return
        }
        val slot = dispatchCls.vtableByName[fn.slotName]
        if (slot != null) {
            if (dispatchCls.isInheritable()) {
                coerceArgs(fn, regs, true)
                val at = classIrRef(declaringAncestor(dispatchCls, slot.decl))
                emit("${prefix}call.virt ${at}::${irVirtualRef(slot.decl)}(${formatArgList(regs)})${site()}")
                if (fn.ret!!.isNothing()) emitRet(if (retIrType == "void") "" else zeroReg())
                return
            }
            emitCall(slot.impl, dst, regs)
            return
        }
        emitCall(fn, dst, regs)
    }


    // A byref to the struct value `e`: to where it is stored, if that can be
    // written through or `forCall` is false and it cannot change anyway, else
    // to a copy (a method must not write a `val`).
    private fun structAddr(e: Expr, forCall: Boolean): String {
        if (e is NameExpr) {
            val sym = e.sym
            // (A smart cast from `Any` gives a copy.)
            if (sym != null && sym.type.isStruct()) {
                val r = lookupVar(sym)
                if (sym.isRef) return r
                if (sym.boxed) {  // the struct lives in the cell
                    val d = temp(byrefIr(e.type))
                    emit("%$d = ref.field %$r, $cellClass<${irArrayInner(sym.type)}>::v")
                    return d
                }
                return refLocal(r, e.type, forCall && sym.isVal)
            }
            val prop = e.prop
            if (prop != null && stableField(prop, forCall)) return refField(thisReg(), prop)
        }
        if (e is ThisExpr) return lookupVar(e.sym!!)
        if (e is MemberExpr) {
            val q = e.qualified
            if (q != null) return structAddr(q, forCall)
            val prop = e.prop
            if (prop != null && !e.safe && stableField(prop, forCall))
                return refField(lowerReceiver(e.receiver, forCall), prop)
        }
        if (e is IndexExpr && e.getFn == null) {
            val t = e.target.type
            if (t is ArrayType && t.arrayKind == ArrayKind.Mutable) {
                val arr = lowerLhs(e.target, e.index)
                val idx = lower(e.index)
                val d = temp(byrefIr(e.type))
                eBinary("ref.elem", d, arr, idx)
                return d
            }
        }
        if (e is MemberCallExpr && e.builtin == Builtin.StructView) {
            val arr = lowerLhs(e.receiver, e.args[0])
            val off = lower(e.args[0])
            val d = temp(byrefIr(e.type))
            eBinary("ref.view", d, arr, off)
            return d
        }
        val v = lower(e)
        return refLocal(v, e.type, isVarReg.contains(v))
    }

    // Whether a byref to property `p` is as good as a copy: a `var`, or a
    // struct's `val` field that is only read. (A class's `readonly` field has
    // no byref.)
    private fun stableField(p: PropSym, forCall: Boolean): Boolean = !p.isVal || (p.owner.isStruct() && !forCall)

    private fun refLocal(reg: String, t: SemType, copy: Boolean): String {
        var r = reg
        if (copy) {
            r = temp(t)
            eMov(r, reg)
        }
        val d = temp(byrefIr(t))
        eUnary("ref.local", d, r)
        return d
    }

    private fun refField(obj: String, p: PropSym): String {
        val d = temp(byrefIr(p.type!!))
        emit("%$d = ref.field %$obj, ${classIrRef(p.owner)}::${p.name}")
        return d
    }

    // The receiver of a member of `e`: a byref for a struct.
    private fun lowerReceiver(e: Expr, forCall: Boolean): String =
        if (e.type.isStruct()) structAddr(e, forCall) else lower(e)

    private fun emitFieldLoad(dst: String, obj: String, p: PropSym) {
        val suf = storageSuffixOf(p.type!!)
        if (p.owner.isStruct()) {
            val f = refField(obj, p)
            emit("%$dst = ref.load.$suf %$f")
            return
        }
        if (p.isLateinit()) {
            val raw = temp(irTypeOf(prog.types.nullable(p.type!!)))
            emit("%$raw = field.load.$suf %$obj, ${classIrRef(p.owner)}::${p.name}")
            eMov(dst, asNonNull(raw))
            return
        }
        emit("%$dst = field.load.$suf %$obj, ${classIrRef(p.owner)}::${p.name}")
    }

    private fun emitFieldStore(obj: String, p: PropSym, v: String) {
        val st = irTypeOf(p.type!!)
        val suf = storageSuffixOf(p.type!!)
        if (p.owner.isStruct()) {
            val f = refField(obj, p)
            emit("ref.store.$suf %$f, %$v")
            return
        }
        emit("field.store.$suf %$obj, ${classIrRef(p.owner)}::${p.name}, %${coerce(v, st)}")
    }

    private fun emitCellLoad(dst: String, cellReg: String, t: SemType) {
        if (dst.isEmpty()) return
        val suf = storageSuffixOf(t)
        emit("%$dst = field.load.$suf %$cellReg, $cellClass<${irArrayInner(t)}>::v")
    }

    private fun emitCellStore(cellReg: String, t: SemType, v: String) {
        val suf = storageSuffixOf(t)
        val cv = coerce(v, irTypeOf(t))
        emit("field.store.$suf %$cellReg, $cellClass<${irArrayInner(t)}>::v, %$cv")
    }

    private fun emitGlobalLoad(dst: String, g: GlobalSym) {
        val suf = storageSuffix(irTypeOf(g.type!!))
        emit("%$dst = global.load.$suf ${g.ir()}")
    }

    private fun emitGlobalStore(g: GlobalSym, v: String) {
        val st = irTypeOf(g.type!!)
        val suf = storageSuffix(st)
        emit("global.store.$suf ${g.ir()}, %${coerce(v, st)}")
    }

    private fun emitArrayLoad(dst: String, arr: String, idx: String, imm: String?, elem: SemType) {
        val suf = storageSuffixOf(elem)
        if (imm != null) eBinaryImm("array.load.$suf", dst, arr, imm)
        else eBinary("array.load.$suf", dst, arr, idx)
    }

    private fun isArrayMethod(b: Builtin): Boolean =
        b == Builtin.ArrayFreeze || b == Builtin.ArrayToImmutable || b == Builtin.ArrayToArray

    // `d` = the mutable array `arr`, made immutable in place.
    private fun emitFreeze(d: String, arr: String, elem: SemType) {
        val immutableIr = irArrayOf(elem, ArrayKind.Immutable)
        // array.freeze needs exactly that register type.
        val direct = irNonNull(regTypes[d] ?: "") == immutableIr
        val out = if (direct) d else temp(immutableIr)
        eUnary("array.freeze", out, arr)
        if (!direct) eMov(d, out)
    }

    // A fresh mutable array with the elements of `src`.
    private fun emitArrayCopy(src: String, elem: SemType): String {
        val suf = storageSuffixOf(elem)
        val len = temp("i32")
        eUnary("array.len", len, src)
        val arr = temp(irArrayOf(elem, ArrayKind.Mutable))
        emit("%$arr = array.new.$suf %$len${site()}")
        val i = temp("i32")
        emit("%$i = const.i32 0")
        val test = newBlock("copy")
        val body = newBlock("copybody")
        val exit = newBlock("copyend")
        switchTo(test)
        val cmp = temp("bool")
        eBinary("lt.i32", cmp, i, len)
        emitBr(cmp, body, exit)
        switchTo(body)
        val x = temp(irTypeOf(elem))
        emitArrayLoad(x, src, i, null, elem)
        emit("array.store.$suf %$arr, %$i, %${coerce(x, irTypeOf(elem))}")
        eBinaryImm("add.i32", i, i, "1")
        emitJmp(test)
        switchTo(exit)
        return arr
    }

    // unsafeFreeze(), toImmutableArray() and toArray() on the array in `r`.
    private fun emitArrayMethod(mc: MemberCallExpr, r: String, dst: String) {
        // The receiver may be nullable here (`a?.toArray()`); `src` is not.
        val from = mc.receiver.type as ArrayType
        val elem = from.elem
        val src = asNonNull(r)
        val d = if (!dst.isEmpty()) dst else temp(mc.type)
        if (mc.builtin == Builtin.ArrayFreeze) {
            emitFreeze(d, src, elem)
        } else if (mc.builtin == Builtin.ArrayToArray) {
            eMov(d, emitArrayCopy(src, elem))
        } else if (from.arrayKind == ArrayKind.Immutable) {
            eMov(d, src)
        } else if (from.arrayKind == ArrayKind.Mutable) {
            emitFreeze(d, emitArrayCopy(src, elem), elem)
        } else {
            // A read-only view of an immutable array needs no copy.
            val immutableIr = irArrayOf(elem, ArrayKind.Immutable)
            val same = newBlock("immsame")
            val copy = newBlock("immcopy")
            val done = newBlock("immdone")
            val ok = temp("bool")
            emit("%$ok = is.type %$src, $immutableIr")
            emitBr(ok, same, copy)
            switchTo(same)
            val cast = temp(immutableIr)
            emit("%$cast = cast %$src, $immutableIr")
            eMov(d, cast)
            emitJmp(done)
            switchTo(copy)
            emitFreeze(d, emitArrayCopy(src, elem), elem)
            emitJmp(done)
            switchTo(done)
        }
    }

    // --- Public entry points ---

    private fun finalize(): IrFunction {
        for (b in irFn.blocks) {
            if (!visitedBlocks.contains(b.label)) orderedBlocks.add(b)
        }
        irFn.blocks.clear()
        for (b in orderedBlocks) {
            if (!b.terminated) {
                if (retIrType == "void") b.instrs.add("ret")
                else b.instrs.add("ret %${zeroReg()}")
                b.terminated = true
            }
            irFn.blocks.add(b)
        }
        return irFn
    }

    fun runInit(globals: ArrayList<GlobalSym>): IrFunction {
        val entry = IrBlock("entry")
        irFn.blocks.add(entry)
        at(entry)
        for (g in globals) {
            val mark = live.size()
            val eo = g.enumOwner
            if (eo != null && !g.isEnumEntriesArray) {
                val ed = eo.decl.enumEntries[g.enumOrdinal]
                if (anyNothing(ed.args)) {
                    genUntilNothing(ed.args)
                } else {
                    val nameR = temp("ref<String>")
                    emit("%$nameR = const.str ${encodeIrString(ed.name)}")
                    val ordR = temp("i32")
                    emit("%$ordR = const.i32 ${g.enumOrdinal}")
                    val regs = ArrayList<String>()
                    regs.add(nameR)
                    regs.add(ordR)
                    val aRegs = lowerArgs(ed.args, eo.ctor!!)
                    regs.addAll(aRegs)
                    val obj = temp(eo.type)
                    emitCall(eo.ctor!!, obj, regs)
                    emitGlobalStore(g, obj)
                }
            } else if (eo != null && g.isEnumEntriesArray) {
                val lenR = temp("i32")
                emit("%$lenR = const.i32 ${eo.enumEntries.size()}")
                val arr = temp(g.type!!)
                emit("%$arr = array.new.ref %$lenR${site()}")
                val elem = temp(eo.type)
                for (i in 0 until eo.enumEntries.size()) {
                    emitGlobalLoad(elem, eo.enumEntries[i])
                    emit("array.store.ref %$arr, $i, %$elem")
                }
                emitGlobalStore(g, arr)
            } else {
                val initE = g.decl!!.init
                if (initE.type.isNothing()) {
                    gen(initE, "")
                } else {
                    val v = lower(initE, irTypeOf(g.type!!))
                    emitGlobalStore(g, v)
                }
            }
            release(mark)
        }
        if (open) emitRet("")
        return finalize()
    }

    fun run(): IrFunction {
        val fn = fnSym!!
        val tv = fn.thisVar
        if (tv != null && !fn.isCtor) {
            vars[tv] = addParam("this", if (tv.type.isStruct()) byrefIr(tv.type) else irTypeOf(tv.type))
        }
        if (fn.isCtor && fn.owner!!.isEnum) {
            enumNameParam = addParam("name", "ref<String>")
            enumOrdinalParam = addParam("ordinal", "i32")
        }
        for (p in fn.params) {
            vars[p] = addParam(p.name, irTypeOf(p.type))
        }
        val entry = IrBlock("entry")
        irFn.blocks.add(entry)
        at(entry)

        if (fn.isCtor) {
            lowerCtor()
        } else if (fn.isInitBody) {
            lowerInitBody(thisReg())
            emitRet("")
        } else {
            val decl = fn.decl!!
            if (decl.exprBody) {
                val mark = live.size()
                if (retIrType != "void") {
                    val r = lower(decl.body!!, retIrType)
                    emitRet(r)
                } else {
                    gen(decl.body!!, "")
                    emitRet("")
                }
                release(mark)
            } else {
                genBlock(decl.body as BlockExpr, "")
                if (open) emitRet(if (retIrType == "void") "" else zeroReg())
            }
        }
        return finalize()
    }

    fun runLambda(lam: LambdaExpr): IrFunction {
        irFn.typeParams = irTypeParamsText(enclosingTps, 0)
        val envReg = addParam("env", "ref")
        for (p in lam.paramSyms) {
            val pname = if (p.name == "_") "p" else p.name
            vars[p] = addParam(pname, irTypeOf(p.type))
        }
        val capRegs = ArrayList<String>()
        for (i in 0 until lam.captures.size()) {
            val cap = lam.captures[i]
            val capIr = if (cap.boxed) cellIrType(cap.type) else irTypeOf(cap.type)
            irFn.captures.add(capIr)
            val r = addLocalReg(cap.name, capIr, true)
            vars[cap] = r
            capRegs.add(r)
        }
        val entry = IrBlock("entry")
        irFn.blocks.add(entry)
        at(entry)
        for (i in 0 until capRegs.size()) {
            emit("%${capRegs[i]} = closure.cap %$envReg, $i")
        }
        if (retIrType == "void") {
            genBlock(lam.body, "")
            if (open) emitRet("")
        } else {
            val r = lower(lam.body, retIrType)
            if (open) emitRet(if (r.isEmpty()) zeroReg() else r)
        }
        return finalize()
    }

    // --- Expressions ---

    private fun need(dst: String, t: SemType): String = if (!dst.isEmpty()) dst else temp(t)

    private fun lower(e: Expr): String {
        if (!e.type.hasValue()) {
            gen(e, "")
            return ""
        }
        if (e is NameExpr && e.unboxed == null) {
            val sym = e.sym
            if (sym != null && !sym.boxed && !sym.isRef) {
                val r = lookupVar(sym)
                val nt = irTypeOf(e.type)
                val st = irTypeOf(sym.type)
                if (nt == st) return r
                if (nt == irNonNull(st)) return asNonNull(r)  // smart cast T? -> T
                val t = temp(nt)
                emitNarrowCast(t, r, nt)
                return t
            }
        }
        if (e is ThisExpr && !e.type.isStruct() && e.unboxed == null) return lookupVar(e.sym!!)
        if (e is NullLitExpr) return nullReg("ref?")
        if (e is NotNullExpr && isPlainNullableRef(e.operand)) {
            val v = lower(e.operand)
            return asNonNull(v)
        }
        val t = temp(e.type)
        gen(e, t)
        return t
    }

    private fun lower(e: Expr, wantIr: String): String {
        if (e.type.isKind(SemTypeKind.Null) && (wantIr.startsWith("ref") || irIsParam(wantIr))) {
            if (e is NullLitExpr) return nullReg(wantIr)
            val t = temp(wantIr)
            gen(e, t)
            return t
        }
        return coerce(lower(e), wantIr)
    }

    private fun lowerOperands(es: ArrayList<Expr>, want: ArrayList<String>?): ArrayList<String> {
        val n = es.size()
        val laterMut = Array<Boolean>(n)
        var i = n - 1
        while (i > 0) {
            laterMut[i - 1] = laterMut[i] || es[i].mutates
            i--
        }
        val regs = ArrayList<String>()
        for (k in 0 until n) {
            var r = if (want == null) lower(es[k]) else lower(es[k], want[k])
            if (laterMut[k] && isVarReg.contains(r)) {
                val t = temp(es[k].type)
                eMov(t, r)
                r = t
            }
            regs.add(r)
        }
        return regs
    }

    private fun lowerArgs(args: ArrayList<Expr>, fn: FunSym): ArrayList<String> {
        val want = ArrayList<String>()
        for (i in 0 until args.size()) want.add(irTypeOf(fn.params[i].type))
        return lowerOperands(args, want)
    }

    private fun anyNothing(es: ArrayList<Expr>): Boolean {
        for (e in es) if (e.type.isNothing()) return true
        return false
    }

    private fun genUntilNothing(es: ArrayList<Expr>) {
        for (e in es) {
            gen(e, "")
            if (e.type.isNothing()) return
        }
    }

    private fun lowerLhs(lhs: Expr, rhs: Expr): String {
        var a = lower(lhs)
        if (rhs.mutates && isVarReg.contains(a)) {
            val t = temp(lhs.type)
            eMov(t, a)
            a = t
        }
        return a
    }

    // `dst` = the struct value of `e`, boxed (docs/language.md "Structs").
    private fun genBox(e: Expr, dst: String) {
        val boxed = e.type
        val t = e.unboxed!!
        e.type = t
        e.unboxed = null
        val v = lower(e)
        e.type = boxed
        e.unboxed = t
        if (dst.isEmpty()) return
        val box = boxClassName(irTypeOf(t))
        val obj = temp("ref<$box>")
        emit("%$obj = new $box${site()}")
        emit("field.store.t %$obj, $box::value, %$v")
        eMov(dst, obj)
    }

    // The struct of IR type `nt` in the box `r`.
    private fun emitUnbox(dst: String, r: String, nt: String) {
        val box = boxClassName(nt)
        val src = asNonNull(r)
        val obj = temp("ref<$box>")
        emit("%$obj = cast %$src, ref<$box>")
        emit("%$dst = field.load.t %$obj, $box::value")
    }

    private fun gen(e: Expr, dstIn: String) {
        if (e.unboxed != null) {
            genBox(e, dstIn)
            return
        }
        var dst = if (e.type.hasValue()) dstIn else ""
        // A discarded `lateinit` read still checks.
        if (dst.isEmpty() && e.type.hasValue() && isLateinitRead(e)) dst = temp(e.type)
        when (e) {
            is IntLitExpr -> if (!dst.isEmpty()) {
                if (e.type.isKind(SemTypeKind.Double)) emit("%$dst = const.f64 ${e.signedValue().toDouble()}")
                else eConst(dst, e.type, e.signedValue())
            }
            is DoubleLitExpr -> if (!dst.isEmpty()) emit("%$dst = const.f64 ${e.value}")
            is BoolLitExpr -> if (!dst.isEmpty()) eConst(dst, e.type, if (e.value) 1L else 0L)
            is CharLitExpr -> if (!dst.isEmpty()) eConst(dst, e.type, e.value.toLong())
            is StringLitExpr -> if (!dst.isEmpty()) emit("%$dst = const.str ${encodeIrString(e.value)}")
            is NullLitExpr -> if (!dst.isEmpty()) emit("%$dst = const.null")
            is TemplateExpr -> gen(e.concat!!, dst)
            is ThisExpr -> if (!dst.isEmpty()) {
                if (e.type.isStruct()) emit("%$dst = ref.load.t %${lookupVar(e.sym!!)}")
                else eMov(dst, lookupVar(e.sym!!))
            }
            is SuperExpr -> {}
            is NameExpr -> if (!dst.isEmpty()) {
                val sym = e.sym
                val prop = e.prop
                if (sym != null) {
                    if (sym.isRef) {
                        emit("%$dst = ref.load.t %${lookupVar(sym)}")
                    } else if (sym.boxed) {
                        val cr = lookupVar(sym)
                        val nt = irTypeOf(e.type)
                        val st = irTypeOf(sym.type)
                        if (nt == st) {
                            emitCellLoad(dst, cr, sym.type)
                        } else {
                            val tmp = temp(st)
                            emitCellLoad(tmp, cr, sym.type)
                            if (nt == irNonNull(st)) eMov(dst, tmp)
                            else emitNarrowCast(dst, tmp, nt)
                        }
                    } else {
                        val r = lookupVar(sym)
                        val nt = irTypeOf(e.type)
                        val st = irTypeOf(sym.type)
                        if (nt == st || nt == irNonNull(st)) eMov(dst, r)
                        else emitNarrowCast(dst, r, nt)
                    }
                } else if (prop != null) {
                    emitFieldLoad(dst, thisReg(), prop)
                } else {
                    emitGlobalLoad(dst, e.global!!)
                }
            }
            is LambdaExpr -> genLambda(e, dst)
            is InvokeExpr -> genInvoke(e, dst)
            is UnaryExpr -> genUnary(e, dst)
            is BinaryExpr -> genBinary(e, dst)
            is IncDecExpr -> genIncDec(e, dst)
            is CallExpr -> genCall(e, dst)
            is MemberCallExpr -> genMemberCall(e, dst)
            is MemberExpr -> genMember(e, dst)
            is TupleExpr -> gen(e.ctorCall!!, dst)
            is IndexExpr -> genIndex(e, dst)
            is NotNullExpr -> genNotNull(e, dst)
            is ElvisExpr -> genElvis(e, dst)
            is IsExpr -> genIs(e, dst)
            is CastExpr -> genCast(e, dst)
            is RangeExpr -> {}
            is IfExpr -> genIf(e, dst)
            is WhenExpr -> genWhen(e, dst)
            is BlockExpr -> genBlock(e, dst)
            is ReturnExpr -> {
                val rv = e.value
                if (rv != null && retIrType != "void") {
                    val v = lower(rv, retIrType)
                    emitRet(v)
                } else {
                    if (rv != null) gen(rv, "")
                    emitRet("")
                }
            }
            is BreakExpr -> emitJmp(loops.last().brk)
            is ContinueExpr -> emitJmp(loops.last().cont)
        }
    }

    private fun genUnary(u: UnaryExpr, dst: String) {
        if (u.type.isNothing()) {
            gen(u.operand, "")
            return
        }
        if (u.op == UnaryOp.Plus) {
            gen(u.operand, dst)
            return
        }
        val a = lower(u.operand)
        val d = need(dst, u.type)
        if (u.op == UnaryOp.Not) {
            eUnary("not", d, a)
            return
        }
        when (u.type.kind) {
            SemTypeKind.Int -> eUnary("neg.i32", d, a)
            SemTypeKind.Long -> eUnary("neg.i64", d, a)
            else -> eUnary("neg.f64", d, a)
        }
    }

    private fun emitBinop(op: String, dst: String, a: String, rhs: Expr) {
        val imm = literalImmStr(rhs)
        if (imm != null) {
            eBinaryImm(op, dst, a, imm)
            return
        }
        val b = lower(rhs)
        eBinary(op, dst, a, b)
    }

    private fun genBoolViaBranches(e: Expr, dst: String) {
        val t = newBlock("true")
        val f = newBlock("false")
        val join = newBlock("bool")
        lowerCond(e, t, f)
        switchTo(t)
        if (!dst.isEmpty()) eConst(dst, e.type, 1L)
        emitJmp(join)
        switchTo(f)
        if (!dst.isEmpty()) eConst(dst, e.type, 0L)
        emitJmp(join)
        switchTo(join)
    }

    private fun genBinary(b: BinaryExpr, dst: String) {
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
            genUntilNothing(ops)
            return
        }
        if (b.op == BinaryOp.AndAnd || b.op == BinaryOp.OrOr || b.op == BinaryOp.In || b.op == BinaryOp.NotIn) {
            genBoolViaBranches(b, dst)
            return
        }
        if (b.op == BinaryOp.Add && b.lhs.type.isKind(SemTypeKind.String)) {
            val a = lowerLhs(b.lhs, b.rhs)
            val r = lower(b.rhs)
            val regs = ArrayList<String>()
            regs.add(a)
            regs.add(r)
            emitCall(prog.stringPlusFn!!, dst, regs)
            return
        }
        if ((b.op == BinaryOp.Eq || b.op == BinaryOp.Ne) && b.lhs.type.isParam() && b.rhs.type.isParam()) {
            // As the type argument defines ==: by value, String content, else identity.
            val a = lowerLhs(b.lhs, b.rhs)
            val r = lower(b.rhs)
            val d = need(dst, b.type)
            emit("%$d = call.t Any::equals[ref<Any>](%$a, %$r)${site()}")
            if (b.op == BinaryOp.Ne) eUnary("not", d, d)
            return
        }
        if (b.lhs.type.isStruct()) {  // `==` / `!=`
            val a = lowerLhs(b.lhs, b.rhs)
            val r = lower(b.rhs)
            val d = need(dst, b.type)
            emit("%$d = call.t Any::equals[ref<Any>](%$a, %$r)${site()}")
            if (b.op == BinaryOp.Ne) eUnary("not", d, d)
            return
        }
        if (b.lhs.type.isRef()) {
            val a = lowerLhs(b.lhs, b.rhs)
            val r = lower(b.rhs)
            val q = b.equality
            if (q != null) {
                val d = need(dst, b.type)
                genEquals(a, r, q, d)
                if (b.op == BinaryOp.Ne) eUnary("not", d, d)
                return
            }
            val eq = b.op == BinaryOp.Eq || b.op == BinaryOp.Identical
            val strEq = (b.op == BinaryOp.Eq || b.op == BinaryOp.Ne) &&
                b.lhs.type.isKind(SemTypeKind.String) && b.rhs.type.isKind(SemTypeKind.String) &&
                prog.stringEqualsFn != null
            if (strEq) {
                val d = need(dst, b.type)
                val regs = ArrayList<String>()
                regs.add(a)
                regs.add(r)
                emitCall(prog.stringEqualsFn!!, d, regs)
                if (b.op == BinaryOp.Ne) eUnary("not", d, d)
                return
            }
            eBinary(if (eq) "eq.ref" else "ne.ref", need(dst, b.type), a, r)
            return
        }
        val a = lowerLhs(b.lhs, b.rhs)
        emitBinop(arithOpName(b.op, b.lhs.type.kind), need(dst, b.type), a, b.rhs)
    }

    // `d = a == r` as `q` says: the same reference is equal, a null on one side
    // is not, else `a.equals(r)`.
    private fun genEquals(a: String, r: String, q: Equality, d: String) {
        val fn = q.fn
        if (fn == null) {
            val regs = ArrayList<String>()
            regs.add(a)
            regs.add(r)
            emitCall(prog.anyEqualsFn!!, d, regs)
            return
        }
        val differ = newBlock("eqdiffer")
        val lhsSet = newBlock("eqlhs")
        val rhsSet = newBlock("eqrhs")
        val no = newBlock("eqfalse")
        val end = newBlock("eqdone")
        eBinary("eq.ref", d, a, r)
        emitBr(d, end, differ)
        switchTo(differ)
        emitNullTest(a, no, lhsSet)
        switchTo(lhsSet)
        emitNullTest(r, no, rhsSet)
        switchTo(rhsSet)
        var other = r
        if (q.test) {
            val target = irNonNull(irTypeOf(fn.params[0].type))
            val isIt = temp("bool")
            emit("%$isIt = is.type %$r, $target")
            val typed = newBlock("eqtyped")
            emitBr(isIt, typed, no)
            switchTo(typed)
            other = temp(prog.types.nullable(fn.params[0].type))
            emit("%$other = cast %$r, $target")
        }
        val regs = ArrayList<String>()
        regs.add(asNonNull(a))
        regs.add(other)
        emitMethodCall(q.cls, fn, false, d, regs)
        emitJmp(end)
        switchTo(no)
        eConst(d, prog.types.boolT, 0L)
        emitJmp(end)
        switchTo(end)
    }

    // --- LValues ---

    private fun stable(r: String, t: SemType, mutated: Boolean): String {
        if (!mutated || !isVarReg.contains(r)) return r
        val c = temp(t)
        eMov(c, r)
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
                val r = lookupVar(sym)
                if (sym.isRef) return RefLVal(sym.type, r)
                return if (sym.boxed) CellLVal(sym.type, r) else LocalLVal(sym.type, r)
            }
            val prop = target.prop
            if (prop != null) return FieldLVal(target.type, thisReg(), prop)
            val g = target.global!!
            return GlobalLVal(g.type!!, g)
        }
        if (target is MemberExpr) {
            val obj = if (target.receiver.type.isStruct()) structAddr(target.receiver, false)
                      else stable(lower(target.receiver), target.receiver.type, laterMut)
            return FieldLVal(target.type, obj, target.prop!!)
        }
        val x = target as IndexExpr
        val sf = x.setFn
        if (sf != null) {
            val obj = stable(lower(x.target), x.target.type, laterMut || x.index.mutates)
            val idx = stable(lower(x.index, irTypeOf(sf.params[0].type)), x.index.type, laterMut)
            return IndexedLVal(x.type, obj, idx, x.getFn, sf, x.dispatchOwner)
        }
        val arr = stable(lower(x.target), x.target.type, laterMut || x.index.mutates)
        val imm = literalImmStr(x.index)
        val idx = if (imm == null) stable(lower(x.index), x.index.type, laterMut) else ""
        return ElemLVal(x.type, arr, idx, imm)
    }

    private fun loadLVal(lv: LVal, dst: String) {
        when (lv) {
            is LocalLVal -> eMov(dst, lv.reg)
            is RefLVal -> emit("%$dst = ref.load.t %${lv.reg}")
            is CellLVal -> emitCellLoad(dst, lv.cell, lv.type)
            is FieldLVal -> emitFieldLoad(dst, lv.obj, lv.prop)
            is GlobalLVal -> emitGlobalLoad(dst, lv.global)
            is ElemLVal -> emitArrayLoad(dst, lv.arr, lv.idx, lv.imm, lv.type)
            is IndexedLVal -> {
                val regs = ArrayList<String>()
                regs.add(lv.obj)
                regs.add(lv.idx)
                emitMethodCall(lv.dispatchOwner, lv.getFn!!, false, dst, regs)
            }
        }
    }

    private fun storeLVal(lv: LVal, v: String) {
        when (lv) {
            is LocalLVal -> eMov(lv.reg, v)
            is RefLVal -> emit("ref.store.t %${lv.reg}, %$v")
            is CellLVal -> emitCellStore(lv.cell, lv.type, v)
            is FieldLVal -> emitFieldStore(lv.obj, lv.prop, v)
            is GlobalLVal -> emitGlobalStore(lv.global, v)
            is ElemLVal -> {
                val st = irTypeOf(lv.type)
                val suf = storageSuffixOf(lv.type)
                val cv = coerce(v, st)
                val im = lv.imm
                if (im != null) emit("array.store.$suf %${lv.arr}, $im, %$cv")
                else emit("array.store.$suf %${lv.arr}, %${lv.idx}, %$cv")
            }
            is IndexedLVal -> {
                val regs = ArrayList<String>()
                regs.add(lv.obj)
                regs.add(lv.idx)
                regs.add(v)
                emitMethodCall(lv.dispatchOwner, lv.setFn, false, "", regs)
            }
        }
    }

    private fun emitIncDecResult(dst: String, t: SemType, op: String, value: String, one: String) {
        if (t.isKind(SemTypeKind.Char)) {
            val wide = temp("i32")
            eBinaryImm(op, wide, value, one)
            eUnary("i32.to.char", dst, wide)
        } else {
            eBinaryImm(op, dst, value, one)
        }
    }

    private fun genIncDec(e: IncDecExpr, dst: String) {
        if (e.type.isNothing()) {
            gen(e.target, "")
            return
        }
        val t = e.type
        val op = arithOpName(if (e.increment) BinaryOp.Add else BinaryOp.Sub, t.kind)
        val one = if (t.isKind(SemTypeKind.Double)) "1.0" else "1"
        val tgt = e.target
        if (tgt is NameExpr && tgt.sym != null && !tgt.sym!!.boxed) {
            val r = lookupVar(tgt.sym!!)
            if (!e.prefix) eMov(dst, r)
            emitIncDecResult(r, t, op, r, one)
            if (e.prefix) eMov(dst, r)
            return
        }
        val lv = evalLVal(tgt, null)
        val old = temp(t)
        loadLVal(lv, old)
        val nw = temp(t)
        emitIncDecResult(nw, t, op, old, one)
        storeLVal(lv, nw)
        eMov(dst, if (e.prefix) nw else old)
    }

    // --- Closures, Calls & Builtins ---

    private fun genLambda(e: LambdaExpr, dst: String) {
        val id = lamCounter.next
        lamCounter.next++
        val lname = "$lamBase.__lam$id"
        val lamRetIr = irTypeOf((e.type as FuncType).ret)
        val child = FnLowerer(prog, fnSym, lname, lamRetIr, lamBase, lamCounter, extraFns, enclosingTps)
        val body = child.runLambda(e)
        body.meta = metaLine("internal", "lambda", "", "")
        extraFns.add(body)
        if (dst.isEmpty()) return
        val capRegs = ArrayList<String>()
        for (cap in e.captures) capRegs.add(lookupVar(cap))
        val targs = irEnclosingTypeArgs(enclosingTps)
        val sigParts = ArrayList<String>()
        sigParts.add("ref")  // the closure environment parameter
        for (p in e.paramSyms) sigParts.add(openIrType(p.type, enclosingTps))
        emit("%$dst = closure.new $lname$targs${openIrSignature(sigParts)}(${formatArgList(capRegs)})${site()}")
    }

    private fun emitClosureCall(
        fnRegIn: String, fnType: SemType, args: ArrayList<Expr>, dst: String, isSafe: Boolean
    ) {
        val want = ArrayList<String>()
        val ft = fnType as FuncType
        val ps = ft.params
        for (i in 0 until ps.size()) want.add(irTypeOf(ps[i]))
        val aRegs = lowerOperands(args, want)
        val fnReg = asNonNull(fnRegIn)
        val retT = ft.ret
        val rIr = irTypeOf(retT)
        val d = if (rIr != "void") dst else ""
        val prefix = if (!d.isEmpty()) "%$d = " else ""
        emit("${prefix}closure.call %$fnReg(${formatArgList(aRegs)})${site()}")
        if (retT.isNothing() && !isSafe) {
            emitRet(if (retIrType == "void") "" else zeroReg())
        }
    }

    private fun genInvoke(e: InvokeExpr, dst: String) {
        if (e.target.type.isNothing()) {
            gen(e.target, "")
            return
        }
        var fnReg = lower(e.target)
        if (anyNothing(e.args)) {
            genUntilNothing(e.args)
            return
        }
        var argsMut = false
        for (a in e.args) if (a.mutates) argsMut = true
        if (argsMut && isVarReg.contains(fnReg)) {
            val t = temp(e.target.type)
            eMov(t, fnReg)
            fnReg = t
        }
        emitClosureCall(fnReg, e.target.type, e.args, dst, false)
    }

    private fun genCall(c: CallExpr, dst: String) {
        if (anyNothing(c.args)) {
            genUntilNothing(c.args)
            return
        }
        if (c.closureVar != null) {
            val cv = c.closureVar!!
            val ct = c.closureType!!
            var r = ""
            if (cv.boxed) {
                r = temp(ct)
                val cr = lookupVar(cv)
                val nt = irTypeOf(ct)
                val st = irTypeOf(cv.type)
                if (nt == st) emitCellLoad(r, cr, cv.type)
                else {
                    val raw = temp(st)
                    emitCellLoad(raw, cr, cv.type)
                    if (nt == irNonNull(st)) eMov(r, raw)
                    else emitNarrowCast(r, raw, nt)
                }
            } else {
                r = lookupVar(cv)
                val nt = irTypeOf(ct)
                val st = irTypeOf(cv.type)
                if (nt != st) {
                    val t = temp(nt)
                    if (nt == irNonNull(st)) eMov(t, r)
                    else emitNarrowCast(t, r, nt)
                    r = t
                }
            }
            var argsMut = false
            for (a in c.args) if (a.mutates) argsMut = true
            if (argsMut && isVarReg.contains(r)) {
                val t = temp(ct)
                eMov(t, r)
                r = t
            }
            emitClosureCall(r, ct, c.args, dst, false)
            return
        }
        if (c.closureProp != null) {
            val ct = c.closureType!!
            val r = temp(ct)
            emitFieldLoad(r, thisReg(), c.closureProp!!)
            emitClosureCall(r, ct, c.args, dst, false)
            return
        }
        if (c.closureGlobal != null) {
            val ct = c.closureType!!
            val r = temp(ct)
            emitGlobalLoad(r, c.closureGlobal!!)
            emitClosureCall(r, ct, c.args, dst, false)
            return
        }
        if (c.builtin != Builtin.None) {
            genBuiltinCall(c, dst)
            return
        }
        val fn = c.fn!!
        if (c.implicitThis) {
            val regs = ArrayList<String>()
            regs.add(thisReg())
            val aRegs = lowerArgs(c.args, fn)
            regs.addAll(aRegs)
            emitMethodCall(fnSym!!.owner, fn, false, dst, regs)
        } else {
            val regs = lowerArgs(c.args, fn)
            emitCall(fn, dst, regs)
        }
    }

    private fun genBuiltinCall(c: CallExpr, dst: String) {
        when (c.builtin) {
            Builtin.Println -> {
                if (c.args.isEmpty()) {
                    val s = temp("ref<String>")
                    emit("%$s = const.str \"\"")
                    emit("print.str %$s")
                    return
                }
                val a = c.args[0]
                val t = a.type
                if (t.isKind(SemTypeKind.Null)) {
                    gen(a, "")
                    emit("print.str %${nullReg("ref<String?>")}")
                    return
                }
                val v = lower(a)
                val op = when (t.kind) {
                    SemTypeKind.Int, SemTypeKind.Byte, SemTypeKind.UByte, SemTypeKind.Short,
                    SemTypeKind.UShort -> "print.i32"
                    SemTypeKind.Long -> "print.i64"
                    SemTypeKind.UInt -> "print.u32"
                    SemTypeKind.ULong -> "print.u64"
                    SemTypeKind.Double -> "print.f64"
                    SemTypeKind.Boolean -> "print.bool"
                    else -> "print.str"
                }
                emit("$op %$v")
            }
            Builtin.NewArray, Builtin.AllocArray -> {
                val n = lower(c.args[0])
                val t = c.type as ArrayType
                val suf = storageSuffixOf(t.elem)
                val d = need(dst, c.type)
                // array.new needs a mutable array register: `dst` may be an
                // `Any` or read-only one, and ImmutableArray<T>(n) freezes.
                val mutableIr = irArrayOf(t.elem, ArrayKind.Mutable)
                val direct = irNonNull(regTypes[d] ?: "") == mutableIr
                val arr = if (direct) d else temp(mutableIr)
                emit("%$arr = array.new.$suf %$n${site()}")
                if (t.arrayKind == ArrayKind.Immutable) emitFreeze(d, arr, t.elem)
                else if (!direct) eMov(d, arr)
            }
            Builtin.ArrayInit -> {
                val n = lowerLhs(c.args[0], c.args[1])
                var fnReg = asNonNull(lower(c.args[1]))
                if (isVarReg.contains(fnReg)) {
                    val ft = temp(c.args[1].type)
                    eMov(ft, fnReg)
                    fnReg = ft
                }
                val t = c.type as ArrayType
                val elem = t.elem
                val suf = storageSuffixOf(elem)
                val st = irTypeOf(elem)
                val arr = temp(irArrayOf(elem, ArrayKind.Mutable))
                emit("%$arr = array.new.$suf %$n${site()}")
                val lenR = temp("i32")
                eUnary("array.len", lenR, arr)
                val i = temp("i32")
                emit("%$i = const.i32 0")
                val test = newBlock("arrinit")
                val body = newBlock("arrbody")
                val exit = newBlock("arrend")
                switchTo(test)
                val cmp = temp("bool")
                eBinary("lt.i32", cmp, i, lenR)
                emitBr(cmp, body, exit)
                switchTo(body)
                val valR = temp(irTypeOf(elem))
                emit("%$valR = closure.call %$fnReg(%$i)${site()}")
                val cv = coerce(valR, st)
                emit("array.store.$suf %$arr, %$i, %$cv")
                eBinaryImm("add.i32", i, i, "1")
                emitJmp(test)
                switchTo(exit)
                if (t.arrayKind == ArrayKind.Immutable) emitFreeze(need(dst, c.type), arr, elem)
                else eMov(dst, arr)
            }
            Builtin.DefaultValue -> {
                if (!dst.isEmpty()) eConst(dst, c.type, 0L)
            }
            Builtin.ArrayOf -> {
                val elem = (c.type as ArrayType).elem
                val want = ArrayList<String>()
                for (i in 0 until c.args.size()) want.add(irTypeOf(elem))
                val vals = lowerOperands(c.args, want)
                val lenR = temp("i32")
                emit("%$lenR = const.i32 ${c.args.size()}")
                val suf = storageSuffixOf(elem)
                val arr = temp(c.type)
                emit("%$arr = array.new.$suf %$lenR${site()}")
                for (i in 0 until vals.size()) {
                    emit("array.store.$suf %$arr, $i, %${vals[i]}")
                }
                eMov(dst, arr)
            }
            Builtin.IdentityHash -> {
                val v = lower(c.args[0])
                eUnary("hash.ref", need(dst, c.type), v)
            }
            Builtin.HashOf -> {
                val a = c.args[0]
                val t = a.type
                if (t.isKind(SemTypeKind.Null)) {
                    gen(a, "")
                    if (!dst.isEmpty()) eConst(dst, c.type, 0L)
                    return
                }
                val v = lower(a)
                val d = need(dst, c.type)
                if (t.isParam() || t.isStruct()) {
                    emit("%$d = call.t Any::hashCode[](%$v)${site()}")  // as the type defines it
                } else if (t.isKind(SemTypeKind.Int) || t.isNarrowInt() || t.isKind(SemTypeKind.Char) ||
                    t.isKind(SemTypeKind.UInt)) {
                    val w = if (t.isKind(SemTypeKind.UInt)) asSigned(v, t.kind) else v
                    eUnary("hash.i32", d, w)
                } else if (t.isKind(SemTypeKind.Long) || t.isKind(SemTypeKind.ULong)) {
                    val w = if (t.isKind(SemTypeKind.ULong)) asSigned(v, t.kind) else v
                    eUnary("hash.i64", d, w)
                } else if (t.isKind(SemTypeKind.Boolean)) {
                    eUnary("hash.bool", d, v)
                } else if (t.isKind(SemTypeKind.Double)) {
                    eUnary("hash.f64", d, v)
                } else {
                    val hfn = c.fn
                    if (hfn != null) {
                        val regs = ArrayList<String>()
                        regs.add(v)
                        if (t.nullable) {
                            val onNull = newBlock("hnull")
                            val nonNull = newBlock("hval")
                            val join = newBlock("hdone")
                            emitNullTest(v, onNull, nonNull)
                            switchTo(onNull)
                            eConst(d, c.type, 0L)
                            emitJmp(join)
                            switchTo(nonNull)
                            emitMethodCall(c.hashOwner, hfn, false, d, regs)
                            emitJmp(join)
                            switchTo(join)
                        } else {
                            emitMethodCall(c.hashOwner, hfn, false, d, regs)
                        }
                    } else if (t is ClassType && t.cls.isEnum) {
                        val ord = t.cls.propsByName["ordinal"]!!
                        if (t.nullable) {
                            val onNull = newBlock("hnull")
                            val nonNull = newBlock("hval")
                            val join = newBlock("hdone")
                            emitNullTest(v, onNull, nonNull)
                            switchTo(onNull)
                            eConst(d, c.type, 0L)
                            emitJmp(join)
                            switchTo(nonNull)
                            val o = temp("i32")
                            emitFieldLoad(o, v, ord)
                            eUnary("hash.i32", d, o)
                            emitJmp(join)
                            switchTo(join)
                        } else {
                            val o = temp("i32")
                            emitFieldLoad(o, v, ord)
                            eUnary("hash.i32", d, o)
                        }
                    } else {
                        eUnary("hash.ref", d, v)  // identity
                    }
                }
            }
            else -> {}
        }
    }

    private fun emitAccess(e: Expr, rIn: String, dst: String) {
        if (e is MemberExpr) {
            if (dst.isEmpty()) return
            when (e.builtin) {
                Builtin.CharCode -> eMov(dst, rIn)
                Builtin.StringLength -> eUnary("string.len", dst, rIn)
                Builtin.ArraySize -> eUnary("array.len", dst, rIn)
                Builtin.ArrayLastIndex -> {
                    val n = temp("i32")
                    eUnary("array.len", n, rIn)
                    eBinaryImm("sub.i32", dst, n, "1")
                }
                else -> emitFieldLoad(dst, rIn, e.prop!!)
            }
            return
        }
        val mc = e as MemberCallExpr
        if (anyNothing(mc.args)) {
            genUntilNothing(mc.args)
            return
        }
        if (mc.builtin == Builtin.ClosureInvoke) {
            var fnReg = rIn
            var argsMut = false
            for (a in mc.args) if (a.mutates) argsMut = true
            if (argsMut && isVarReg.contains(fnReg)) {
                val t = temp(mc.closureType!!)
                eMov(t, fnReg)
                fnReg = t
            }
            emitClosureCall(fnReg, mc.closureType!!, mc.args, dst, mc.safe)
            return
        }
        if (mc.prop != null) {
            val fnReg = temp(mc.closureType!!)
            emitFieldLoad(fnReg, rIn, mc.prop!!)
            emitClosureCall(fnReg, mc.closureType!!, mc.args, dst, mc.safe)
            return
        }
        if (isArrayMethod(mc.builtin)) {
            emitArrayMethod(mc, rIn, dst)
            return
        }
        var r = rIn
        var argsMut = false
        for (a in mc.args) if (a.mutates) argsMut = true
        if (argsMut && isVarReg.contains(r) && !mc.receiver.type.isStruct()) {
            val t = temp(mc.receiver.type)
            eMov(t, r)
            r = t
        }
        val regs = ArrayList<String>()
        regs.add(r)
        val aRegs = lowerArgs(mc.args, mc.fn!!)
        regs.addAll(aRegs)
        emitMethodCall(mc.dispatchOwner, mc.fn!!, mc.isSuperCall, dst, regs)
    }

    private fun genSafeChain(e: Expr, dst: String, onNull: IrBlock) {
        val recv = receiverOf(e)
        var r = ""
        if (isSafeAccess(recv)) {
            r = temp(recv.type)
            genSafeChain(recv, r, onNull)
        } else {
            r = lower(recv)
        }
        val ok = newBlock("nonnull")
        emitNullTest(r, onNull, ok)
        switchTo(ok)
        emitAccess(e, r, dst)
    }

    private fun genSafe(e: Expr, dst: String) {
        val onNull = newBlock("isnull")
        val end = newBlock("endsafe")
        genSafeChain(e, dst, onNull)
        emitJmp(end)
        switchTo(onNull)
        if (!dst.isEmpty()) eConst(dst, e.type, 0L)
        emitJmp(end)
        switchTo(end)
    }

    private fun genMember(m: MemberExpr, dst: String) {
        val q = m.qualified
        if (q != null) {
            gen(q, dst)
            return
        }
        val eg = m.enumGlobal
        if (eg != null) {
            if (!dst.isEmpty()) emitGlobalLoad(dst, eg)
            return
        }
        if (m.type.isNothing()) {
            gen(m.receiver, "")
            return
        }
        if (m.safe) {
            genSafe(m, dst)
            return
        }
        val r = lowerReceiver(m.receiver, false)
        emitAccess(m, r, dst)
    }

    private fun genMemberCall(m: MemberCallExpr, dst: String) {
        val q = m.qualified
        if (q != null) {
            gen(q, dst)
            return
        }
        if (m.isSuperCall) {
            if (m.type.isNothing()) {
                genUntilNothing(m.args)
                return
            }
            emitAccess(m, thisReg(), dst)
            return
        }
        if (m.builtin == Builtin.StructView) {
            if (anyNothing(m.args)) {
                genUntilNothing(m.args)
                return
            }
            val a = structAddr(m, false)
            if (!dst.isEmpty()) emit("%$dst = ref.load.t %$a")
            return
        }
        val ops = ArrayList<Expr>()
        ops.add(m.receiver)
        ops.addAll(m.args)
        if (!m.safe && anyNothing(ops)) {
            genUntilNothing(ops)
            return
        }
        if (m.safe && m.receiver.type.isNothing()) {
            gen(m.receiver, "")
            return
        }
        if (m.fn != null || m.prop != null || m.builtin == Builtin.ClosureInvoke || isArrayMethod(m.builtin)) {
            if (m.safe) {
                genSafe(m, dst)
                return
            }
            val r = lowerReceiver(m.receiver, true)
            emitAccess(m, r, dst)
            return
        }
        // Primitive builtin member calls.
        val k = m.receiver.type.kind
        val r = if (m.args.isEmpty()) lower(m.receiver) else lowerLhs(m.receiver, m.args[0])
        if (dst.isEmpty()) {
            for (a in m.args) gen(a, "")
            return
        }
        when (m.builtin) {
            Builtin.ToByte -> emitNarrowTo(dst, r, k, SemTypeKind.Byte, "i8")
            Builtin.ToUByte -> emitNarrowTo(dst, r, k, SemTypeKind.UByte, "u8")
            Builtin.ToShort -> emitNarrowTo(dst, r, k, SemTypeKind.Short, "i16")
            Builtin.ToUShort -> emitNarrowTo(dst, r, k, SemTypeKind.UShort, "u16")
            Builtin.ToInt -> {
                if (k == SemTypeKind.Double) eUnary("f64.to.i32", dst, r)
                else eMov(dst, asI32(r, k))
            }
            Builtin.ToUInt -> emitToUInt(dst, r, k)
            Builtin.ToLong -> emitToLong(dst, r, k)
            Builtin.ToULong -> emitToULong(dst, r, k)
            Builtin.ToDouble -> {
                val from = if (k == SemTypeKind.Double) "" else opType(k)
                if (from.isEmpty()) eMov(dst, r)
                else eUnary("$from.to.f64", dst, r)
            }
            Builtin.ToChar -> emitNarrowTo(dst, r, k, SemTypeKind.Char, "char")
            Builtin.Inv -> {
                val ones = if (k == SemTypeKind.UInt) "4294967295"
                    else if (k == SemTypeKind.ULong) "18446744073709551615" else "-1"
                eBinaryImm("xor.${opType(k)}", dst, r, ones)
            }
            Builtin.Not -> eUnary("not", dst, r)
            Builtin.And, Builtin.Or, Builtin.Xor, Builtin.Shl, Builtin.Shr, Builtin.Ushr -> {
                val op = bitwiseOpName(m.builtin, k)
                val arg = m.args[0]
                val shift = m.builtin == Builtin.Shl || m.builtin == Builtin.Shr || m.builtin == Builtin.Ushr
                // The shift count is an Int; the op wants its own type.
                if (shift && k != SemTypeKind.Int && literalImmStr(arg) == null) {
                    val count = temp(opType(k))
                    val n = lower(arg)
                    if (k == SemTypeKind.UInt) emitToUInt(count, n, SemTypeKind.Int)
                    else if (k == SemTypeKind.ULong) emitToULong(count, n, SemTypeKind.Int)
                    else emitToLong(count, n, SemTypeKind.Int)
                    eBinary(op, dst, r, count)
                } else {
                    emitBinop(op, dst, r, arg)
                }
            }
            else -> {}
        }
    }

    private fun genIndex(x: IndexExpr, dst: String) {
        if (x.type.isNothing()) {
            val ops = ArrayList<Expr>()
            ops.add(x.target)
            ops.add(x.index)
            genUntilNothing(ops)
            return
        }
        val gf = x.getFn
        if (gf != null) {
            val obj = lowerLhs(x.target, x.index)
            val idx = lower(x.index, irTypeOf(gf.params[0].type))
            val regs = ArrayList<String>()
            regs.add(obj)
            regs.add(idx)
            emitMethodCall(x.dispatchOwner, gf, false, dst, regs)
            return
        }
        val arr = lowerLhs(x.target, x.index)
        val imm = literalImmStr(x.index)
        val idx = if (imm == null) lower(x.index) else ""
        emitArrayLoad(need(dst, x.type), arr, idx, imm, x.type)
    }

    private fun genNotNull(e: NotNullExpr, dst: String) {
        val op = e.operand
        if (e.type.isNothing()) {
            gen(op, "")
            if (op.type.isKind(SemTypeKind.Null)) emitNpe()
            return
        }
        if (!op.type.nullable) {
            gen(op, dst)
            return
        }
        if (isPlainNullableRef(op)) {
            val v = lower(op)
            if (dst.isEmpty()) asNonNull(v)
            else eUnary("nonnull", dst, v)
            return
        }
        val npe = newBlock("npe")
        val ok = newBlock("notnull")
        val v = temp(irTypeOf(op.type))
        genSafeChain(op, v, npe)
        if (op.type.isNullablePrimitive()) emitJmp(ok)
        else emitNullTest(v, npe, ok)
        at(npe)
        emitNpe()
        at(ok)
        eMov(dst, v)
    }

    private fun genElvis(e: ElvisExpr, dst: String) {
        val lhs = e.lhs
        if (lhs.type.isNothing()) {
            gen(lhs, "")
            return
        }
        if (lhs.type.isKind(SemTypeKind.Null)) {
            gen(lhs, "")
            gen(e.rhs, dst)
            return
        }
        if (lhs.type.isUnit() && isSafeAccess(lhs)) {
            val onNull = newBlock("elvis")
            val end = newBlock("endelvis")
            genSafeChain(lhs, "", onNull)
            emitJmp(end)
            switchTo(onNull)
            gen(e.rhs, dst)
            emitJmp(end)
            switchTo(end)
            return
        }
        if (!lhs.type.nullable) {
            gen(lhs, dst)
            return
        }
        val onNull = newBlock("elvis")
        val end = newBlock("endelvis")
        var v = ""
        if (lhs.type.isNullablePrimitive()) {
            v = if (!dst.isEmpty()) dst else temp(irTypeOf(lhs.type))
            genSafeChain(lhs, v, onNull)
        } else {
            if (isSafeAccess(lhs)) {
                v = temp(lhs.type)
                genSafeChain(lhs, v, onNull)
            } else {
                v = lower(lhs)
            }
            val nn = newBlock("nonnull")
            emitNullTest(v, onNull, nn)
            switchTo(nn)
        }
        eMov(dst, v)
        emitJmp(end)
        switchTo(onNull)
        gen(e.rhs, dst)
        emitJmp(end)
        switchTo(end)
    }

    private fun emitIsType(dst: String, v: String, targetType: SemType, negated: Boolean) {
        // null is never an instance; tested separately
        val targetIr = if (targetType.isStruct()) "ref<${boxClassName(irTypeOf(targetType))}>"
            else irNonNull(irTypeOf(targetType))
        if (targetType.nullable) {
            val isNull = temp("bool")
            eBinary("eq.ref", isNull, v, nullReg("ref?"))
            val isT = temp("bool")
            emit("%$isT = is.type %$v, $targetIr")
            eBinary("or.bool", dst, isNull, isT)
        } else {
            emit("%$dst = is.type %$v, $targetIr")
        }
        if (negated) eUnary("not", dst, dst)
    }

    private fun genIs(e: IsExpr, dst: String) {
        if (e.type.isNothing()) {
            gen(e.operand, "")
            return
        }
        val v = lower(e.operand)
        if (!dst.isEmpty()) emitIsType(dst, v, e.targetType!!, e.negated)
    }

    private fun genCast(e: CastExpr, dst: String) {
        if (e.type.isNothing()) {
            gen(e.operand, "")
            return
        }
        val v = lower(e.operand)
        val targetIr = irTypeOf(e.targetType!!)
        if (e.targetType!!.isStruct()) {
            val d = if (!dst.isEmpty()) dst else temp(targetIr)
            emitUnbox(d, if (e.operand.type.nullable) asNonNull(v) else v, targetIr)
            return
        }
        if (e.safe) {
            val okBb = newBlock("castok")
            val failBb = newBlock("castnull")
            val endBb = newBlock("endcast")
            val ok = temp("bool")
            emit("%$ok = is.type %$v, $targetIr")
            emitBr(ok, okBb, failBb)
            switchTo(okBb)
            if (!dst.isEmpty()) emit("%$dst = cast %$v, $targetIr")
            emitJmp(endBb)
            switchTo(failBb)
            if (!dst.isEmpty()) eConst(dst, e.type, 0L)
            emitJmp(endBb)
            switchTo(endBb)
            return
        }
        val src = if (!e.targetType!!.nullable && e.operand.type.nullable) asNonNull(v) else v
        val d = if (!dst.isEmpty()) dst else temp(targetIr)
        emit("%$d = cast %$src, $targetIr")
    }

    private fun genIf(e: IfExpr, dstIn: String) {
        val dst = if (e.usedAsValue) dstIn else ""
        val eb = e.elseBranch
        if (eb == null) {
            val t = newBlock("then")
            val end = newBlock("endif")
            lowerCond(e.cond, t, end)
            switchTo(t)
            gen(e.thenBranch, "")
            emitJmp(end)
            switchTo(end)
            return
        }
        val t = newBlock("then")
        val f = newBlock("else")
        val end = newBlock("endif")
        lowerCond(e.cond, t, f)
        switchTo(t)
        gen(e.thenBranch, dst)
        emitJmp(end)
        switchTo(f)
        gen(eb, dst)
        emitJmp(end)
        switchTo(end)
    }

    // --- `when`: one `switch` instead of a chain of compares ---

    // Kinds whose values a `switch` scrutinee may have (docs/ir.md): i32/u32,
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
                val g = e.enumGlobal
                if (g != null && !g.isEnumEntriesArray) return SwitchKey(g.enumOrdinal)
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
            val ord = temp("i32")
            emitFieldLoad(ord, subReg, (subType as ClassType).cls.propsByName["ordinal"]!!)
            subReg = ord
        }
        val end = newBlock("endwhen")
        var elseIdx = -1
        val bodies = ArrayList<IrBlock>()
        for (i in 0 until e.branches.size()) {
            if (e.branches[i].isElse) elseIdx = i
            bodies.add(newBlock("wbody"))
        }
        val defBb = if (elseIdx >= 0) bodies[elseIdx] else newBlock("wdefault")
        sb.clear()
        sb.append("switch %").append(subReg).append(", ").append(defBb.label).append(", [")
        var first = true
        for (i in 0 until plan.size()) {
            if (i == elseIdx) continue
            for (key in plan[i]) {
                if (!first) sb.append(", ")
                first = false
                sb.append(key).append(" -> ").append(bodies[i].label)
            }
        }
        sb.append("]")
        emitTerm(sb.toString())
        for (i in 0 until e.branches.size()) {
            at(bodies[i])
            gen(e.branches[i].body, dst)
            emitJmp(end)
        }
        if (elseIdx < 0) {
            at(defBb)
            if (!dst.isEmpty()) emitTrap("unreachable: 'when' matched no branch")
            else emitJmp(end)
        }
        at(end)
    }

    private fun genWhen(e: WhenExpr, dstIn: String) {
        val dst = if (e.usedAsValue) dstIn else ""
        var subReg = ""
        var subType: SemType? = null
        val sv = e.subjectVar
        val se = e.subject
        if (sv != null) {
            subReg = varReg(sv.sym!!)
            gen(sv.init, subReg)
            subType = sv.sym!!.type
        } else if (se != null) {
            subType = se.type
            subReg = lower(se)
            if (isVarReg.contains(subReg)) {
                val copy = temp(subType!!)
                eMov(copy, subReg)
                subReg = copy
            }
        }
        val plan = switchPlan(e, subType)
        if (plan != null) {
            genWhenSwitch(e, dst, subReg, subType!!, plan)
            return
        }
        val end = newBlock("endwhen")
        var hasElse = false
        for (i in 0 until e.branches.size()) {
            val br = e.branches[i]
            if (br.isElse) {
                hasElse = true
                gen(br.body, dst)
                emitJmp(end)
                break
            }
            val bodyBb = newBlock("wbody")
            val nextBb = newBlock("wnext")
            for (ci in 0 until br.conds.size()) {
                val c = br.conds[ci]
                val lastCond = ci + 1 == br.conds.size()
                val failBb = if (lastCond) nextBb else newBlock("wcond")
                if (c.kind == WhenCondKind.Is || c.kind == WhenCondKind.NotIs) {
                    val mark = live.size()
                    val cmp = temp("bool")
                    emitIsType(cmp, subReg, c.resolvedType!!, c.kind == WhenCondKind.NotIs)
                    release(mark)
                    emitBr(cmp, bodyBb, failBb)
                } else if (c.kind == WhenCondKind.In || c.kind == WhenCondKind.NotIn) {
                    val r = c.expr as RangeExpr
                    if (c.kind == WhenCondKind.In) genIn(subReg, r, bodyBb, failBb)
                    else genIn(subReg, r, failBb, bodyBb)
                } else if (subType != null) {
                    val ce = c.expr!!
                    val mark = live.size()
                    val cmp = temp("bool")
                    if (subType.isRef()) {
                        val v = lower(ce)
                        val q = c.equality
                        if (q != null) {
                            genEquals(subReg, v, q, cmp)
                        } else if (subType.isKind(SemTypeKind.String) && ce.type.isKind(SemTypeKind.String) && prog.stringEqualsFn != null) {
                            val regs = ArrayList<String>()
                            regs.add(subReg)
                            regs.add(v)
                            emitCall(prog.stringEqualsFn!!, cmp, regs)
                        } else {
                            eBinary("eq.ref", cmp, subReg, v)
                        }
                    } else if (subType.isStruct()) {
                        val v = lower(ce)
                        emit("%$cmp = call.t Any::equals[ref<Any>](%$subReg, %$v)${site()}")
                    } else {
                        emitBinop(arithOpName(BinaryOp.Eq, subType.kind), cmp, subReg, ce)
                    }
                    release(mark)
                    emitBr(cmp, bodyBb, failBb)
                } else {
                    lowerCond(c.expr!!, bodyBb, failBb)
                }
                if (!lastCond) switchTo(failBb)
            }
            switchTo(bodyBb)
            gen(br.body, dst)
            emitJmp(end)
            switchTo(nextBb)
        }
        // An exhaustive `when` without `else`: Sema proved this path dead (a
        // `when` used as a value must be exhaustive), so trap instead of
        // inventing a value for dst.
        if (!hasElse && !dst.isEmpty()) emitTrap("unreachable: 'when' matched no branch")
        switchTo(end)
    }

    private fun genBlock(b: BlockExpr, dst: String) {
        val n = b.stmts.size()
        for (i in 0 until n) {
            val s = b.stmts[i]
            if (i + 1 == n && !dst.isEmpty() && s is ExprStmt) {
                val mark = live.size()
                gen(s.expr, dst)
                release(mark)
            } else {
                lowerStmt(s)
            }
        }
    }

    // --- Conditions ---

    private fun lowerCond(e: Expr, t: IrBlock, f: IrBlock) {
        if (e is BoolLitExpr) {
            emitJmp(if (e.value) t else f)
            return
        }
        if (e is UnaryExpr && e.op == UnaryOp.Not) {
            lowerCond(e.operand, f, t)
            return
        }
        if (e is BinaryExpr) {
            if (e.op == BinaryOp.AndAnd) {
                val mid = newBlock("and")
                lowerCond(e.lhs, mid, f)
                switchTo(mid)
                lowerCond(e.rhs, t, f)
                return
            }
            if (e.op == BinaryOp.OrOr) {
                val mid = newBlock("or")
                lowerCond(e.lhs, t, mid)
                switchTo(mid)
                lowerCond(e.rhs, t, f)
                return
            }
            if (e.op == BinaryOp.In || e.op == BinaryOp.NotIn) {
                val r = e.rhs as RangeExpr
                var x = lower(e.lhs)
                if (r.mutates && isVarReg.contains(x)) {
                    val tmp = temp(e.lhs.type)
                    eMov(tmp, x)
                    x = tmp
                }
                if (e.op == BinaryOp.In) genIn(x, r, t, f)
                else genIn(x, r, f, t)
                return
            }
        }
        val mark = live.size()
        val c = lower(e)
        release(mark)
        emitBr(c, t, f)
    }

    private fun genIn(x: String, r: RangeExpr, t: IrBlock, f: IrBlock) {
        if (r.type.isNothing()) {
            val ops = ArrayList<Expr>()
            ops.add(r.start)
            ops.add(r.end)
            genUntilNothing(ops)
            return
        }
        val b0 = r.start
        val b1 = r.end
        val imm0 = literalImmStr(b0)
        val imm1 = literalImmStr(b1)
        var r0 = ""
        var r1 = ""
        if (imm0 == null && imm1 == null) {
            val ops = ArrayList<Expr>()
            ops.add(b0)
            ops.add(b1)
            val rs = lowerOperands(ops, null)
            r0 = rs[0]
            r1 = rs[1]
        } else {
            if (imm0 == null) r0 = lower(b0)
            if (imm1 == null) r1 = lower(b1)
        }
        val k = b0.type.kind
        val down = r.rangeKind == RangeKind.DownTo
        val loReg = if (down) r1 else r0
        val loImm = if (down) imm1 else imm0
        val hiReg = if (down) r0 else r1
        val hiImm = if (down) imm0 else imm1
        val hiOp = if (r.rangeKind == RangeKind.Until) BinaryOp.Lt else BinaryOp.Le

        val mid = newBlock("inrange")
        val c = temp("bool")
        if (loImm != null) eBinaryImm(arithOpName(BinaryOp.Ge, k), c, x, loImm)
        else eBinary(arithOpName(BinaryOp.Ge, k), c, x, loReg)
        emitBr(c, mid, f)
        switchTo(mid)
        if (hiImm != null) eBinaryImm(arithOpName(hiOp, k), c, x, hiImm)
        else eBinary(arithOpName(hiOp, k), c, x, hiReg)
        emitBr(c, t, f)
    }

    // --- Statements ---

    private fun lowerStmt(s: Stmt) {
        val mark = live.size()
        when (s) {
            is ExprStmt -> gen(s.expr, "")
            is VarDeclStmt -> {
                val sym = s.sym!!
                if (sym.isRef) {
                    val a = structAddr(s.init, false)
                    eMov(varReg(sym), a)
                } else if (sym.boxed) {
                    if (s.init.type.isNothing()) {
                        gen(s.init, "")
                    } else {
                        val v = lower(s.init, irTypeOf(sym.type))
                        val r = varReg(sym)
                        emit("%$r = new $cellClass<${irArrayInner(sym.type)}>${site()}")
                        emitCellStore(r, sym.type, v)
                    }
                } else {
                    val r = varReg(sym)
                    gen(s.init, r)
                }
            }
            is DestructureStmt -> lowerDestructure(s)
            is AssignStmt -> lowerAssign(s)
            is WhileStmt -> lowerWhile(s)
            is DoWhileStmt -> lowerDoWhile(s)
            is ForStmt -> lowerFor(s)
        }
        release(mark)
    }

    private fun lowerDestructure(s: DestructureStmt) {
        if (s.init.type.isNothing()) {
            gen(s.init, "")
            return
        }
        val tuple = lower(s.init)
        for (n in s.names) {
            val sym = n.sym ?: continue
            val r = varReg(sym)
            if (sym.boxed) {
                val v = temp(sym.type)
                emitFieldLoad(v, tuple, n.prop!!)
                emit("%$r = new $cellClass<${irArrayInner(sym.type)}>${site()}")
                emitCellStore(r, sym.type, v)
            } else {
                emitFieldLoad(r, tuple, n.prop!!)
            }
        }
    }

    private fun lowerAssign(a: AssignStmt) {
        if (a.target.type.isNothing()) {
            gen(a.target, "")
            return
        }
        val tgt = a.target
        if (tgt is NameExpr && tgt.sym != null && !tgt.sym!!.boxed && !tgt.sym!!.isRef) {
            val v = tgt.sym!!
            val r = lookupVar(v)
            val op = a.op
            if (op == null) {
                gen(a.value, r)
                return
            }
            if (a.value.type.isNothing()) {
                gen(a.value, "")
                return
            }
            var lhs = r
            if (a.value.mutates) {
                lhs = temp(v.type)
                eMov(lhs, r)
            }
            emitBinop(arithOpName(op, v.type.kind), r, lhs, a.value)
            return
        }
        val lv = evalLVal(tgt, a.value)
        val op = a.op
        if (op == null) {
            if (a.value.type.isNothing()) {
                gen(a.value, "")
                return
            }
            val v = lower(a.value, irTypeOf(lv.type))
            storeLVal(lv, v)
            return
        }
        val t = temp(lv.type)
        loadLVal(lv, t)
        if (a.value.type.isNothing()) {
            gen(a.value, "")
            return
        }
        emitBinop(arithOpName(op, lv.type.kind), t, t, a.value)
        storeLVal(lv, t)
    }

    private fun lowerWhile(w: WhileStmt) {
        val cond = newBlock("while")
        val body = newBlock("body")
        val exit = newBlock("endwhile")
        switchTo(cond)
        lowerCond(w.cond, body, exit)
        switchTo(body)
        loops.add((exit, cond))
        gen(w.body, "")
        loops.pop()
        emitJmp(cond)
        switchTo(exit)
    }

    private fun lowerDoWhile(w: DoWhileStmt) {
        val body = newBlock("do")
        val cond = newBlock("dowhile")
        val exit = newBlock("enddo")
        switchTo(body)
        loops.add((exit, cond))
        gen(w.body, "")
        loops.pop()
        switchTo(cond)
        lowerCond(w.cond, body, exit)
        switchTo(exit)
    }

    private fun emitMod(x: String, c: String, k: SemTypeKind): String {
        val r = temp(opType(k))
        val neg = temp("bool")
        eBinary(arithOpName(BinaryOp.Rem, k), r, x, c)
        eBinaryImm(arithOpName(BinaryOp.Lt, k), neg, r, "0")
        val fix = newBlock("modfix")
        val done = newBlock("moddone")
        emitBr(neg, fix, done)
        switchTo(fix)
        eBinary(arithOpName(BinaryOp.Add, k), r, r, c)
        switchTo(done)
        return r
    }

    private fun lowerFor(f: ForStmt) {
        if (!f.sym!!.type.hasValue()) {
            val iter = f.iterable
            if (iter is RangeExpr) {
                val ops = ArrayList<Expr>()
                ops.add(iter.start)
                ops.add(iter.end)
                val st = iter.step
                if (st != null) ops.add(st)
                genUntilNothing(ops)
                return
            }
            if (iter is MemberExpr && iter.builtin == Builtin.ArrayIndices) {
                gen(iter.receiver, "")
                return
            }
            gen(iter, "")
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
        val col = temp(f.iterable.type)
        gen(f.iterable, col)
        val len = temp("i32")
        val szRegs = ArrayList<String>()
        szRegs.add(col)
        emitMethodCall(f.iterOwner, f.iterSizeFn!!, false, len, szRegs)
        val i = temp("i32")
        val x = varReg(f.sym!!)
        emit("%$i = const.i32 0")
        val test = newBlock("for")
        val body = newBlock("forbody")
        val cont = newBlock("forcont")
        val exit = newBlock("endfor")
        switchTo(test)
        val c = temp("bool")
        eBinary("lt.i32", c, i, len)
        emitBr(c, body, exit)
        switchTo(body)
        val gRegs = ArrayList<String>()
        gRegs.add(col)
        gRegs.add(i)
        emitMethodCall(f.iterOwner, f.iterGetFn!!, false, x, gRegs)
        loops.add((exit, cont))
        gen(f.body, "")
        loops.pop()
        switchTo(cont)
        eBinaryImm("add.i32", i, i, "1")
        emitJmp(test)
        switchTo(exit)
    }

    private fun lowerForArray(f: ForStmt) {
        val iter = f.iterable
        val indices = iter is MemberExpr && iter.builtin == Builtin.ArrayIndices
        val arrExpr = if (iter is MemberExpr && indices) iter.receiver else iter
        val arr = temp(arrExpr.type)
        gen(arrExpr, arr)
        val len = temp("i32")
        eUnary("array.len", len, arr)
        val i = if (indices) varReg(f.sym!!) else temp("i32")
        val x = if (indices) "" else varReg(f.sym!!)
        emit("%$i = const.i32 0")
        val test = newBlock("for")
        val body = newBlock("forbody")
        val cont = newBlock("forcont")
        val exit = newBlock("endfor")
        switchTo(test)
        val c = temp("bool")
        eBinary("lt.i32", c, i, len)
        emitBr(c, body, exit)
        switchTo(body)
        if (!indices) emitArrayLoad(x, arr, i, null, f.sym!!.type)
        loops.add((exit, cont))
        gen(f.body, "")
        loops.pop()
        switchTo(cont)
        eBinaryImm("add.i32", i, i, "1")
        emitJmp(test)
        switchTo(exit)
    }

    private fun lowerForRange(f: ForStmt) {
        val r = f.iterable as RangeExpr
        val k = r.start.type.kind
        val irT = opType(k)
        val down = r.rangeKind == RangeKind.DownTo

        val i = varReg(f.sym!!)
        gen(r.start, i)
        val last = temp(irT)
        gen(r.end, last)
        var step = ""
        val stepExpr = r.step
        if (stepExpr != null) {
            step = temp(irT)
            gen(stepExpr, step)
            val ok = newBlock("stepok")
            val bad = newBlock("badstep")
            val c = temp("bool")
            eBinaryImm(arithOpName(BinaryOp.Gt, k), c, step, "0")
            emitBr(c, ok, bad)
            switchTo(bad)
            val z = temp(irT)
            eBinaryImm(arithOpName(BinaryOp.Div, k), z, step, "0")
            switchTo(ok)
        }

        val body = newBlock("for")
        val cont = newBlock("forcont")
        val exit = newBlock("endfor")
        val needsPre = r.rangeKind == RangeKind.Until || stepExpr != null
        val pre = if (needsPre) newBlock("forinit") else body
        val c = temp("bool")
        val testOp = if (down) BinaryOp.Ge else if (r.rangeKind == RangeKind.Until) BinaryOp.Lt else BinaryOp.Le
        eBinary(arithOpName(testOp, k), c, i, last)
        emitBr(c, pre, exit)
        if (needsPre) switchTo(pre)
        if (r.rangeKind == RangeKind.Until) eBinaryImm(arithOpName(BinaryOp.Sub, k), last, last, "1")
        if (stepExpr != null) {
            val a = emitMod(if (down) i else last, step, k)
            val b = emitMod(if (down) last else i, step, k)
            val d = temp(irT)
            eBinary(arithOpName(BinaryOp.Sub, k), d, a, b)
            // (a - b) mod step. Unsigned a - b wraps when a < b, so it is
            // corrected from the operands instead of from its sign.
            var m = d
            if (k == SemTypeKind.UInt || k == SemTypeKind.ULong) {
                val less = temp("bool")
                eBinary(arithOpName(BinaryOp.Lt, k), less, a, b)
                val wrapped = newBlock("modwrap")
                val done = newBlock("modwrapped")
                emitBr(less, wrapped, done)
                switchTo(wrapped)
                eBinary(arithOpName(BinaryOp.Add, k), d, d, step)
                switchTo(done)
            } else {
                m = emitMod(d, step, k)
            }
            eBinary(arithOpName(if (down) BinaryOp.Add else BinaryOp.Sub, k), last, last, m)
        }
        switchTo(body)
        loops.add((exit, cont))
        gen(f.body, "")
        loops.pop()
        switchTo(cont)
        eBinary(arithOpName(BinaryOp.Eq, k), c, i, last)
        val inc = newBlock("forinc")
        emitBr(c, exit, inc)
        switchTo(inc)
        val stepOp = arithOpName(if (down) BinaryOp.Sub else BinaryOp.Add, k)
        if (k == SemTypeKind.Char) {
            val wide = temp("i32")
            if (!step.isEmpty()) eBinary(stepOp, wide, i, step)
            else eBinaryImm(stepOp, wide, i, "1")
            eUnary("i32.to.char", i, wide)
        } else if (!step.isEmpty()) {
            eBinary(stepOp, i, i, step)
        } else {
            eBinaryImm(stepOp, i, i, "1")
        }
        emitJmp(body)
        switchTo(exit)
    }

    // --- Constructors ---

    private fun lowerInitBody(self: String) {
        val fn = fnSym!!
        val c = fn.owner!!
        val par = c.parent
        val sargs = c.superArgs
        if (par != null && sargs != null) {
            if (anyNothing(sargs)) {
                genUntilNothing(sargs)
                return
            }
            val regs = ArrayList<String>()
            regs.add(self)
            val aRegs = lowerArgs(sargs, par.ctor!!)
            regs.addAll(aRegs)
            emitCall(par.initBody!!, "", regs)
        }
        val params = c.decl.params
        for (i in 0 until params.size()) {
            if (params[i].kind == CtorParamKind.Plain) continue
            val p = c.propsByName[params[i].name]!!
            emitFieldStore(self, p, lookupVar(fn.params[i]))
        }
        for (m in c.decl.members) {
            if (m.kind == ClassMemberKind.Property) {
                val pd = m.prop!!
                val p = c.propsByName[pd.name]!!
                val init = pd.init ?: continue  // lateinit: left null
                val mark = live.size()
                if (init.type.isNothing()) {
                    gen(init, "")
                } else {
                    val v = lower(init, irTypeOf(p.type!!))
                    emitFieldStore(self, p, v)
                }
                release(mark)
            } else if (m.kind == ClassMemberKind.Init) {
                genBlock(m.initBlock!!, "")
            }
        }
    }

    private fun lowerCtor() {
        val fn = fnSym!!
        val c = fn.owner!!
        val self = addLocalReg("this", irTypeOf(c.type), true)
        if (c.isStruct()) {
            // Stores into a local struct; the fields are the parameters.
            val r = temp(byrefIr(c.type))
            eUnary("ref.local", r, self)
            val params = c.decl.params
            for (i in 0 until params.size()) emitFieldStore(r, c.propsByName[params[i].name]!!, lookupVar(fn.params[i]))
            emitRet(self)
            return
        }
        vars[fn.thisVar!!] = self
        emit("%$self = new ${classIrRef(c)}${site()}")
        val ib = c.initBody
        if (ib != null) {
            val regs = ArrayList<String>()
            regs.add(self)
            for (p in fn.params) regs.add(lookupVar(p))
            emitCall(ib, "", regs)
            emitRet(self)
            return
        }
        if (c.isEnum) {
            emitFieldStore(self, c.propsByName["name"]!!, enumNameParam)
            emitFieldStore(self, c.propsByName["ordinal"]!!, enumOrdinalParam)
        }
        lowerInitBody(self)
        emitRet(self)
    }
}

private fun byrefIr(t: SemType): String = "byref<${irTypeOf(t)}>"

// --- Declaration metadata ---

// The `meta` line of a declaration; "" for a public source declaration.
private fun metaLine(visibility: String, kind: String, owner: String, file: String): String {
    if (visibility == "public" && kind.isEmpty() && owner.isEmpty() && file.isEmpty()) return ""
    val sb = StringBuilder()
    sb.append("meta ").append(visibility)
    if (!kind.isEmpty()) sb.append(" ").append(kind)
    if (!owner.isEmpty()) sb.append(" owner ").append(encodeIrString(owner))
    if (!file.isEmpty()) sb.append(" file ").append(encodeIrString(file))
    return sb.toString()
}

private fun visibilityName(isPrivate: Boolean, isInternal: Boolean): String =
    if (isPrivate) "private" else if (isInternal) "internal" else "public"

private fun classVisibility(c: ClassSym): String = visibilityName(c.isPrivate, c.decl.isInternal)

// Constructors, init bodies and generated methods are as visible as their class.
private fun funVisibility(fn: FunSym): String {
    val decl = fn.decl
    if (decl == null || fn.synthetic || fn.isCtor || fn.isInitBody) {
        val own = fn.owner
        return if (own != null) classVisibility(own) else "public"
    }
    return visibilityName(fn.isPrivate, decl.isInternal)
}

private fun propVisibility(p: PropSym): String {
    var isInternal = false
    val decl = p.decl
    if (decl != null) isInternal = decl.isInternal
    else for (param in p.owner.decl.params) if (param.name == p.name) isInternal = param.isInternal
    return visibilityName(p.isPrivate, isInternal)
}

// The file of a file-private top-level declaration.
private fun privateFile(program: Program, visibility: String, fileId: Int): String =
    if (visibility == "private" && fileId >= 0 && fileId < program.fileNames.size()) program.fileNames[fileId] else ""

private fun classMeta(program: Program, c: ClassSym): String {
    val v = classVisibility(c)
    val kind = if (c.decl.tuple != null) "tuple" else ""
    return metaLine(v, kind, "", privateFile(program, v, c.fileId))
}

private fun funMeta(program: Program, fn: FunSym): String {
    val v = funVisibility(fn)
    val own = fn.owner
    if (own != null) return metaLine(v, if (own.decl.tuple != null) "tuple" else "", "", "")
    return metaLine(v, "", "", privateFile(program, v, fn.fileId))
}

private fun globalMeta(program: Program, g: GlobalSym): String {
    val eo = g.enumOwner
    val decl = g.decl
    val v = if (eo != null) classVisibility(eo) else visibilityName(g.isPrivate, decl != null && decl.isInternal)
    return metaLine(v, "", "", privateFile(program, v, g.loc.file))
}

// A `module` line for every module with declarations in the output.
private fun addModuleLines(program: Program, mod: IrModule) {
    for (m in 0 until program.moduleNames.size()) {
        if (if (program.emitModule >= 0) m != program.emitModule else m == program.externalModule) continue
        val sb = StringBuilder()
        sb.append("module ").append(encodeIrString(program.moduleNames[m]))
        sb.append(" ").append(encodeIrString(program.moduleVersions[m]))
        val deps = program.moduleDeps[m]
        for (i in 0 until deps.size()) {
            sb.append(if (i == 0) " deps " else ", ").append(encodeIrString(deps[i]))
        }
        // The implicit `app`: unprefixed, and it sees every module.
        if (m != 0 && !program.moduleRestricted[m]) sb.append(" implicit")
        mod.modules.add(sb.toString())
    }
}

// The class of the boxes of the struct of IR type `struct<S>`.
private fun boxClassName(structIr: String): String = "${structIr.substring(7, structIr.length - 1)}.__box"

// Whether struct `c` or one nested in it declares its own equality (`hash`:
// its own `hashCode`), which the runtime's field by field one cannot call.
private fun hasCustomEquality(c: ClassSym, hash: Boolean): Boolean {
    if (declaredMethod(c, if (hash) "hashCode" else "__equals") != null) return true
    for (p in c.props) {
        val t = p.type!!
        if (t is StructType && hasCustomEquality(t.cls, hash)) return true
    }
    return false
}

private fun declaredMethod(c: ClassSym, name: String): FunSym? {
    val m = c.methodsByName[name] ?: return null
    return if (m.synthetic) null else m
}

// The methods struct `c` gets from ValueType, and the functions its IR
// declaration names if its equality is custom (docs/ir.md "Equality and
// hashing").
private fun lowerValueTypeMethods(program: Program, c: ClassSym, st: IrStruct, out: ArrayList<IrFunction>) {
    val self = irTypeOf(c.type)
    val byref = byrefIr(c.type)
    for (name in valueTypeMethodNames()) {
        val m = c.methodsByName[name] ?: continue
        if (!m.synthetic) continue
        val wf = IrFunction(m.irName, irTypeOf(m.ret!!), false)
        wf.meta = metaLine(classVisibility(c), "structMethod", c.irBase(), "")
        wf.params.add(IrReg("this", byref))
        wf.locals.add(IrReg("r", irTypeOf(m.ret!!)))
        val entry = IrBlock("entry")
        if (name == "toString") {
            var shown = c.irBase()
            val close = shown.indexOf("]")  // '[module]'
            if (close >= 0) shown = shown.substring(close + 1, shown.length)
            entry.instrs.add("%r = const.str ${encodeIrString(shown)}")
        } else {
            wf.locals.add(IrReg("v", self))
            entry.instrs.add("%v = ref.load.t %this")
            if (name == "equals") {
                wf.params.add(IrReg("other", self))
                entry.instrs.add("%r = call.t Any::equals[ref<Any>](%v, %other)")
            } else {
                entry.instrs.add("%r = call.t Any::hashCode[](%v)")
            }
        }
        entry.instrs.add("ret %r")
        wf.blocks.add(entry)
        out.add(wf)
    }
    if (hasCustomEquality(c, false)) {
        val fn = structEqualsFn(c)
        st.lines.add("  equals ${fn.name}[$self, $self]")
        out.add(fn)
    }
    if (hasCustomEquality(c, true)) {
        val fn = structHashFn(c)
        st.lines.add("  hash ${fn.name}[$self]")
        out.add(fn)
    }
}

private fun valueTypeMethodNames(): ArrayList<String> {
    val names = ArrayList<String>()
    names.add("equals")
    names.add("hashCode")
    names.add("toString")
    return names
}

// `%<dst> = <field p of the struct register %a>`, with `%<dst>_at` its byref.
private fun loadStructField(wf: IrFunction, b: IrBlock, c: ClassSym, p: PropSym, a: String, dst: String) {
    val t = p.type!!
    wf.locals.add(IrReg("${dst}_in", byrefIr(c.type)))
    wf.locals.add(IrReg("${dst}_at", byrefIr(t)))
    wf.locals.add(IrReg(dst, irTypeOf(t)))
    b.instrs.add("%${dst}_in = ref.local %$a")
    b.instrs.add("%${dst}_at = ref.field %${dst}_in, ${classIrRef(c)}::${p.name}")
    b.instrs.add("%$dst = ref.load.${storageSuffixOf(t)} %${dst}_at")
}

private fun structEqualsFn(c: ClassSym): IrFunction {
    val self = irTypeOf(c.type)
    val wf = IrFunction("${c.irBase()}::__structEquals", "bool", false)
    wf.meta = metaLine(classVisibility(c), "structEquals", c.irBase(), "")
    wf.params.add(IrReg("a", self))
    wf.params.add(IrReg("b", self))
    wf.locals.add(IrReg("r", "bool"))
    var cur = IrBlock("entry")
    wf.blocks.add(cur)
    val own = declaredMethod(c, "__equals")
    if (own != null) {
        wf.locals.add(IrReg("self", byrefIr(c.type)))
        cur.instrs.add("%self = ref.local %a")
        cur.instrs.add("%r = call ${irFunctionRef(own)}(%self, %b)")
        cur.instrs.add("ret %r")
        return wf
    }
    for (i in 0 until c.props.size()) {
        val p = c.props[i]
        loadStructField(wf, cur, c, p, "a", "x$i")
        loadStructField(wf, cur, c, p, "b", "y$i")
        cur.instrs.add("%r = call.t Any::equals[ref<Any>](%x$i, %y$i)")
        cur.instrs.add("br %r, next$i, differ")
        cur = IrBlock("next$i")
        wf.blocks.add(cur)
    }
    cur.instrs.add("ret %r")
    val differ = IrBlock("differ")
    differ.instrs.add("ret %r")
    wf.blocks.add(differ)
    return wf
}

private fun structHashFn(c: ClassSym): IrFunction {
    val self = irTypeOf(c.type)
    val wf = IrFunction("${c.irBase()}::__structHash", "u64", false)
    wf.meta = metaLine(classVisibility(c), "structHash", c.irBase(), "")
    wf.params.add(IrReg("a", self))
    wf.locals.add(IrReg("r", "u64"))
    val entry = IrBlock("entry")
    wf.blocks.add(entry)
    val own = declaredMethod(c, "hashCode")
    if (own != null) {
        wf.locals.add(IrReg("self", byrefIr(c.type)))
        entry.instrs.add("%self = ref.local %a")
        entry.instrs.add("%r = call ${irFunctionRef(own)}(%self)")
        entry.instrs.add("ret %r")
        return wf
    }
    // As the runtime's: 1, then h * 31 + hash(field).
    wf.locals.add(IrReg("h", "i64"))
    wf.locals.add(IrReg("k", "i64"))
    wf.locals.add(IrReg("s", "i64"))
    entry.instrs.add("%h = const.i64 1")
    entry.instrs.add("%k = const.i64 31")
    for (i in 0 until c.props.size()) {
        loadStructField(wf, entry, c, c.props[i], "a", "x$i")
        entry.instrs.add("%r = call.t Any::hashCode[](%x$i)")
        entry.instrs.add("%s = u64.to.i64 %r")
        entry.instrs.add("%h = mul.i64 %h, %k")
        entry.instrs.add("%h = add.i64 %h, %s")
    }
    entry.instrs.add("%r = i64.to.u64 %h")
    entry.instrs.add("ret %r")
    return wf
}

// The box of struct `c`: a class under ValueType whose Any methods forward to
// the struct's.
private fun boxClass(program: Program, c: ClassSym, out: ArrayList<IrFunction>): IrClass {
    val parent = program.valueTypeClass!!
    val self = irTypeOf(c.type)
    val box = boxClassName(self)
    val boxRef = "ref<$box>"
    val ic = IrClass(box, false, false, classIrRef(parent))
    ic.meta = metaLine(classVisibility(c), "structBox", c.irBase(), "")
    ic.fields.add(IrField("value", self, false))
    for (vs in parent.vtable) {
        val ret = irTypeOf(vs.decl.ret!!)
        var imp = vs.impl.irName
        var impRef = irFunctionRef(vs.impl)
        var generated = false
        if (vs.decl.name == "equals" || vs.decl.name == "hashCode" || vs.decl.name == "toString") {
            generated = true
            imp = "$box::${vs.decl.name}"
            val wf = IrFunction(imp, ret, false)
            wf.meta = ic.meta
            wf.params.add(IrReg("this", boxRef))
            wf.locals.add(IrReg("r", ret))
            val entry = IrBlock("entry")
            wf.blocks.add(entry)
            if (vs.name == "toString") {
                wf.locals.add(IrReg("v", byrefIr(c.type)))
                entry.instrs.add("%v = ref.field %this, $box::value")
                entry.instrs.add("%r = call ${irFunctionRef(c.methodsByName["toString"]!!)}(%v)")
                entry.instrs.add("ret %r")
            } else if (vs.name == "hashCode") {
                wf.locals.add(IrReg("v", self))
                entry.instrs.add("%v = field.load.t %this, $box::value")
                entry.instrs.add("%r = call.t Any::hashCode[](%v)")
                entry.instrs.add("ret %r")
            } else {
                wf.params.add(IrReg("other", "ref<Any>"))
                wf.locals.add(IrReg("o", boxRef))
                wf.locals.add(IrReg("a", self))
                wf.locals.add(IrReg("b", self))
                entry.instrs.add("%r = is.type %other, $boxRef")
                entry.instrs.add("br %r, same, differ")
                val same = IrBlock("same")
                same.instrs.add("%o = cast %other, $boxRef")
                same.instrs.add("%a = field.load.t %this, $box::value")
                same.instrs.add("%b = field.load.t %o, $box::value")
                same.instrs.add("%r = call.t Any::equals[ref<Any>](%a, %b)")
                same.instrs.add("ret %r")
                val differ = IrBlock("differ")
                differ.instrs.add("ret %r")
                wf.blocks.add(same)
                wf.blocks.add(differ)
            }
            val genSig = ArrayList<String>()
            genSig.add(boxRef)
            if (vs.decl.name == "equals") genSig.add("ref<Any>")
            impRef = "${imp}${openIrSignature(genSig)}"
            out.add(wf)
        }
        if (generated) ic.overrides.add(IrOverride(irDeclaringClass(vs.decl), vs.decl.definition().name, irVirtualSig(vs.decl), impRef))
    }
    return ic
}

// Whether `vs` is Any's `equals`, which a class with an `operator fun equals` replaces by a generated dispatcher.
private fun isEqualsDispatchSlot(program: Program, c: ClassSym, vs: VSlotSym): Boolean {
    val any = program.anyClass
    return any != null && !c.isInterface && c !== any && vs.name == "equals" && vs.impl.owner === any
}

private fun ifaceImplRef(imp: FunSym?): String = if (imp != null && !imp.isAbstract) irFunctionRef(imp) else ""

// The implementation of slot `vs` in class `c` as the IR names it: "" if abstract. An interface's is its default.
private fun vtableImplRef(program: Program, c: ClassSym, vs: VSlotSym): String {
    if (vs.impl.isAbstract) return ""
    if (isEqualsDispatchSlot(program, c, vs)) {
        val intro = equalityIntroducer(c)
        if (intro != null) return equalsDispatchRef(intro)
    }
    return irFunctionRef(vs.impl)
}

fun lowerProgram(program: Program): IrModule {
    val reach = Reachability(program)
    reach.run()

    val mod = IrModule()
    addModuleLines(program, mod)
    // Each separately compiled module has its own cell class.
    if (program.emitModule >= 0) cellClass = "${program.irPrefixOfModule(program.emitModule)}__kit_cell"
    // A module-qualified `main` (`[demo-app]main`) is named as the entry.
    for (f in program.funs) {
        if (f.owner == null && f.name == "main" && f.irName != "main" && !f.isInstance && program.emits(f.fileId))
            mod.entry = irFunctionRef(f)
    }
    if (reach.usesCell) {
        val cell = IrClass("$cellClass<T>", false, false, "")
        cell.fields.add(IrField("v", "T", false))
        // Public: unprefixed, it serves every module lowered together.
        cell.meta = metaLine("public", "cell", "", "")
        mod.classes.add(cell)
    }
    val emittedGlobals = ArrayList<GlobalSym>()
    val irGlobal = { g: GlobalSym ->
        val ig = IrGlobal(g.ir(), irTypeOf(g.type!!), "${globalInitName(program, g)}[]")
        ig.meta = globalMeta(program, g)
        ig
    }
    // Order: enum singletons, then enum entries arrays, then user globals.
    for (g in program.globals) {
        if (g.enumOwner != null && !g.isEnumEntriesArray && reach.has(g) && program.emits(g.loc.file)) {
            mod.globals.add(irGlobal(g))
            emittedGlobals.add(g)
        }
    }
    for (g in program.globals) {
        if (g.isEnumEntriesArray && reach.has(g) && program.emits(g.loc.file)) {
            mod.globals.add(irGlobal(g))
            emittedGlobals.add(g)
        }
    }
    for (g in program.globals) {
        if (g.enumOwner == null && reach.has(g) && program.emits(g.loc.file)) {
            mod.globals.add(irGlobal(g))
            emittedGlobals.add(g)
        }
    }

    val generatedFns = ArrayList<IrFunction>()
    for (c in program.classes) {
        if (!reach.has(c) || !program.emits(c)) continue
        if (c.isStruct()) {
            val st = IrStruct(c.irBase(), c.structSize, c.structAlign)
            st.meta = classMeta(program, c)
            for (p in c.props) {
                val fieldMeta = metaLine(propVisibility(p), "", "", "")
                if (!fieldMeta.isEmpty()) st.lines.add("  $fieldMeta")
                st.lines.add("  field ${p.name}: ${irTypeOf(p.type!!)} at ${c.structOffsets[p.index]}")
            }
            lowerValueTypeMethods(program, c, st, generatedFns)
            mod.classes.add(boxClass(program, c, generatedFns))
            mod.structs.add(st)
            continue
        }
        val par = c.parent
        val ic = IrClass(c.irBase() + irTypeParamsText(c.typeParams, 0), c.isInterface, c.isAbstract || c.isSealed,
            if (par != null) classIrRef(par) else "")
        ic.meta = classMeta(program, c)
        if (c.isInterface) {
            for (si in c.interfaces) ic.superInterfaces.add(classIrRef(si))
        }
        for (p in c.props) {
            val t = p.type!!
            val st = irTypeOf(if (p.isLateinit()) program.types.nullable(t) else t)
            val field = IrField(p.name, st, p.isVal)
            field.meta = metaLine(propVisibility(p), "", "", "")
            ic.fields.add(field)
        }
        // Slots before the parent's count are inherited: only the ones this class reimplements are listed
        // (`override`); the others are declared (`virtual`).
        val inherited = if (par != null) par.vtable.size() else 0
        for (k in 0 until c.vtable.size()) {
            val vs = c.vtable[k]
            val imp = vtableImplRef(program, c, vs)
            if (k < inherited) {
                if (imp != vtableImplRef(program, par!!, par.vtable[k])) {
                    ic.overrides.add(IrOverride(irDeclaringClass(vs.decl), vs.decl.definition().name, irVirtualSig(vs.decl), imp))
                    if (isEqualsDispatchSlot(program, c, vs) && equalityIntroducer(c) === c) generatedFns.add(equalsDispatch(c))
                }
                continue
            }
            val ps = ArrayList<String>()
            for (p in vs.decl.params) ps.add(irTypeOf(p.type))
            val vm = IrVMethod(vs.decl.name, ps, irTypeOf(vs.decl.ret!!), imp)
            vm.meta = metaLine(funVisibility(vs.decl), "", "", "")
            ic.vdecls.add(vm)
            if (isEqualsDispatchSlot(program, c, vs) && equalityIntroducer(c) === c) generatedFns.add(equalsDispatch(c))
        }
        // Only the entries that differ from what the linker fills in are listed: the parent's implementation of the
        // same interface instantiation, else the interface's own default.
        if (!c.isInterface) {
            for (iface in c.allInterfaces) {
                val ii = IrIfaceImpl(classIrRef(iface))
                val inheritedFrom = if (par != null && par.allInterfaces.contains(iface)) par else null
                for (ivs in iface.vtable) {
                    val imp = ifaceImplRef(findIfaceImpl(c, ivs))
                    val implicit = ifaceImplRef(
                        if (inheritedFrom != null) findIfaceImpl(inheritedFrom, ivs) else ivs.impl)
                    if (imp != implicit) {
                        ii.entries.add(IrIfaceEntry(ivs.decl.definition().name, irVirtualSig(ivs.decl), imp))
                    }
                }
                ic.ifaceImpls.add(ii)
            }
        }
        mod.classes.add(ic)
    }

    val extraFns = ArrayList<IrFunction>()
    // Lazy initialization (docs/modules.md): one initializer per source file
    // for its top-level properties, one per enum class for its entries; the
    // runtime runs it on the first access to one of its globals.
    val initNames = ArrayList<String>()
    val initGroups = ArrayList<ArrayList<GlobalSym>>()
    for (g in emittedGlobals) {
        val name = globalInitName(program, g)
        var k = 0
        while (k < initNames.size() && initNames[k] != name) k++
        if (k == initNames.size()) {
            initNames.add(name)
            initGroups.add(ArrayList<GlobalSym>())
        }
        initGroups[k].add(g)
    }
    for (k in 0 until initNames.size()) {
        val init = FnLowerer(
            program, null, initNames[k], "void", initNames[k], SuffixCounter(0), extraFns, ArrayList<TypeParamSym>()
        ).runInit(initGroups[k])
        init.meta = metaLine("internal", "globalInit", "", "")
        mod.functions.add(init)
    }

    for (fn in program.funs) {
        val own = fn.owner
        if (!reach.has(fn) || !(if (own != null) program.emits(own) else program.emits(fn.fileId))) continue
        if (fn.isAbstract) continue
        if (fn.isCtor && own != null && (own.isAbstract || own.isSealed || own.isInterface)) continue
        if (fn.isExternal) {
            val ef = IrFunction(fn.irName, irTypeOf(fn.ret!!), true)
            for (p in fn.params) ef.params.add(IrReg(p.name, irTypeOf(p.type)))
            ef.meta = funMeta(program, fn)
            val decl = fn.decl
            if (decl != null) ef.native = decl.nativeName
            mod.functions.add(ef)
            continue
        }
        val lf = FnLowerer(
            program, fn, fn.irName, irTypeOf(fn.ret!!), fn.irName, SuffixCounter(0), extraFns, funAllTypeParams(fn)
        ).run()
        lf.typeParams = funTypeParamsText(fn)
        lf.meta = funMeta(program, fn)
        mod.functions.add(lf)
    }
    mod.functions.addAll(extraFns)
    mod.functions.addAll(generatedFns)

    return mod
}

// The lazy initializer of global `g`: `<Enum>::__init` for enum entries,
// else `[module]__init.<file id>` for the top-level properties of its file.
fun globalInitName(program: Program, g: GlobalSym): String {
    val eo = g.enumOwner
    if (eo != null) return "${eo.irBase()}::__init"
    return "${program.irPrefixOfFile(g.loc.file)}__init.${g.loc.file}"
}

// The type parameters of a function's IR header: a method of a generic
// class has its class's as `this` parameters (a constructor as plain ones),
// then its own.
private fun funTypeParamsText(fn: FunSym): String {
    val own = fn.owner
    if (own == null || !own.isGenericDef()) return irTypeParamsText(fn.ownTypeParams, 0)
    val tps = ArrayList<TypeParamSym>()
    tps.addAll(own.typeParams)
    tps.addAll(fn.ownTypeParams)
    return irTypeParamsText(tps, if (fn.isCtor) 0 else own.typeParams.size())
}

// The class that gives `c` its `operator fun equals`: the topmost one in its
// superclass chain that has one. It carries the generated `equals(Any)`.
private fun equalityIntroducer(c: ClassSym): ClassSym? {
    if (c.equality == null) return null
    var cur = c
    while (true) {
        val par = cur.parent ?: return cur
        if (par.equality == null) return cur
        cur = par
    }
}

private fun equalsDispatchName(c: ClassSym): String = "${c.irBase()}::__dispatchEquals"

private fun equalsDispatchRef(c: ClassSym): String =
    "${equalsDispatchName(c)}[${openIrType(c.type, c.typeParams)}, ref<Any>]"

// `%r = <call of c's operator equals>(%this, %o)`.
private fun equalsCall(c: ClassSym, fn: FunSym): String {
    if (c.isInterface) {
        var so = c
        if (!c.vtableByName.containsKey("__equals")) {
            for (si in c.allInterfaces) if (so === c && si.vtableByName.containsKey("__equals")) so = si
        }
        return "%r = call.iface ${classIrRef(so)}::${irVirtualRef(fn)}(%this, %o)"
    }
    val slot = c.vtableByName["__equals"]
    if (slot != null && c.isInheritable()) {
        return "%r = call.virt ${classIrRef(declaringAncestor(c, slot.decl))}::${irVirtualRef(slot.decl)}(%this, %o)"
    }
    val target = if (slot != null) slot.impl else fn
    return "%r = call ${irCallRef(target)}(%this, %o)"
}

// `equals(Any)` of `c`: false unless the argument is of the parameter type of
// its `operator fun equals`, which is then called.
private fun equalsDispatch(c: ClassSym): IrFunction {
    val fn = c.equality!!
    val target = irNonNull(irTypeOf(fn.params[0].type))
    val wf = IrFunction(equalsDispatchName(c), "bool", false)
    val kind = if (c.decl.tuple != null) "tuple" else "equalityDispatch"
    wf.meta = metaLine(classVisibility(c), kind, c.irBase(), "")
    wf.typeParams = irTypeParamsText(c.typeParams, c.typeParams.size())
    wf.params.add(IrReg("this", irTypeOf(c.type)))
    wf.params.add(IrReg("other", "ref<Any>"))
    wf.locals.add(IrReg("t", "bool"))
    wf.locals.add(IrReg("o", target))
    wf.locals.add(IrReg("r", "bool"))
    val entry = IrBlock("entry")
    entry.instrs.add("%t = is.type %other, $target")
    entry.instrs.add("br %t, same, differ")
    val same = IrBlock("same")
    same.instrs.add("%o = cast %other, $target")
    same.instrs.add(equalsCall(c, fn))
    same.instrs.add("ret %r")
    val differ = IrBlock("differ")
    differ.instrs.add("%r = const.bool false")
    differ.instrs.add("ret %r")
    wf.blocks.add(entry)
    wf.blocks.add(same)
    wf.blocks.add(differ)
    return wf
}
