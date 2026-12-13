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
            val receiver = openIrTypeOf(tv.type, tps)
            parts.add(if (tv.type.isStruct()) "byref<$receiver>" else receiver)
        }
        if (d.isCtor && d.owner!!.isEnum) {
            parts.add("ref<String>")
            parts.add("i32")
        }
    }
    for (p in d.params) parts.add(openIrTypeOf(p.type, tps))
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
