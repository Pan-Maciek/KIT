// Pieces shared by the sections of the binary module encoder
// (docs/internals/image.md): the meta byte, the type / type-parameter lists, and the
// normalized signature and reference strings.

// A type parameter without a bound (`kNoBound` in image.cpp).

import kit.collection.*
import kit.core.*

val kNoBound: UInt = 4294967295u

// Declarations without type parameters (structs, globals).
val kNoTypeParams: ArrayList<IrTypeParam> = ArrayList<IrTypeParam>()

// `n × { str name, u32 bound }`: a declaration's type parameters, each bound a
// type index or kNoBound. Bounds are resolved in the same list.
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

// The end of a call-table entry: the error register of a `.try` call and its two blocks,
// or 0xFFFF alone.
fun writeErrorEdge(sink: ByteSink, errReg: Int?, okBlock: Int, errBlock: Int) {
    if (errReg == null) {
        sink.u16(65535)
        return
    }
    sink.u16(errReg)
    sink.u16(okBlock)
    sink.u16(errBlock)
}

// `n × type`, in the declaration's type-parameter context.
fun writeTypes(sink: ByteSink, tables: Tables, types: ArrayList<IrType>, tps: ArrayList<IrTypeParam>) {
    sink.u32(types.size().toUInt())
    for (t in types) sink.u32(tables.type(t, tps))
}

// A declaration's meta byte: visibility in bits 0-1, the generated kind in
// bits 2-6, bit 7 when an owner/provenance string follows (docs/internals/image.md).
fun writeMeta(sink: ByteSink, tables: Tables, meta: IrMeta) {
    val hasText = !meta.owner.isEmpty() || !meta.file.isEmpty()
    var flags = meta.visibility.ordinal or (meta.kind.ordinal shl 2)
    if (hasText) flags = flags or 0x80
    sink.u8(flags)
    if (!hasText) return
    sink.u32(tables.str(meta.owner))
    sink.u32(tables.str(meta.file))
}

// --- canonical signatures and references ------------------------------------
//
// Signature strings are normalized before an image is written (the native
// loader applies the same rule in `canonicalize_decl_sigs` /
// `canonicalize_call_sigs`, src/ir/link.cpp): a `[#T]` naming a declaration's own type parameter becomes `[#0]`, but only
// when the resolved form is exactly the declaration's signature and the
// declaration is part of this module. The encoder must produce the same strings,
// because they are also the keys of the Refs section.

// The index of the '[' that starts the signature of a function reference `[module]name[sig]`,
// or -1 when it has none.
fun splitFnRefPos(ref: String): Int {
    val start = if (ref.startsWith("[")) ref.indexOf(']') + 1 else 0
    return ref.indexOf("[", start)
}

// True for the decimal text of a type-parameter index (`#0`).
fun isDigits(text: String): Boolean {
    if (text.isEmpty()) return false
    for (i in 0 until text.length) {
        val c = text.byteAt(i).toInt()
        if (c !in 48..57) return false
    }
    return true
}

// The index of the type parameter called `name` in `tps`, or null.
fun paramNameIndex(name: String, tps: ArrayList<IrTypeParam>): Int? {
    for (i in 0 until tps.size()) if (tps[i].name == name) return i
    return null
}

// True when a signature names a type parameter (`#T`), the only case the
// normalizer rewrites.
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
        if (t.text.indexOf('<') < 0) return false
        for (a in IrQualName.parse(t.text).args) if (typeHasNamedParam(a)) return true
        false
    }
    is IrByrefType -> typeHasNamedParam(t.elem)
    is IrStructType -> {
        if (t.name.indexOf('<') < 0) return false
        for (a in IrQualName.parse(t.name).args) if (typeHasNamedParam(a)) return true
        false
    }
}

// `t` with every named type parameter replaced by its index in `tps`; null when
// a name is not one of `tps` (the encoder gives up).
fun canonicalType(t: IrType, tps: ArrayList<IrTypeParam>): IrType? = when (t) {
    is IrParamType -> {
        if (isDigits(t.name)) t
        else {
            val at = paramNameIndex(t.name, tps)
            if (at == null) null else IrParamType(stringOf(at), t.nullable)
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
        if (ret == null) null else IrFuncType(params, imgUnwrapRef(ret), t.nullable, t.fallible)
    }
    is IrNamed -> {
        if (t.text.indexOf('<') < 0) t
        else {
            val parts = IrQualName.parse(t.text)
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
    }
    is IrByrefType -> {
        val e = canonicalType(t.elem, tps)
        if (e == null) null else IrByrefType(e)
    }
    is IrStructType -> {
        if (t.name.indexOf('<') < 0) t
        else {
            val parts = IrQualName.parse(t.name)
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
// normalizer compares against), with type parameters as indices.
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
    if (!tables.canonicalize) return sig.render()
    if (!sigHasNamedParams(sig)) return sig.render()
    tables.indexModule(m)
    val raw = sig.render()
    val key = name + "\u0000" + raw
    val cached = tables.cachedFnSig(key)
    if (cached != null) return cached
    var result = raw
    val matches = tables.functionsNamed(name)
    if (matches != null) {
        for (f in matches) {
            val canon = canonicalSignature(sig, f.typeParams)
            if (canon == null) continue
            if (canon.render() == functionSig(f)) {
                result = canon.render()
                break
            }
        }
    }
    tables.cacheFnSig(key, result)
    return result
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
    if (!tables.canonicalize) return sig.render()
    if (!sigHasNamedParams(sig)) return sig.render()
    tables.indexModule(m)
    val raw = sig.render()
    val key = cls + "\u0000" + method + "\u0000" + raw
    val cached = tables.cachedDeclSig(key)
    if (cached != null) return cached
    var result = raw
    val matches = tables.classesNamed(cls)
    if (matches != null) {
        var found = false
        for (c in matches) {
            for (vd in c.vdecls) {
                if (vd.name != method) continue
                val canon = canonicalSignature(sig, vmethodScope(c.typeParams, vd.typeParams))
                if (canon == null) continue
                if (canon.render() == methodSig(vd, c)) {
                    result = canon.render()
                    found = true
                    break
                }
            }
            if (found) break
        }
    }
    tables.cacheDeclSig(key, result)
    return result
}

// A function's source files and position table (docs/internals/image.md): per mark the instruction, counted through
// the blocks, as the distance from the previous mark, shifted left once with bit 0 saying that the file differs from
// the previous mark's (the first one's: from 0); the file's index in `sources` if so; the line, as the difference;
// and the column.
fun writeSourcePositions(sink: ByteSink, tables: Tables, sources: ArrayList<String>, marks: ArrayList<ImgMark>) {
    sink.u32(sources.size().toUInt())
    for (s in sources) sink.u32(tables.str(s))
    val table = ByteSink()
    var instr = 0
    var file = 0
    var line = 0
    for (m in marks) {
        val changed = m.file != file
        table.uvarint(((m.instr - instr) * 2 + (if (changed) 1 else 0)).toUInt())
        if (changed) table.uvarint(m.file.toUInt())
        table.svarint(m.line - line)
        table.uvarint(m.column.toUInt())
        instr = m.instr
        file = m.file
        line = m.line
    }
    val bytes = table.toImmutableArray()
    sink.u32(bytes.size.toUInt())
    sink.raw(bytes)
}
