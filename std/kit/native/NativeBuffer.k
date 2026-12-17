package kit.native

import kit.core.*

@Native("kit.rt.nativeAllocate")
private external fun rtNativeAllocate(size: Long): NativeBuffer

@Native("kit.rt.nativeSize")
private external fun rtNativeSize(buffer: NativeBuffer): Long

@Native("kit.rt.nativeClose")
private external fun rtNativeClose(buffer: NativeBuffer)

@Native("kit.rt.nativeGet")
private external fun rtNativeGet(buffer: NativeBuffer, index: Long): UByte

@Native("kit.rt.nativeSet")
private external fun rtNativeSet(buffer: NativeBuffer, index: Long, value: UByte)

/// No NUL terminator was found within the buffer and Kit string length limit.
error object UnterminatedCString

error set CStringError = { UnterminatedCString, InvalidUtf8 }

/// Owns zero-initialized bytes outside the moving heap. Close promptly to
/// release storage; otherwise the collector releases it with the last alias.
class NativeBuffer {
    /// Allocates `size` bytes, charged against the VM heap limit.
    constructor fun allocate(size: Long): NativeBuffer {
        require(size >= 0L, "negative native buffer size")
        return rtNativeAllocate(size)
    }

    /// Copies UTF-8 bytes with one trailing NUL. Embedded NULs would truncate the C string.
    constructor fun fromCString(text: String): NativeBuffer {
        for (i in 0 until text.length) {
            require(text.byteAt(i).toInt() != 0, "embedded NUL in C string")
        }
        val buffer = NativeBuffer.allocate(text.length.toLong() + 1L)
        for (i in 0 until text.length) buffer[i.toLong()] = text.byteAt(i)
        // Allocation already zeroed the terminator.
        return buffer
    }

    /// Copies bytes up to the first NUL, validating UTF-8 without reading past the allocation.
    fun readCString(): CStringError!String {
        check(!isClosed, "native buffer is closed")
        val limit = size
        var n = 0
        while (n.toLong() < limit) {
            if (this[n.toLong()].toInt() == 0) {
                val bytes = Array<UByte>(n)
                copyInto(bytes, 0L)
                return try stringFromBytes(bytes, n)
            }
            if (n == 2147483647) return UnterminatedCString
            n++
        }
        return UnterminatedCString
    }

    /// The number of bytes, or zero after close.
    val size: Long get() = if (isClosed) 0L else rtNativeSize(this)

    val isClosed: Boolean get() = rtNativeSize(this) < 0L

    /// Copies every byte of `source` into this buffer starting at `offset`.
    /// Fails when closed or when the range is out of bounds.
    fun copyFrom(source: ReadOnlyArray<UByte>, offset: Long) {
        check(!isClosed, "native buffer is closed")
        val count = source.size.toLong()
        checkRange(offset, count)
        for (i in 0 until source.size) this[offset + i.toLong()] = source[i]
    }

    /// Copies every element of `destination` from this buffer starting at `offset`.
    /// Fails when closed or when the range is out of bounds.
    fun copyInto(destination: Array<UByte>, offset: Long) {
        check(!isClosed, "native buffer is closed")
        val count = destination.size.toLong()
        checkRange(offset, count)
        for (i in 0 until destination.size) destination[i] = this[offset + i.toLong()]
    }

    private fun checkRange(offset: Long, count: Long) {
        if (offset < 0L || offset > size - count) {
            outOfBounds("cannot copy $count bytes at offset $offset in buffer of size $size")
        }
    }

    /// Releases the storage for all aliases. Repeated calls do nothing.
    fun close() = rtNativeClose(this)

    operator fun get(index: Long): UByte {
        check(!isClosed, "native buffer is closed")
        return rtNativeGet(this, index)
    }

    operator fun set(index: Long, value: UByte) {
        check(!isClosed, "native buffer is closed")
        rtNativeSet(this, index, value)
    }
}
