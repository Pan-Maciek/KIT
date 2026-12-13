// Little-endian and LEB128 output for the binary module encoder (`.kimg`).
// Every value is appended in the same encoding the native writer uses, so the
// two can be compared byte for byte.

class ByteSink {
    private val buf: ByteBuffer = ByteBuffer()

    fun size(): Int = buf.size

    fun u8(v: Int) {
        buf.put((v and 255).toUByte())
    }

    fun u32(v: UInt) {
        buf.putUInt(v)
    }

    fun u64(v: ULong) {
        buf.putUInt(v.toUInt())
        buf.putUInt((v shr 32).toUInt())
    }

    // Unsigned LEB128: seven bits per byte, low first, high bit set on all but the last.
    fun uvarint(v: UInt) {
        var rest = v
        while (rest >= 128u) {
            u8(((rest and 127u) or 128u).toInt())
            rest = rest shr 7
        }
        u8(rest.toInt())
    }

    // Zigzag then unsigned LEB128: 0, -1, 1, -2, ... become 0, 1, 2, 3, ...
    fun svarint(v: Int) {
        uvarint(((v shl 1) xor (v shr 31)).toUInt())
    }

    // A length-prefixed run of bytes: the length as uvarint, then the bytes.
    fun bytes(data: ReadOnlyArray<UByte>) {
        uvarint(data.size.toUInt())
        buf.putAll(data)
    }

    fun toImmutableArray(): ImmutableArray<UByte> = buf.toImmutableArray()
}
