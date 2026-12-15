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
    for (tp in tps) {
        if (tp.isError) continue
        if (sb.length > 1) sb.append(", ")
        sb.append("#${tp.name}")
    }
    if (sb.length == 1) return ""
    sb.append(">")
    return sb.toString()
}

internal fun openIrSignature(parts: ArrayList<IrType>): String = IrSignature(parts).render()

// A direct function signature includes the receiver and hidden enum
// constructor parameters; a virtual declaration signature excludes both.
private fun openIrFunctionSignature(fn: FunSym, direct: Boolean): IrSignature {
    val d = fn.definition()
    val tps = funAllTypeParams(d)
    val parts = ArrayList<IrType>()
    if (direct) {
        val tv = d.thisVar
        if (tv != null && !d.isCtor) {
            val receiver = openIrTypeValue(tv.type, tps)
            parts.add(if (tv.type.isStruct()) IrByrefType(receiver) else receiver)
        }
        if (d.isCtor && d.owner!!.isEnum) {
            parts.add(IrRefType(IrNamed("String", false), false))
            parts.add(IrNamed("i32", false))
        }
    }
    for (p in d.params) parts.add(openIrTypeValue(p.type, tps))
    return IrSignature(parts)
}

// The stable KIR reference to the open definition selected for `fn`.
fun irFunctionRef(fn: FunSym): String = irFunctionTarget(fn).render()

internal fun irFunctionTarget(fn: FunSym): IrDeclTarget {
    val d = fn.definition()
    return IrDeclTarget(IrQualName(d.irName, ArrayList<IrType>()), openIrFunctionSignature(d, true))
}

internal fun irCallRef(fn: FunSym): String = irCallTarget(fn).render()

internal fun irCallTarget(fn: FunSym): IrDeclTarget {
    val d = fn.definition()
    return IrDeclTarget(IrQualName(d.irName, irTypeArgsValue(fn.callTypeArgs())), openIrFunctionSignature(d, true))
}

internal fun irVirtualRef(fn: FunSym): String {
    val d = fn.definition()
    return "${d.name}${openIrFunctionSignature(d, false).render()}"
}

// The member `fn` as a virtual call on `owner` (an interface or class spelling).
internal fun irVirtualTarget(owner: String, fn: FunSym): IrMemberTarget {
    val d = fn.definition()
    return IrMemberTarget(owner, d.name, openIrFunctionSignature(d, false))
}

// The same for a call of `called`, whose own type arguments a generic method's call also names.
internal fun irVirtualTarget(owner: String, slot: FunSym, called: FunSym): IrMemberTarget {
    val target = irVirtualTarget(owner, slot)
    target.typeArgs = irTypeArgsValue(called.runtimeOwnTypeArgs())
    return target
}

// The open signature of the virtual declaration `fn`, in its declaring class.
internal fun irVirtualSig(fn: FunSym): String = irVirtualSignature(fn).render()

internal fun irVirtualSignature(fn: FunSym): IrSignature = openIrFunctionSignature(fn.definition(), false)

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
