// Convert checked types and symbols to IR, preserving open signatures and nullability.

import kit.collection.*
import kit.core.*

fun irTypeOf(t: SemType): IrType {
    val cached = t.irCache
    if (cached != null) return cached
    val built = computeIrType(t, null)
    t.irCache = built
    return built
}

internal fun computeIrType(t: SemType, tps: ArrayList<TypeParamSym>?): IrType = when (t.kind) {
    SemTypeKind.Int, SemTypeKind.Char, SemTypeKind.Byte, SemTypeKind.Long, SemTypeKind.UByte,
    SemTypeKind.Short, SemTypeKind.UShort, SemTypeKind.UInt, SemTypeKind.ULong,
    SemTypeKind.Double, SemTypeKind.Boolean -> IrNamed(t.kind.irName, t.nullable)
    SemTypeKind.String, SemTypeKind.Class, SemTypeKind.Array, SemTypeKind.Func,
    SemTypeKind.Any -> IrRefType(irInnerTypeIn(t, tps), false)
    SemTypeKind.Null -> IrRefType(null, true)
    SemTypeKind.Struct -> irInnerTypeIn(t, tps)
    SemTypeKind.Param -> IrParamType(paramIrName(t as ParamType, tps), t.nullable)
    else -> IrNamed("void", false)
}

// The name of a type parameter: its own name in closed types. An open
// signature names the declaration's parameters by name when they belong to
// `tps`, and by index otherwise (structured linking L1).
private fun paramIrName(t: ParamType, tps: ArrayList<TypeParamSym>?): String {
    if (tps == null) return t.baseName()
    for (i in 0 until tps.size()) if (tps[i] === t.tp) return t.tp.name
    return stringOf(t.tp.index)
}

// Only lowering knows how to erase error parameters and specialize a checked class.
internal object LowerNames {
    fun ofClass(c: ClassSym): IrQualName {
        if (c.genericTemplate == null) return IrQualName.simple(c.irBase())
        return IrQualName(c.irBase(), irTypeArgsValue(c.runtimeTypeArgs()))
    }

    fun closure(name: String, tps: ArrayList<TypeParamSym>): IrQualName {
        val args = ArrayList<IrType>()
        for (tp in tps) if (!tp.isError) args.add(IrParamType(tp.name, false))
        return IrQualName(name, args)
    }

    fun inSignature(c: ClassSym, tps: ArrayList<TypeParamSym>?): String {
        if (tps == null) return classIrRef(c)
        return IrQualName(c.irBase(), irTypeArgsIn(c.runtimeTypeArgs(), tps)).render()
    }
}

// The IR spelling of class `c` in operands and types: `Box`, `Box<T>`, `Map<String, i32>`.
fun classIrRef(c: ClassSym): String {
    if (!c.irRefCache.isEmpty()) return c.irRefCache
    c.irRefCache = LowerNames.ofClass(c).render()
    return c.irRefCache
}

fun irTypeArgsValue(args: ArrayList<SemType>): ArrayList<IrType> = irTypeArgsIn(args, null)

// `void` for Unit and Nothing, else the inner type.
private fun irRegTypeIn(t: SemType, tps: ArrayList<TypeParamSym>?): IrType = when (t.kind) {
    SemTypeKind.Unit, SemTypeKind.Nothing -> IrNamed("void", false)
    else -> irInnerTypeIn(t, tps)
}

// The IR type of `t` inside ref<...>, as a struct field, or as an element.
fun irInnerType(t: SemType): IrType = irInnerTypeIn(t, null)

// Type arguments of an open signature or closed type, in order.
internal fun irTypeArgsIn(args: ArrayList<SemType>, tps: ArrayList<TypeParamSym>?): ArrayList<IrType> {
    val out = ArrayList<IrType>()
    for (a in args) out.add(irInnerTypeIn(a, tps))
    return out
}

// Nullability shows as `?` on the name.
internal fun irInnerTypeIn(t: SemType, tps: ArrayList<TypeParamSym>?): IrType {
    if (t.kind == SemTypeKind.Null) return IrRefType(null, true)
    val flag = t.nullable
    return when (t) {
        is ClassType -> IrNamed(LowerNames.inSignature(t.cls, tps), flag)
        is ParamType -> IrParamType(paramIrName(t, tps), flag)
        is StructType -> IrStructType(LowerNames.inSignature(t.cls, tps), flag)
        is ArrayType -> IrArrayType(t.arrayKind.typeName, irInnerTypeIn(t.elem, tps), flag)
        is FuncType -> {
            val params = ArrayList<IrType>()
            for (p in t.params) params.add(irRegTypeIn(p, tps))
            IrFuncType(params, irRegTypeIn(t.ret, tps), flag, t.errors != null)
        }
        is RangeType -> IrNamed("void", flag)
        is SimpleType -> IrNamed(t.kind.irName, flag)
    }
}

// The IR type of a value of type `t` under the open signature `tps`.
internal fun openIrTypeValue(t: SemType, tps: ArrayList<TypeParamSym>): IrType = computeIrType(t, tps)

// The op suffix for storage of type `t`: `.t` for an unbounded type
// parameter or its `?` (the width depends on the instantiation), `.ref` for a
// bounded one.
fun storageSuffixOf(t: SemType): String {
    if (t.isParam()) return if (t.isOpaqueParam()) "t" else "ref"
    return irTypeOf(t).storageSuffix()
}

// The type parameters of `tps`; the first `numThis` are bound by the receiver.
fun irTypeParams(tps: ArrayList<TypeParamSym>, numThis: Int): ArrayList<IrTypeParam> {
    val out = ArrayList<IrTypeParam>()
    for (i in 0 until tps.size()) {
        if (tps[i].isError) continue  // erased to `Error`
        val bound = tps[i].bound
        out.add(IrTypeParam(tps[i].name, if (bound == null) null else irTypeOf(bound), i < numThis))
    }
    return out
}

// Alias kept for call sites that already build IrType values.
fun irTypeValueOf(t: SemType): IrType = irTypeOf(t)
