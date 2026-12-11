package driver

// A growable byte buffer with little-endian writers.
class ByteBuffer {
    private var data: Array<Byte> = Array<Byte>(64)
    var size: Int = 0

    private fun ensure(extra: Int) {
        if (size + extra <= data.size) return
        var cap = data.size * 2
        while (cap < size + extra) cap *= 2
        val next = Array<Byte>(cap)
        for (i in 0 until size) next[i] = data[i]
        data = next
    }

    fun put8(v: Int) {
        ensure(1)
        data[size] = v.toByte()
        size++
    }

    fun put16(v: Int) {
        put8(v and 0xFF)
        put8((v ushr 8) and 0xFF)
    }

    fun put32(v: Int) {
        put16(v and 0xFFFF)
        put16(v ushr 16)
    }

    fun putAll(bytes: ReadOnlyArray<Byte>) {
        ensure(bytes.size)
        for (i in 0 until bytes.size) data[size + i] = bytes[i]
        size += bytes.size
    }

    fun toBytes(): ImmutableArray<Byte> {
        val out = Array<Byte>(size)
        for (i in 0 until size) out[i] = data[i]
        return out.unsafeFreeze()
    }
}

// Little-endian readers; the caller checks bounds. `get32` is unsigned.
fun get16(b: ReadOnlyArray<Byte>, at: Int): Int = (b[at].toInt() and 0xFF) or ((b[at + 1].toInt() and 0xFF) shl 8)

fun get32(b: ReadOnlyArray<Byte>, at: Int): Long = get16(b, at).toLong() or (get16(b, at + 2).toLong() shl 16)

fun copyOfRange(b: ReadOnlyArray<Byte>, start: Int, end: Int): ImmutableArray<Byte> {
    val out = Array<Byte>(end - start)
    for (i in 0 until out.size) out[i] = b[start + i]
    return out.unsafeFreeze()
}
