package kit.io

import kit.core.*

// A growable byte buffer, and little-endian reads and writes.

/// A growable byte buffer for building little-endian data.
class ByteBuffer {
    private var data: Array<UByte>
    /// The number of bytes written.
    var size: Int = 0

    /// Creates an empty buffer.
    constructor fun new(): ByteBuffer = ByteBuffer { data = Array<UByte>(64) }

    /// Reserves room for `capacity` bytes without changing the initial length of zero.
    constructor fun withCapacity(capacity: Int): ByteBuffer {
        require(capacity >= 0, "negative buffer capacity")
        return ByteBuffer { data = Array<UByte>(capacity) }
    }

    private fun ensure(extra: Int) {
        if (extra <= data.size - size) return
        val cap = grownCapacity(data.size, size, extra)
        val next = Array<UByte>(cap)
        for (i in 0 until size) next[i] = data[i]
        data = next
    }

    /// Discards the written bytes and keeps the allocation for reuse.
    fun clear() {
        size = 0
    }

    /// Appends one byte.
    fun put(v: UByte) {
        ensure(1)
        data[size] = v
        size++
    }

    /// Appends `v` as two little-endian bytes.
    fun putUShort(v: UShort) {
        put(v.toUByte())
        put((v.toUInt() shr 8).toUByte())
    }

    /// Appends `v` as four little-endian bytes.
    fun putUInt(v: UInt) {
        putUShort(v.toUShort())
        putUShort((v shr 16).toUShort())
    }

    /// Appends `v` as eight little-endian bytes.
    fun putULong(v: ULong) {
        putUInt(v.toUInt())
        putUInt((v shr 32).toUInt())
    }

    /// Appends every byte of `bytes`.
    fun putAll(bytes: ReadOnlyArray<UByte>) {
        ensure(bytes.size)
        for (i in 0 until bytes.size) data[size + i] = bytes[i]
        size += bytes.size
    }

    /// Appends the UTF-8 bytes of `text` without a length prefix or terminator.
    fun putAll(text: String) {
        ensure(text.length)
        for (i in 0 until text.length) data[size + i] = text.byteAt(i)
        size += text.length
    }

    /// The byte at `index` that was already written; fails when out of range.
    fun byteAt(index: Int): UByte {
        if (index !in 0..<size) {
            outOfBounds("index " + stringOf(index) + " out of bounds for length " + stringOf(size))
        }
        return data[index]
    }

    /// Overwrites the byte at `index` that was already written (header patching).
    operator fun set(index: Int, v: UByte) {
        if (index !in 0..<size) {
            outOfBounds("index " + stringOf(index) + " out of bounds for length " + stringOf(size))
        }
        data[index] = v
    }

    /// A copy of the written bytes as an immutable array.
    fun toImmutableArray(): ImmutableArray<UByte> {
        val out = Array<UByte>(size)
        for (i in 0 until size) out[i] = data[i]
        return out.unsafeFreeze()
    }
}

/// Reads a little-endian `UShort` at byte offset `at`, bounds-checked like indexing.
fun readUShort(bytes: ReadOnlyArray<UByte>, at: Int): UShort =
    (bytes[at].toUInt() or (bytes[at + 1].toUInt() shl 8)).toUShort()

/// Reads a little-endian `UInt` at byte offset `at`, bounds-checked like indexing.
fun readUInt(bytes: ReadOnlyArray<UByte>, at: Int): UInt =
    readUShort(bytes, at).toUInt() or (readUShort(bytes, at + 2).toUInt() shl 16)

/// Reads a little-endian `ULong` at byte offset `at`.
fun readULong(bytes: ReadOnlyArray<UByte>, at: Int): ULong =
    readUInt(bytes, at).toULong() or (readUInt(bytes, at + 4).toULong() shl 32)

/// The bytes `[start, end)` as a new immutable array; fails when the range is out of bounds.
fun copyOfRange(bytes: ReadOnlyArray<UByte>, start: Int, end: Int): ImmutableArray<UByte> {
    if (start < 0 || end !in start..bytes.size) {
        outOfBounds(
            "range [" + stringOf(start) + ", " + stringOf(end) + ") out of bounds for length " +
                stringOf(bytes.size)
        )
    }
    val out = Array<UByte>(end - start)
    for (i in 0 until out.size) out[i] = bytes[start + i]
    return out.unsafeFreeze()
}
