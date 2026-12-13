// Pieces shared by the declaration sections of the binary module encoder
// (src/image/image.cpp): the meta byte and the type / type-parameter lists.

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
