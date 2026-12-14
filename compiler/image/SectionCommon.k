// Pieces shared by the sections of the binary module encoder
// (src/image/image.cpp): the meta byte, the type / type-parameter lists, and the
// normalized signature and reference strings.

// A type parameter without a bound (image.cpp kNoBound).
val kNoBound: UInt = 4294967295u

// Declarations without type parameters (structs, globals).
val kNoTypeParams: ArrayList<IrTypeParam> = ArrayList<IrTypeParam>()

// `n × { str name, u32 bound }`: a declaration's type parameters, each bound a
// type index or kNoBound. Bounds are resolved in the same list, as the native
// parser resolves them while reading the declaration.
fun writeTypeParams(sink: ByteSink, tables: Tables, tps: ArrayList<IrTypeParam>) {
    sink.u32(tps.size().toUInt())
    for (tp in tps) {
        sink.u32(tables.str(tp.name))
        val bound = tp.bound
        sink.u32(if (bound == null) kNoBound else tables.type(bound, tps))
    }
}

// The type parameters a virtual method's types can name: its class's, then its own.
fun vmethodScope(cls: ArrayList<IrTypeParam>, own: ArrayList<IrTypeParam>): ArrayList<IrTypeParam> {
    if (own.isEmpty()) return cls
    val out = ArrayList<IrTypeParam>()
    out.addAll(cls)
    out.addAll(own)
    return out
}

// A virtual method's own type parameters; their bounds are in the whole scope.
fun writeVMethodTypeParams(sink: ByteSink, tables: Tables, cls: ArrayList<IrTypeParam>, own: ArrayList<IrTypeParam>) {
    val scope = vmethodScope(cls, own)
    sink.u32(own.size().toUInt())
    for (tp in own) {
        sink.u32(tables.str(tp.name))
        val bound = tp.bound
        sink.u32(if (bound == null) kNoBound else tables.type(bound, scope))
    }
}

// `n × type`, in the declaration's type-parameter context.
fun writeTypes(sink: ByteSink, tables: Tables, types: ArrayList<IrType>, tps: ArrayList<IrTypeParam>) {
    sink.u32(types.size().toUInt())
    for (t in types) sink.u32(tables.type(t, tps))
}

// A declaration's meta byte: visibility in bits 0-1, the generated kind in
// bits 2-6, bit 7 when an owner/provenance string follows (image.cpp write_meta).
fun writeMeta(sink: ByteSink, tables: Tables, meta: IrMeta) {
    val hasText = !meta.owner.isEmpty() || !meta.file.isEmpty()
    var flags = visibilityCode(meta.visibility) or (generatedCode(meta.kind) shl 2)
    if (hasText) flags = flags or 0x80
    sink.u8(flags)
    if (!hasText) return
    sink.u32(tables.str(meta.owner))
    sink.u32(tables.str(meta.file))
}

private fun visibilityCode(visibility: String): Int = when (visibility) {
    "public" -> 0
    "internal" -> 1
    "private" -> 2
    else -> panic("image encoder: unknown visibility '$visibility'")
}

// GeneratedKind order (src/ir/ir.h); "" is a source declaration.
private fun generatedCode(kind: String): Int = when (kind) {
    "" -> 0
    "tuple" -> 1
    "cell" -> 2
    "lambda" -> 3
    "structBox" -> 4
    "structMethod" -> 5
    "structEquals" -> 6
    "structHash" -> 7
    "equalityDispatch" -> 8
    "globalInit" -> 9
    else -> panic("image encoder: unknown generated kind '$kind'")
}

internal val kGeneratedKindCount: Int = 10

internal fun visibilityName(code: Int): String = when (code) {
    0 -> "public"
    1 -> "internal"
    2 -> "private"
    else -> panic("invalid visibility code $code")
}

internal fun generatedKindName(code: Int): String = when (code) {
    0 -> ""
    1 -> "tuple"
    2 -> "cell"
    3 -> "lambda"
    4 -> "structBox"
    5 -> "structMethod"
    6 -> "structEquals"
    7 -> "structHash"
    8 -> "equalityDispatch"
    9 -> "globalInit"
    else -> panic("invalid generated kind code $code")
}

// --- canonical signatures and references ------------------------------------
//
// The native parser normalizes signature strings before an image is written
// (`canonicalize_decl_sigs` / `canonicalize_call_sigs` in src/ir/link.cpp): a
// `[#T]` naming a declaration's own type parameter becomes `[#0]`, but only
// when the resolved form is exactly the declaration's signature and the
// declaration is part of this module. The encoder must produce the same strings,
// because they are also the keys of the Refs section.

// True for the decimal text of a type-parameter index (`#0`).
fun isDigits(text: String): Boolean {
    if (text.isEmpty()) return false
    for (i in 0 until text.length) {
        val c = text.byteAt(i).toInt()
        if (c < 48 || c > 57) return false
    }
    return true
}

// The index of the type parameter called `name` in `tps`, or -1.
fun paramNameIndex(name: String, tps: ArrayList<IrTypeParam>): Int {
    for (i in 0 until tps.size()) if (tps[i].name == name) return i
    return -1
}

// True when a signature names a type parameter (`#T`), the only case the
// native normalizer rewrites (`has_named_params`).
fun sigHasNamedParams(sig: IrSignature): Boolean {
    for (p in sig.parts) if (typeHasNamedParam(p)) return true
    return false
}

private fun typeHasNamedParam(t: IrType): Boolean = when (t) {
    is IrParamType -> !isDigits(t.name)
    is IrRefType -> {
        val inner = t.inner
        if (inner == null) false else typeHasNamedParam(inner)
    }
    is IrArrayType -> typeHasNamedParam(t.elem)
    is IrFuncType -> {
        for (p in t.params) if (typeHasNamedParam(p)) return true
        typeHasNamedParam(t.ret)
    }
    is IrNamed -> {
        for (a in irClassText(t.text).args) if (typeHasNamedParam(a)) return true
        false
    }
    is IrByrefType -> typeHasNamedParam(t.elem)
    is IrStructType -> {
        for (a in irClassText(t.name).args) if (typeHasNamedParam(a)) return true
        false
    }
}

// `t` with every named type parameter replaced by its index in `tps`; null when
// a name is not one of `tps` (as the native resolver gives up).
fun canonicalType(t: IrType, tps: ArrayList<IrTypeParam>): IrType? = when (t) {
    is IrParamType -> {
        if (isDigits(t.name)) t
        else {
            val at = paramNameIndex(t.name, tps)
            if (at < 0) null else IrParamType(stringOf(at), t.nullable)
        }
    }
    is IrRefType -> {
        val inner = t.inner
        if (inner == null) t
        else {
            val c = canonicalType(inner, tps)
            if (c == null) null else IrRefType(c, t.nullable)
        }
    }
    is IrArrayType -> {
        val e = canonicalType(t.elem, tps)
        if (e == null) null else IrArrayType(t.name, e, t.nullable)
    }
    is IrFuncType -> {
        val params = ArrayList<IrType>()
        for (p in t.params) {
            val c = canonicalType(p, tps)
            if (c == null) return null
            params.add(imgUnwrapRef(c))
        }
        val ret = canonicalType(t.ret, tps)
        if (ret == null) null else IrFuncType(params, imgUnwrapRef(ret), t.nullable)
    }
    is IrNamed -> {
        val parts = irClassText(t.text)
        if (parts.args.isEmpty()) t
        else {
            val args = ArrayList<IrType>()
            for (a in parts.args) {
                val c = canonicalType(a, tps)
                if (c == null) return null
                args.add(c)
            }
            IrNamed(IrQualName(parts.base, args).render(), t.nullable)
        }
    }
    is IrByrefType -> {
        val e = canonicalType(t.elem, tps)
        if (e == null) null else IrByrefType(e)
    }
    is IrStructType -> {
        val parts = irClassText(t.name)
        if (parts.args.isEmpty()) t
        else {
            val args = ArrayList<IrType>()
            for (a in parts.args) {
                val c = canonicalType(a, tps)
                if (c == null) return null
                args.add(c)
            }
            IrStructType(IrQualName(parts.base, args).render(), t.nullable)
        }
    }
}

// The signature with its named type parameters resolved against `tps`.
fun canonicalSignature(sig: IrSignature, tps: ArrayList<IrTypeParam>): IrSignature? {
    val parts = ArrayList<IrType>()
    for (p in sig.parts) {
        val c = canonicalType(p, tps)
        if (c == null) return null
        parts.add(c)
    }
    return IrSignature(parts)
}

private fun canonicalOrKeep(t: IrType, tps: ArrayList<IrTypeParam>): IrType {
    val c = canonicalType(t, tps)
    return if (c == null) t else c
}

// One function's own parameter list as a signature string (the `sig()` the
// native normalizer compares against), with type parameters as indices.
private fun functionSig(f: IrFunction): String {
    val parts = ArrayList<IrType>()
    for (p in f.params) parts.add(canonicalOrKeep(p.type, f.typeParams))
    return IrSignature(parts).render()
}

// A virtual declaration's parameter list as a signature string (`open_sig()`).
private fun methodSig(vd: IrVMethod, c: IrClass): String {
    val parts = ArrayList<IrType>()
    val scope = vmethodScope(c.typeParams, vd.typeParams)
    for (p in vd.params) parts.add(canonicalOrKeep(p, scope))
    return IrSignature(parts).render()
}

// The image text of the signature half of `name[sig]`: resolved against the
// function `name` if that resolves to its own signature (`fix_fn_sig`).
fun imageFnSig(m: IrModule, tables: Tables, name: String, sig: IrSignature): String {
    if (!tables.canonicalize || !sigHasNamedParams(sig)) return sig.render()
    for (f in m.functions) {
        if (f.name != name) continue
        val canon = canonicalSignature(sig, f.typeParams)
        if (canon == null) continue
        if (canon.render() == functionSig(f)) return canon.render()
    }
    return sig.render()
}

// The image text of a function reference (`name[sig]`), as `fix_ref` leaves it.
fun imageFnRef(m: IrModule, tables: Tables, target: IrCallTarget): String = when (target) {
    is IrDeclTarget -> {
        val name = target.name.render()
        name + imageFnSig(m, tables, name, target.sig)
    }
    else -> target.render()
}

fun imageFnRefOrEmpty(m: IrModule, tables: Tables, target: IrCallTarget?): String =
    if (target == null) "" else imageFnRef(m, tables, target)

// The image text of a declared method's signature (`fix_decl_sig`): resolved
// against `cls`'s type parameters when the class is in the module and the
// result is exactly that method's signature.
fun imageDeclSig(m: IrModule, tables: Tables, cls: String, method: String, sig: IrSignature): String {
    if (!tables.canonicalize || !sigHasNamedParams(sig)) return sig.render()
    for (c in m.classes) {
        if (c.name != cls) continue
        for (vd in c.vdecls) {
            if (vd.name != method) continue
            val canon = canonicalSignature(sig, vmethodScope(c.typeParams, vd.typeParams))
            if (canon == null) continue
            if (canon.render() == methodSig(vd, c)) return canon.render()
        }
    }
    return sig.render()
}
