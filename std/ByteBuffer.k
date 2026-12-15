// A growable byte buffer, and little-endian reads and writes.

class ByteBuffer {
    private var data: Array<UByte> = Array<UByte>(64)
    var size: Int = 0

    private fun ensure(extra: Int) {
        if (size + extra <= data.size) return
        var cap = data.size * 2
        while (cap < size + extra) cap *= 2
        val next = Array<UByte>(cap)
        for (i in 0 until size) next[i] = data[i]
        data = next
    }

    fun put(v: UByte) {
        ensure(1)
        data[size] = v
        size++
    }

    // Little-endian.
    fun putUShort(v: UShort) {
        put(v.toUByte())
        put((v.toUInt() shr 8).toUByte())
    }

    fun putUInt(v: UInt) {
        putUShort(v.toUShort())
        putUShort((v shr 16).toUShort())
    }

    fun putAll(bytes: ReadOnlyArray<UByte>) {
        ensure(bytes.size)
        for (i in 0 until bytes.size) data[size + i] = bytes[i]
        size += bytes.size
    }

    // Reads a byte that was already written.
    fun byteAt(index: Int): UByte {
        if (index !in 0..<size) {
            outOfBounds("index " + stringOf(index) + " out of bounds for length " + stringOf(size))
        }
        return data[index]
    }

    // Overwrites a byte that was already written (header patching).
    operator fun set(index: Int, v: UByte) {
        if (index !in 0..<size) {
            outOfBounds("index " + stringOf(index) + " out of bounds for length " + stringOf(size))
        }
        data[index] = v
    }

    // A copy of what has been written.
    fun toImmutableArray(): ImmutableArray<UByte> {
        val out = Array<UByte>(size)
        for (i in 0 until size) out[i] = data[i]
        return out.unsafeFreeze()
    }
}

// Little-endian reads at byte offset `at`, bounds-checked like indexing.
fun readUShort(bytes: ReadOnlyArray<UByte>, at: Int): UShort =
    (bytes[at].toUInt() or (bytes[at + 1].toUInt() shl 8)).toUShort()

fun readUInt(bytes: ReadOnlyArray<UByte>, at: Int): UInt =
    readUShort(bytes, at).toUInt() or (readUShort(bytes, at + 2).toUInt() shl 16)

// The bytes [start, end).
fun copyOfRange(bytes: ReadOnlyArray<UByte>, start: Int, end: Int): ImmutableArray<UByte> {
    if (start < 0 || end !in start..bytes.size) {
        outOfBounds("range [" + stringOf(start) + ", " + stringOf(end) + ") out of bounds for length " + stringOf(bytes.size))
    }
    val out = Array<UByte>(end - start)
    for (i in 0 until out.size) out[i] = bytes[start + i]
    return out.unsafeFreeze()
}
