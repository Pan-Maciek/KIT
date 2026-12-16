// Verifier state, type representation helpers, well-formedness, substitution,
// bounds, assignability, subtyping, and storage-class rules.

import kit.collection.*
import kit.core.*

val kVerifyMaxStructSize: UInt = 4096u
val kVerifyMaxRegs: Int = 65535


class VerifyVSlot(
    val name: String,
    var impl: String,
    var implIndex: Int,
    val ret: IrType,
    val params: ArrayList<IrType>,
    val declClass: Int,
    val declSig: String,
    val sig: String,
    // A generic method's own parameters, named `$j`; bounds are in the table's class context.
    val typeParams: ArrayList<IrTypeParam>,
    val fallible: Boolean
)

class VerifyIfaceImpl(
    val iface: String,
    val ifaceIndex: Int,
    val ifaceArgs: ArrayList<IrType>,
    val impls: ArrayList<String>,
    val implIndices: ArrayList<Int>
)

class VerifyClassInfo(
    val superInterfaceIndices: ArrayList<Int>,
    val vtable: ArrayList<VerifyVSlot>,
    val ifaceImpls: ArrayList<VerifyIfaceImpl>
)

class VerifyFnInfo(
    val callCalleeIndices: ArrayList<Int>,
    val callSlotIndices: ArrayList<Int>,
    val memberClassIndices: ArrayList<Int>,
    val memberStructIndices: ArrayList<Int>,
    val memberFieldIndices: ArrayList<Int>,
    val globalIndices: ArrayList<Int>
)

class VerifyIndex(val at: Int)

class VerifyContext(val img: ImgImage) {
    val errors: ArrayList<String> = ArrayList<String>()
    var fn: ImgFunction? = null
    var fnIndex: Int = -1
    var block: ImgBlock? = null
    var instr: ImgInstr? = null
    var ctx: ArrayList<IrTypeParam>? = null

    val globalMap: HashMap<String, VerifyIndex> = HashMap<String, VerifyIndex>()
    val structMap: HashMap<String, VerifyIndex> = HashMap<String, VerifyIndex>()
    val classMap: HashMap<String, VerifyIndex> = HashMap<String, VerifyIndex>()
    val fnNames: HashMap<String, VerifyIndex> = HashMap<String, VerifyIndex>()
    val fnOverloaded: HashSet<String> = HashSet<String>()
    val fnKeys: HashMap<String, VerifyIndex> = HashMap<String, VerifyIndex>()
    val fnSigs: ArrayList<String> = ArrayList<String>()

    val classInfos: ArrayList<VerifyClassInfo> = ArrayList<VerifyClassInfo>()
    val structEqualsIndices: ArrayList<Int> = ArrayList<Int>()
    val structHashIndices: ArrayList<Int> = ArrayList<Int>()
    val fnInfos: ArrayList<VerifyFnInfo> = ArrayList<VerifyFnInfo>()
    // Function index -> the immortal class whose `init` it is.
    val immortalInits: HashMap<Int, VerifyIndex> = HashMap<Int, VerifyIndex>()

    // The immortal class the current function initializes, or -1.
    fun immortalInitClass(): Int {
        val idx = immortalInits[fnIndex]
        return if (idx == null) -1 else idx.at
    }

    fun error(msg: String) {
        val f = fn
        if (f == null) {
            errors.add(msg)
            return
        }
        val sb = StringBuilder()
        sb.append("function '")
        sb.append(f.name)
        sb.append("'")
        val b = block
        if (b != null) {
            sb.append(", block '")
            sb.append(b.label)
            sb.append("'")
        }
        val ins = instr
        if (ins != null) {
            sb.append(", `")
            sb.append(renderImgInstr(img, f, ins))
            sb.append("`")
        }
        sb.append(": ")
        sb.append(msg)
        errors.add(sb.toString())
    }

    fun findClass(name: String): Int {
        val idx = classMap[name]
        return if (idx == null) -1 else idx.at
    }

    // `name` may carry type arguments (`Pair<i32, i64>`): the struct is found by its base name.
    fun findStruct(name: String): Int {
        val idx = structMap[if (name.indexOf('<') < 0) name else IrQualName.parse(name).base]
        return if (idx == null) -1 else idx.at
    }

    fun findGlobal(name: String): Int {
        val idx = globalMap[name]
        return if (idx == null) -1 else idx.at
    }

    private fun splitFnRefPos(ref: String): Int {
        var start = 0
        if (!ref.isEmpty() && ref.byteAt(0).toInt() == 91) {
            val close = ref.indexOf(']')
            start = if (close < 0) 0 else close + 1
        }
        var i = start
        while (i < ref.length) {
            if (ref.byteAt(i).toInt() == 91) return i
            i++
        }
        return -1
    }

    fun indexFunctions() {
        for (i in 0 until img.functions.size()) {
            val f = img.functions[i]
            if (fnNames[f.name] == null) fnNames[f.name] = VerifyIndex(i)
            else fnOverloaded.add(f.name)
            val sig = verifyFnSig(f)
            fnSigs.add(sig)
            val key = f.name + sig
            if (fnKeys[key] == null) fnKeys[key] = VerifyIndex(i)
        }
    }

    fun resolveFn(ref: String): Int {
        val bracket = splitFnRefPos(ref)
        if (bracket < 0) {
            if (ref in fnOverloaded) return -1
            val idx = fnNames[ref]
            return if (idx == null) -1 else idx.at
        }
        val idx = fnKeys[ref]
        return if (idx == null) -1 else idx.at
    }

    fun matchesFnRef(fnIdx: Int, ref: String): Boolean {
        if (fnIdx !in 0..<img.functions.size()) return false
        val f = img.functions[fnIdx]
        val bracket = splitFnRefPos(ref)
        if (bracket < 0) return f.name == ref
        val rName = ref.substring(0, bracket)
        val rSig = ref.substring(bracket, ref.length)
        return f.name == rName && fnIdx < fnSigs.size() && fnSigs[fnIdx] == rSig
    }
}

fun verifyReservedTypeName(name: String): Boolean = when (name) {
    "void", "i8", "u8", "i16", "u16", "i32", "u32", "i64", "u64",
    "f64", "bool", "char", "ref", "fn", "struct", "byref",
    "Array", "ImmutableArray", "ReadOnlyArray" -> true
    else -> false
}

fun verifyPrimitiveName(name: String): Boolean = primitiveTypeKind(name) != null

// An optional value (`i32?`) has a kind of its own, unlike every stored one, so no op
// but the `opt.*`, `.t` and register moves takes one.
fun verifyIsOptValue(t: IrType): Boolean =
    (t is IrNamed && t.nullable && verifyPrimitiveName(t.text)) || (t is IrStructType && t.nullable)

fun verifyTypeKindOf(t: IrType): TypeKind = when (t) {
    is IrNamed ->
        if (verifyIsOptValue(t)) TypeKind.Opt
        else if (t.text == "void") TypeKind.Void
        else primitiveTypeKind(t.text) ?: TypeKind.Ref
    is IrRefType -> TypeKind.Ref
    is IrParamType -> TypeKind.Param
    is IrStructType -> if (t.nullable) TypeKind.Opt else TypeKind.Struct
    is IrByrefType -> TypeKind.Byref
    is IrArrayType -> TypeKind.Ref
    is IrFuncType -> TypeKind.Ref
}

fun verifyWidens(fromKind: TypeKind, toKind: TypeKind): Boolean {
    if (fromKind == toKind) return true
    return when (fromKind) {
        TypeKind.I8 -> toKind == TypeKind.I16 || toKind == TypeKind.I32
        TypeKind.U8 -> toKind == TypeKind.I16 || toKind == TypeKind.U16 || toKind == TypeKind.I32 || toKind == TypeKind.U32
        TypeKind.I16 -> toKind == TypeKind.I32
        TypeKind.U16, TypeKind.Char -> toKind == TypeKind.I32 || toKind == TypeKind.U32
        else -> false
    }
}

fun verifyAccessKind(k: TypeKind): TypeKind = when (k) {
    TypeKind.U32, TypeKind.Char -> TypeKind.I32
    TypeKind.U64 -> TypeKind.I64
    else -> k
}

fun verifyIsNarrowKind(k: TypeKind): Boolean = when (k) {
    TypeKind.I8, TypeKind.U8, TypeKind.I16, TypeKind.U16 -> true
    else -> false
}

fun verifyIsVoid(t: IrType): Boolean = t is IrNamed && t.text == "void"

fun verifyIsRef(t: IrType): Boolean = t is IrRefType

fun verifyIsParam(t: IrType): Boolean = t is IrParamType

fun verifyIsStruct(t: IrType): Boolean = t is IrStructType && !t.nullable

fun verifyIsByref(t: IrType): Boolean = t is IrByrefType

fun verifyIsWide(t: IrType): Boolean = t is IrStructType || t is IrByrefType || verifyIsOptValue(t)

fun verifyIsUntypedRef(t: IrType): Boolean = t is IrRefType && t.inner == null

// The type of the register an error value arrives in: `ref` or the root `ref<Error>`.
fun verifyIsErrorRef(t: IrType): Boolean {
    if (t !is IrRefType) return false
    val inner = t.inner ?: return true
    return inner is IrNamed && (inner.text == "Error" || inner.text == "[std]Error")
}

fun verifyIsNullable(t: IrType): Boolean = when (t) {
    is IrRefType -> {
        val inner = t.inner
        if (inner == null) t.nullable else t.nullable || verifyIsNullable(inner)
    }
    is IrParamType -> t.nullable
    is IrNamed -> t.nullable
    is IrArrayType -> t.nullable
    is IrFuncType -> t.nullable
    is IrStructType -> t.nullable
    else -> false
}

fun verifyIsRegisterType(t: IrType): Boolean = !verifyIsVoid(t)

fun verifyIsStorageType(t: IrType): Boolean = !verifyIsVoid(t)

fun verifyIsClass(t: IrType): Boolean {
    if (!(t is IrRefType)) return false
    val inner = t.inner
    return inner is IrNamed && inner.text != "String" && !verifyPrimitiveName(inner.text) && inner.text != "void"
}

fun verifyIsString(t: IrType): Boolean {
    if (!(t is IrRefType)) return false
    val inner = t.inner
    return inner is IrNamed && inner.text == "String"
}

fun verifyIsArray(t: IrType): Boolean {
    if (!(t is IrRefType)) return false
    return t.inner is IrArrayType
}

fun verifyIsFunc(t: IrType): Boolean {
    if (!(t is IrRefType)) return false
    return t.inner is IrFuncType
}

fun verifyIsStructFieldType(t: IrType): Boolean = when (verifyTypeKindOf(t)) {
    TypeKind.I8, TypeKind.U8, TypeKind.I16, TypeKind.U16, TypeKind.I32, TypeKind.U32, TypeKind.I64, TypeKind.U64, TypeKind.F64, TypeKind.Bool, TypeKind.Char -> true
    else -> false
}

fun verifyTypeSize(t: IrType): Int = when (verifyTypeKindOf(t)) {
    TypeKind.I64, TypeKind.U64, TypeKind.F64 -> 8
    TypeKind.I32, TypeKind.U32, TypeKind.Char -> 4
    TypeKind.I16, TypeKind.U16 -> 2
    else -> 1
}

fun verifyWithNullable(t: IrType, n: Boolean): IrType = when (t) {
    is IrRefType -> {
        val inner = t.inner
        if (inner == null) {
            if (t.nullable == n) t else IrRefType(null, n)
        } else {
            val ni = verifyWithNullable(inner, n)
            if (ni === inner && !t.nullable) t else IrRefType(ni, false)
        }
    }
    is IrParamType -> if (t.nullable == n) t else IrParamType(t.name, n)
    is IrNamed -> if (t.text == "void" || t.nullable == n) t else IrNamed(t.text, n)
    is IrArrayType -> if (t.nullable == n) t else IrArrayType(t.name, t.elem, n)
    is IrFuncType -> if (t.nullable == n) t else IrFuncType(t.params, t.ret, n, t.fallible)
    is IrStructType -> if (t.nullable == n) t else IrStructType(t.name, n)
    else -> t
}

fun verifyNonNull(t: IrType): IrType = verifyWithNullable(t, false)

fun verifyOrNull(t: IrType): IrType = verifyWithNullable(t, true)

fun verifyWrapElem(e: IrType): IrType = when (e) {
    is IrNamed -> if (e.text == "void" || verifyPrimitiveName(e.text)) e else IrRefType(e, false)
    is IrArrayType -> IrRefType(e, false)
    is IrFuncType -> IrRefType(e, false)
    else -> e
}

fun verifyArrayElem(t: IrType): IrType {
    if (t is IrRefType) {
        val inner = t.inner
        if (inner is IrArrayType) return verifyWrapElem(inner.elem)
    }
    return IrNamed("void", false)
}

fun verifyArrayKind(t: IrType): ArrayKind {
    if (t is IrRefType) {
        val inner = t.inner
        if (inner is IrArrayType) {
            return when (inner.name) {
                "ImmutableArray" -> ArrayKind.Immutable
                "ReadOnlyArray" -> ArrayKind.ReadOnly
                else -> ArrayKind.Mutable
            }
        }
    }
    return ArrayKind.Mutable
}

fun verifyClassName(t: IrType): String {
    if (t is IrRefType) {
        val inner = t.inner
        if (inner is IrNamed) {
            val text = inner.text
            if (text.indexOf('<') < 0) return text
            return IrQualName.parse(text).base
        }
    }
    return ""
}

// The type arguments of a struct type (`struct<Pair<i32, ref<Box>>>`), as register types.
fun verifyStructTypeArgs(t: IrStructType): ArrayList<IrType> {
    val out = ArrayList<IrType>()
    if (t.name.indexOf('<') < 0) return out
    for (a in IrQualName.parse(t.name).args) out.add(verifyWrapElem(a))
    return out
}

fun verifyClassTypeArgs(t: IrType): ArrayList<IrType> {
    val out = ArrayList<IrType>()
    if (t is IrRefType) {
        val inner = t.inner
        if (inner is IrNamed && inner.text.indexOf('<') >= 0) {
            val parts = IrQualName.parse(inner.text)
            for (a in parts.args) out.add(verifyWrapElem(a))
        }
    }
    return out
}

fun verifyRefClass(name: String, args: ArrayList<IrType>): IrType {
    if (args.isEmpty()) return IrRefType(IrNamed(name, false), false)
    return IrRefType(IrNamed(IrQualName(name, verifyUnwrapArgs(args)).render(), false), false)
}

private fun verifyUnwrapArgs(args: ArrayList<IrType>): ArrayList<IrType> {
    val out = ArrayList<IrType>()
    for (a in args) out.add(imgUnwrapRef(a))
    return out
}

fun verifyRefString(): IrType = IrRefType(IrNamed("String", false), false)

fun verifyRefArray(elem: IrType, kind: ArrayKind): IrType =
    IrRefType(IrArrayType(kind.typeName, imgUnwrapRef(elem), false), false)

fun verifyRefFunc(params: ArrayList<IrType>, ret: IrType, fallible: Boolean): IrType =
    IrRefType(IrFuncType(params, ret, false, fallible), false)

fun verifyStoredType(t: IrType): IrType =
    if (verifyIsNarrowKind(verifyTypeKindOf(t))) IrNamed("i32", false) else t

fun verifyTypeHasParams(t: IrType): Boolean = when (t) {
    is IrParamType -> true
    is IrRefType -> {
        val inner = t.inner
        if (inner == null) false else verifyTypeHasParams(inner)
    }
    is IrArrayType -> verifyTypeHasParams(t.elem)
    is IrFuncType -> {
        for (p in t.params) if (verifyTypeHasParams(p)) return true
        verifyTypeHasParams(t.ret)
    }
    is IrNamed -> {
        if (t.text.indexOf('<') < 0) return false
        val parts = IrQualName.parse(t.text)
        for (a in parts.args) if (verifyTypeHasParams(a)) return true
        false
    }
    is IrByrefType -> verifyTypeHasParams(t.elem)
    is IrStructType -> {
        if (t.name.indexOf('<') < 0) return false
        for (a in IrQualName.parse(t.name).args) if (verifyTypeHasParams(a)) return true
        false
    }
}

fun verifyTypeEquals(a: IrType, b: IrType): Boolean {
    if (a is IrNamed && b is IrNamed) {
        return a.text == b.text && a.nullable == b.nullable
    }
    if (a is IrRefType && b is IrRefType) {
        val ai = a.inner
        val bi = b.inner
        if (ai == null && bi == null) return a.nullable == b.nullable
        if (ai == null || bi == null) return false
        return a.nullable == b.nullable && verifyTypeEquals(ai, bi)
    }
    if (a is IrArrayType && b is IrArrayType) {
        return a.name == b.name && a.nullable == b.nullable && verifyTypeEquals(a.elem, b.elem)
    }
    if (a is IrFuncType && b is IrFuncType) {
        if (a.nullable != b.nullable || a.fallible != b.fallible || a.params.size() != b.params.size()) return false
        for (i in 0 until a.params.size()) {
            if (!verifyTypeEquals(a.params[i], b.params[i])) return false
        }
        return verifyTypeEquals(a.ret, b.ret)
    }
    if (a is IrParamType && b is IrParamType) {
        return a.name == b.name && a.nullable == b.nullable
    }
    if (a is IrStructType && b is IrStructType) return a.name == b.name && a.nullable == b.nullable
    if (a is IrByrefType && b is IrByrefType) return verifyTypeEquals(a.elem, b.elem)
    return false
}

fun verifyTypeSubst(t: IrType, args: ArrayList<IrType>, tps: ArrayList<IrTypeParam>): IrType? = when (t) {
    is IrNamed -> if (t.text.indexOf('<') < 0) t else verifyTypeSubstWork(t, args, tps)
    is IrStructType -> if (t.name.indexOf('<') < 0) t else verifyTypeSubstWork(t, args, tps)
    else -> verifyTypeSubstWork(t, args, tps)
}

private fun verifyTypeSubstWork(t: IrType, args: ArrayList<IrType>, tps: ArrayList<IrTypeParam>): IrType? = when (t) {
    is IrParamType -> {
        val idx = if (isDigits(t.name)) try? parseInt(t.name) else paramNameIndex(t.name, tps)
        if (idx == null || idx !in 0..<args.size()) null
        else {
            val a = args[idx]
            if (!t.nullable) a
            else if (verifyIsVoid(a) || a is IrByrefType) null
            else verifyOrNull(a)
        }
    }
    is IrRefType -> {
        val inner = t.inner
        if (inner == null) t
        else {
            val s = verifyTypeSubst(inner, args, tps)
            if (s == null) null else if (s === inner) t else IrRefType(s, t.nullable)
        }
    }
    is IrArrayType -> {
        val e = verifyTypeSubst(verifyWrapElem(t.elem), args, tps)
        if (e == null) null else {
            val ue = imgUnwrapRef(e)
            if (ue === t.elem) t else IrArrayType(t.name, ue, t.nullable)
        }
    }
    is IrFuncType -> {
        val ps = ArrayList<IrType>()
        var same = true
        for (p in t.params) {
            val s = verifyTypeSubst(p, args, tps)
            if (s == null) return null
            if (s !== p) same = false
            ps.add(s)
        }
        val r = verifyTypeSubst(t.ret, args, tps)
        if (r == null) null else if (same && r === t.ret) t else IrFuncType(ps, r, t.nullable, t.fallible)
    }
    is IrNamed -> {
        if (t.text.indexOf('<') < 0) return t
        val parts = IrQualName.parse(t.text)
        if (parts.args.isEmpty()) t
        else {
            val outArgs = ArrayList<IrType>()
            for (a in parts.args) {
                val s = verifyTypeSubst(verifyWrapElem(a), args, tps)
                if (s == null) return null
                outArgs.add(imgUnwrapRef(s))
            }
            IrNamed(IrQualName(parts.base, outArgs).render(), t.nullable)
        }
    }
    is IrByrefType -> {
        val e = verifyTypeSubst(t.elem, args, tps)
        if (e == null) null else IrByrefType(e)
    }
    is IrStructType -> {
        if (t.name.indexOf('<') < 0) return t
        val parts = IrQualName.parse(t.name)
        if (parts.args.isEmpty()) t
        else {
            val outArgs = ArrayList<IrType>()
            for (a in parts.args) {
                val s = verifyTypeSubst(verifyWrapElem(a), args, tps)
                if (s == null) return null
                outArgs.add(imgUnwrapRef(s))
            }
            IrStructType(IrQualName(parts.base, outArgs).render(), t.nullable)
        }
    }
}

fun verifyTypeParamsEqual(a: IrTypeParam, b: IrTypeParam): Boolean {
    if (a.name != b.name) return false
    val ab = a.bound
    val bb = b.bound
    if (ab == null && bb == null) return true
    if (ab == null || bb == null) return false
    return verifyTypeEquals(ab, bb)
}

private fun verifyCanonicalParam(t: IrType, tps: ArrayList<IrTypeParam>): IrType = when (t) {
    is IrNamed -> if (t.text.indexOf('<') < 0) t else verifyCanonicalParamWork(t, tps)
    is IrStructType -> if (t.name.indexOf('<') < 0) t else verifyCanonicalParamWork(t, tps)
    else -> verifyCanonicalParamWork(t, tps)
}

private fun verifyCanonicalParamWork(t: IrType, tps: ArrayList<IrTypeParam>): IrType = when (t) {
    is IrParamType -> {
        if (isDigits(t.name)) t
        else {
            val at = paramNameIndex(t.name, tps)
            if (at == null) t else IrParamType(stringOf(at), t.nullable)
        }
    }
    is IrRefType -> {
        val inner = t.inner
        if (inner == null) t else IrRefType(verifyCanonicalParam(inner, tps), t.nullable)
    }
    is IrArrayType -> IrArrayType(t.name, verifyCanonicalParam(t.elem, tps), t.nullable)
    is IrFuncType -> {
        val ps = ArrayList<IrType>()
        // As in the linker: the image reader keeps `ref<>` around a function
        // type's elements; call sites spell them without it.
        for (p in t.params) ps.add(imgUnwrapRef(verifyCanonicalParam(p, tps)))
        IrFuncType(ps, imgUnwrapRef(verifyCanonicalParam(t.ret, tps)), t.nullable, t.fallible)
    }
    is IrNamed -> {
        if (t.text.indexOf('<') < 0) return t
        val parts = IrQualName.parse(t.text)
        if (parts.args.isEmpty()) t
        else {
            val outArgs = ArrayList<IrType>()
            for (a in parts.args) outArgs.add(verifyCanonicalParam(a, tps))
            IrNamed(IrQualName(parts.base, outArgs).render(), t.nullable)
        }
    }
    is IrByrefType -> IrByrefType(verifyCanonicalParam(t.elem, tps))
    is IrStructType -> {
        if (t.name.indexOf('<') < 0) return t
        val parts = IrQualName.parse(t.name)
        if (parts.args.isEmpty()) t
        else {
            val outArgs = ArrayList<IrType>()
            for (a in parts.args) outArgs.add(verifyCanonicalParam(a, tps))
            IrStructType(IrQualName(parts.base, outArgs).render(), t.nullable)
        }
    }
}

fun verifySignatureSuffix(params: ArrayList<IrType>, tps: ArrayList<IrTypeParam>): String {
    val sb = StringBuilder()
    sb.append("[")
    for (i in 0 until params.size()) {
        if (i > 0) sb.append(", ")
        sb.append(verifyCanonicalParam(params[i], tps).render())
    }
    sb.append("]")
    return sb.toString()
}

fun verifyFnSig(f: ImgFunction): String {
    val params = ArrayList<IrType>()
    var i = 0
    while (i < f.numParams && i < f.regs.size()) {
        params.add(f.regs[i].type)
        i++
    }
    return verifySignatureSuffix(params, f.typeParams)
}

fun verifyClassSelfType(c: ImgClass): IrType {
    val args = ArrayList<IrType>()
    for (tp in c.typeParams) args.add(IrParamType(tp.name, false))
    return verifyRefClass(c.name, args)
}

fun verifyBoundOf(ctx: ArrayList<IrTypeParam>?, p: IrParamType): IrType {
    if (ctx == null) return IrNamed("void", false)
    val idx = paramNameIndex(p.name, ctx)
    if (idx == null) return IrNamed("void", false)
    val b = ctx[idx].bound
    return if (b == null) IrNamed("void", false) else b
}

fun verifyKnownRef(ctx: ArrayList<IrTypeParam>?, t: IrType): Boolean {
    if (verifyIsRef(t)) return true
    if (t is IrParamType) {
        // Only a bound makes it a reference: an unbounded `T?` is an optional of whatever T is.
        return !verifyIsVoid(verifyBoundOf(ctx, t))
    }
    return false
}

fun verifyStorageClass(ctx: ArrayList<IrTypeParam>?, t: IrType): TypeKind {
    if (verifyIsStruct(t) || verifyIsOptValue(t)) return TypeKind.Param
    if (t is IrParamType) return if (verifyKnownRef(ctx, t)) TypeKind.Ref else TypeKind.Param
    return verifyAccessKind(verifyTypeKindOf(t))
}

fun verifyElementSpelling(t: IrType): String = imgUnwrapRef(t).render()

fun wfError(vc: VerifyContext, t: IrType): String? {
    if (t is IrParamType) {
        val ctx = vc.ctx
        if (ctx == null || paramNameIndex(t.name, ctx) == null) {
            return "names unknown type parameter '${t.name}'"
        }
        return null
    }
    if (t is IrStructType) {
        val si = vc.findStruct(t.name)
        if (si < 0) return "names an unknown struct"
        val st = vc.img.structs[si]
        val args = verifyStructTypeArgs(t)
        if (args.size() != st.typeParams.size()) {
            return "names struct '${st.name}' with ${args.size()} type argument(s), it takes ${st.typeParams.size()}"
        }
        for (a in args) {
            if (!verifyIsRegisterType(a) || verifyIsByref(a)) {
                return "has type argument ${a.render()}, which is not a register type"
            }
            val ae = wfError(vc, a)
            if (ae != null) return ae
        }
        return null
    }
    if (t is IrByrefType) {
        val e = t.elem
        if (!(e is IrStructType) && !verifyIsOptValue(e) && !verifyIsStructFieldType(e) && !(e is IrRefType) &&
            !(e is IrParamType)) {
            return "points at a type that is neither a primitive, a reference nor a struct"
        }
        return wfError(vc, e)
    }
    if (verifyIsArray(t)) {
        val elem = verifyArrayElem(t)
        if (verifyIsByref(elem)) return "is an array of byrefs"
        return wfError(vc, elem)
    }
    if (t is IrRefType) {
        val ft = t.inner
        if (ft is IrFuncType) {
            if (verifyIsByref(ft.ret)) return "returns a byref"
            for (p in ft.params) {
                if (verifyIsByref(p)) return "has a byref parameter"
                if (!verifyIsRegisterType(p)) {
                    return "has parameter type ${p.render()}, which is not a register type"
                }
                val pe = wfError(vc, p)
                if (pe != null) return pe
            }
            val r = ft.ret
            if (!verifyIsVoid(r)) {
                if (!verifyIsRegisterType(r)) {
                    return "has return type ${r.render()}, which is not a register type"
                }
                val re = wfError(vc, r)
                if (re != null) return re
            }
            return null
        }
    }
    if (!verifyIsClass(t)) return null
    val inner = (t as IrRefType).inner as IrNamed
    val fast = inner.text.indexOf('<') < 0
    val cname = if (fast) inner.text else IrQualName.parse(inner.text).base
    if (!fast) {
        return wfClassWithArgs(vc, cname, inner.text)
    }
    if (cname == "Any") return null
    val ci = vc.findClass(cname)
    if (ci < 0) return "names an unknown class"
    val c = vc.img.classes[ci]
    val ctx = vc.ctx
    if (ctx != null) {
        for (tp in ctx) {
            if (tp.name == c.name) {
                return "names class '${c.name}', which type parameter '${tp.name}' shadows"
            }
        }
    }
    if (!c.typeParams.isEmpty()) {
        return "names class '${c.name}' with 0 type argument(s), it takes ${c.typeParams.size()}"
    }
    return null
}

private fun wfClassWithArgs(vc: VerifyContext, cname: String, text: String): String? {
    val parts = IrQualName.parse(text)
    val args = ArrayList<IrType>()
    for (a in parts.args) args.add(verifyWrapElem(a))
    if (cname == "Any") {
        if (!args.isEmpty()) return "gives 'Any' type arguments"
        return null
    }
    val ci = vc.findClass(cname)
    if (ci < 0) return "names an unknown class"
    val c = vc.img.classes[ci]
    val ctx = vc.ctx
    if (ctx != null) {
        for (tp in ctx) {
            if (tp.name == c.name) {
                return "names class '${c.name}', which type parameter '${tp.name}' shadows"
            }
        }
    }
    if (args.size() != c.typeParams.size()) {
        return "names class '${c.name}' with ${args.size()} type argument(s), it takes ${c.typeParams.size()}"
    }
    for (a in args) {
        if (!verifyIsRegisterType(a) || verifyIsByref(a)) {
            return "has type argument ${a.render()}, which is not a register type"
        }
        val ae = wfError(vc, a)
        if (ae != null) return ae
    }
    for (i in 0 until args.size()) {
        val bound = c.typeParams[i].bound
        if (bound == null || verifyIsVoid(bound)) continue
        val b = verifyTypeSubst(bound, args, c.typeParams)
        if (b == null || !verifyIsSubtype(vc, args[i], b)) {
            val bStr = if (b != null) b.render() else bound.render()
            return "has type argument ${verifyElementSpelling(args[i])} for '${c.typeParams[i].name}', which is not within its bound $bStr"
        }
    }
    return null
}

fun checkTypeWf(vc: VerifyContext, t: IrType, what: String): Boolean {
    val e = wfError(vc, t)
    if (e != null) {
        vc.error("$what has type ${t.render()}, which $e")
        return false
    }
    return true
}

fun checkTypeParams(vc: VerifyContext, tps: ArrayList<IrTypeParam>, owner: String) {
    val names = HashSet<String>()
    for (tp in tps) {
        if (!names.add(tp.name)) vc.error("$owner has duplicate type parameter '${tp.name}'")
        if (verifyReservedTypeName(tp.name) || tp.name == "String" || tp.name == "Any") {
            vc.error("$owner: type parameter '${tp.name}' clashes with a type name")
        }
        val b = tp.bound
        if (b != null && !verifyIsVoid(b)) {
            if (!verifyIsRef(b)) {
                vc.error("$owner: bound of '${tp.name}' must be a ref type, got ${b.render()}")
            } else {
                checkTypeWf(vc, b, "$owner: bound of '${tp.name}'")
            }
        }
    }
}

fun verifyIsAssignable(from: IrType, to: IrType): Boolean {
    val fk = verifyTypeKindOf(from)
    val tk = verifyTypeKindOf(to)
    if (fk != tk) return verifyWidens(fk, tk)
    if (verifyTypeEquals(from, to) || (verifyIsNullable(to) && verifyTypeEquals(verifyOrNull(from), to))) {
        return true
    }
    return verifyIsArray(to) && verifyArrayKind(to) == ArrayKind.ReadOnly && verifyIsArray(from) &&
        verifyTypeEquals(verifyArrayElem(from), verifyArrayElem(to)) &&
        (verifyIsNullable(to) || !verifyIsNullable(from))
}

fun verifyAsSuper(vc: VerifyContext, t: IrType, target: String, depth: Int): IrType? {
    if (depth > 64 || !verifyIsClass(t)) return null
    val cname = verifyClassName(t)
    if (cname == target) return verifyNonNull(t)
    val ci = vc.findClass(cname)
    if (ci < 0) return null
    val c = vc.img.classes[ci]
    if (!c.isInterface) {
        if (c.ifaceImpls.isEmpty()) return null
        var args: ArrayList<IrType>? = null
        for (ii in c.ifaceImpls) {
            if (ii.iface == target) {
                if (args == null) args = verifyClassTypeArgs(t)
                return verifyTypeSubst(verifyRefClass(ii.iface, ii.ifaceArgs), args, c.typeParams)
            }
        }
        return null
    }
    if (c.superInterfaces.isEmpty()) return null
    val args = verifyClassTypeArgs(t)
    for (i in 0 until c.superInterfaces.size()) {
        val sa = if (i < c.superInterfaceArgs.size()) c.superInterfaceArgs[i] else ArrayList<IrType>()
        val p = verifyTypeSubst(verifyRefClass(c.superInterfaces[i], sa), args, c.typeParams)
        if (p != null) {
            val r = verifyAsSuper(vc, p, target, depth + 1)
            if (r != null) return r
        }
    }
    return null
}

fun verifyIsSubtype(vc: VerifyContext, from: IrType, to: IrType): Boolean {
    if (from === to) return true
    // An unbounded `T` does not go into `T?` by itself: that takes `opt.lift`.
    if (from is IrParamType && to is IrParamType && !from.nullable && to.nullable &&
        verifyIsVoid(verifyBoundOf(vc.ctx, from))) return false
    if (verifyTypeEquals(from, to)) return true
    if (verifyIsAssignable(from, to)) return true
    val fromNullable = verifyIsNullable(from)
    if (fromNullable && !verifyIsNullable(to)) return false
    if (from is IrParamType) {
        val b = verifyBoundOf(vc.ctx, from)
        if (verifyIsVoid(b)) return false
        return verifyIsSubtype(vc, verifyWithNullable(b, verifyIsNullable(b) || from.nullable), to)
    }
    if (!verifyIsRef(from) || !verifyIsRef(to)) return false
    val fnn = if (fromNullable) verifyNonNull(from) else from
    val tnn = if (verifyIsNullable(to)) verifyNonNull(to) else to
    if (verifyTypeEquals(fnn, tnn)) return true
    val tIsClass = verifyIsClass(tnn)
    if (tIsClass) {
        val tName = verifyClassName(tnn)
        if (tName == "Any") return true
        if (verifyIsClass(fnn)) {
            val s = verifyAsSuper(vc, fnn, tName, 0)
            return s != null && verifyTypeEquals(s, tnn)
        }
    }
    return false
}
