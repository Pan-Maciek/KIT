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

/// Owns zero-initialized bytes outside the moving heap. Close promptly to
/// release storage; otherwise the collector releases it with the last alias.
class NativeBuffer {
    /// Allocates `size` bytes, charged against the VM heap limit.
    constructor fun allocate(size: Long): NativeBuffer {
        require(size >= 0L, "negative native buffer size")
        return rtNativeAllocate(size)
    }

    /// The number of bytes, or zero after close.
    val size: Long get() = if (isClosed) 0L else rtNativeSize(this)

    val isClosed: Boolean get() = rtNativeSize(this) < 0L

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
