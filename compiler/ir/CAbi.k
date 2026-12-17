import kit.core.*

// Shared by image verification and project archive bindings. Keep the codes
// synchronized with src/native/bindings.h, including the nullability contract.
enum class CAbiType(val spelling: String, val code: String) {
    I32("int32_t", "i"), U32("uint32_t", "I"),
    I64("int64_t", "l"), U64("uint64_t", "L"),
    F64("double", "d"), Void("void", "v"),
    Buffer("uint8_t*", "b"), OptionalBuffer("uint8_t*", "B"),
    Pointer("void*", "p"), OptionalPointer("void*", "P")
}

fun cAbiType(t: IrType): CAbiType? {
    if (t is IrRefType) {
        val inner = t.inner
        if (inner !is IrNamed) return null
        if (inner.text == "[std]NativeBuffer")
            return if (inner.nullable) CAbiType.OptionalBuffer else CAbiType.Buffer
        if (!inner.text.startsWith("[std]NativePtr<") || !inner.text.endsWith(">")) return null
        if (IrQualName.parse(inner.text).args.size() != 1) return null
        return if (inner.nullable) CAbiType.OptionalPointer else CAbiType.Pointer
    }
    return when (t.render()) {
        "i32" -> CAbiType.I32
        "u32" -> CAbiType.U32
        "i64" -> CAbiType.I64
        "u64" -> CAbiType.U64
        "f64" -> CAbiType.F64
        "void" -> CAbiType.Void
        else -> null
    }
}
