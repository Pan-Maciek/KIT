// Little-endian and LEB128 output for the binary module encoder (`.kimg`).
// Every value is appended in the encoding documented in docs/internals/image.md,
// which the native reader (src/image/image.cpp) and `ImageReader.k` decode.

import kit.io.*

import kit.core.*

class ByteSink {
    private val buf: ByteBuffer = ByteBuffer()

    fun size(): Int = buf.size

    fun byteAt(index: Int): UByte = buf.byteAt(index)

    fun u8(v: Int) {
        buf.put((v and 255).toUByte())
    }

    fun u32(v: UInt) {
        buf.putUInt(v)
    }

    fun u64(v: ULong) {
        buf.putULong(v)
    }

    // Little-endian, like the image's fixed-size fields (docs/internals/image.md).
    fun u16(v: Int) {
        buf.putUShort((v and 65535).toUShort())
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

    // A run of bytes without a length prefix.
    fun raw(data: ReadOnlyArray<UByte>) {
        buf.putAll(data)
    }

    // UTF-8 bytes, with the same prefix conventions as the array overloads.
    fun raw(text: String) {
        buf.putAll(text)
    }

    fun bytes(text: String) {
        uvarint(text.length.toUInt())
        raw(text)
    }

    // Image string and resource tables use a fixed-width byte count.
    fun string32(text: String) {
        u32(text.length.toUInt())
        raw(text)
    }

    // Zero bytes up to the next multiple of `n` (section alignment).
    fun align(n: Int) {
        while (buf.size % n != 0) buf.put(0.toUByte())
    }

    // Overwrites the little-endian u64 at `at`, which must already be written
    // (the header checksum, patched once the sections exist).
    fun patchU64(at: Int, v: ULong) {
        for (i in 0 until 8) buf[at + i] = ((v shr (8 * i)) and 255uL).toUByte()
    }

    fun toImmutableArray(): ImmutableArray<UByte> = buf.toImmutableArray()
}
