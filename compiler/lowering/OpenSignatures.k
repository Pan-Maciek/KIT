// Open function signatures and stable KIR call references.

internal fun funAllTypeParams(fn: FunSym?): ArrayList<TypeParamSym> {
    val out = ArrayList<TypeParamSym>()
    if (fn == null) return out
    val own = fn.owner
    if (own != null && own.isGenericDef()) out.addAll(own.typeParams)
    out.addAll(fn.ownTypeParams)
    return out
}

internal fun irEnclosingTypeArgs(tps: ArrayList<TypeParamSym>): String {
    if (tps.isEmpty()) return ""
    val sb = StringBuilder()
    sb.append("<")
    for (i in 0 until tps.size()) {
        if (i > 0) sb.append(", ")
        sb.append("#${tps[i].name}")
    }
    sb.append(">")
    return sb.toString()
}

// Open signature types name the declaration's own type parameters (class
// first, then the method's), independently of call-site substitution. The
// linker resolves the names against the declaration the signature identifies
// (structured linking L1), so a name is always that declaration's name.
private fun openIrParam(tp: TypeParamSym, tps: ArrayList<TypeParamSym>): String {
    for (i in 0 until tps.size()) if (tps[i] === tp) return "#${tp.name}"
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

internal fun openIrType(t: SemType, tps: ArrayList<TypeParamSym>): String = when (t.kind) {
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

internal fun openIrSignature(parts: ArrayList<String>): String {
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

internal fun irCallRef(fn: FunSym): String {
    val d = fn.definition()
    return IrQualName(d.irName, irTypeArgsValue(fn.callTypeArgs())).render() + openIrFunctionSignature(d, true)
}

internal fun irVirtualRef(fn: FunSym): String {
    val d = fn.definition()
    return "${d.name}${openIrFunctionSignature(d, false)}"
}

// The open signature of the virtual declaration `fn`, in its declaring class.
internal fun irVirtualSig(fn: FunSym): String = openIrFunctionSignature(fn.definition(), false)

// The ancestor of `c` (or `c`) that declares the virtual method `fn`, with its type arguments. A call names it, so
// that it cannot be taken for a method with the same open signature declared further down.
internal fun declaringAncestor(c: ClassSym, fn: FunSym): ClassSym {
    val base = irDeclaringClass(fn)
    var cur: ClassSym? = c
    while (cur != null) {
        if (cur.irBase() == base) return cur
        cur = cur.parent
    }
    return c
}

// The class that declares the virtual method `fn` (without type arguments).
internal fun irDeclaringClass(fn: FunSym): String = fn.definition().owner!!.irBase()
