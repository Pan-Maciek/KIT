// Standard String: one heap object whose UTF-8 bytes are stored inline after the header
// (`private inline val`, see docs/design/inline-fields.md); there is no terminating NUL.
// `s.length` is the byte count (the compiler reads it straight from the object).
//
// Only the standard library can construct a String (`String(n)` has `n` zero bytes). The `internal`
// members and functions below fill a fresh one before it is handed out, so it is never changed after.

class String(n: Int) {
    private inline val data: Array<UByte> = Array<UByte>(n)

    fun isEmpty(): Boolean = data.size == 0

    fun byteAt(index: Int): UByte {
        if (index !in 0..<data.size) indexOutOfBounds(index, data.size)
        return data[index]
    }

    fun toByteArray(): Array<UByte> {
        val out = Array<UByte>(data.size)
        for (i in 0 until data.size) out[i] = data[i]
        return out
    }

    // Building (a new String only, before anyone else sees it).
    internal fun setByte(at: Int, b: UByte) {
        data[at] = b
    }

    // `len` bytes of `src` from `from`, at `at`.
    internal fun copyBytes(at: Int, src: ReadOnlyArray<UByte>, from: Int, len: Int) {
        for (i in 0 until len) data[at + i] = src[from + i]
    }

    internal fun copyString(at: Int, other: String) {
        for (i in 0 until other.data.size) data[at + i] = other.data[i]
    }

    override fun toString(): String = this

    operator fun equals(other: String): Boolean = contentEquals(other)

    fun contentEquals(other: String): Boolean {
        if (this === other) return true
        if (data.size != other.data.size) return false
        for (i in 0 until data.size) {
            if (data[i] != other.data[i]) return false
        }
        return true
    }

    fun compareTo(other: String): Int {
        val n = if (data.size < other.data.size) data.size else other.data.size
        for (i in 0 until n) {
            val a = data[i].toInt()
            val b = other.data[i].toInt()
            if (a != b) return a - b
        }
        return data.size - other.data.size
    }

    override fun hashCode(): ULong {
        var h = 14695981039346656037uL
        for (i in 0 until data.size) {
            h = (h xor data[i].toULong()) * 1099511628211uL
        }
        return h
    }

    fun plus(other: String): String {
        val out = String(data.size + other.data.size)
        out.copyString(0, this)
        out.copyString(data.size, other)
        return out
    }

    fun substring(start: Int, end: Int): String {
        val length = data.size
        if (start < 0 || end !in start..length) {
            outOfBounds("range [" + stringOf(start) + ", " + stringOf(end) + ") out of bounds for length " + stringOf(length))
        }
        if ((start < length && (data[start].toInt() and 0xC0) == 0x80) ||
            (end < length && (data[end].toInt() and 0xC0) == 0x80)) {
            throw IllegalArgumentException("substring index is not on a UTF-8 character boundary")
        }
        val out = String(end - start)
        for (i in start until end) out.data[i - start] = data[i]
        return out
    }

    fun substring(start: Int): String = substring(start, data.size)

    // Whether `other` occurs in this string at byte offset `off`.
    private fun regionMatches(off: Int, other: String): Boolean {
        if (off < 0 || off + other.data.size > data.size) return false
        for (i in 0 until other.data.size) {
            if (data[off + i] != other.data[i]) return false
        }
        return true
    }

    fun startsWith(prefix: String): Boolean = regionMatches(0, prefix)

    fun endsWith(suffix: String): Boolean = regionMatches(data.size - suffix.data.size, suffix)

    fun indexOf(target: UByte, fromIndex: Int): Int {
        val start = if (fromIndex < 0) 0 else fromIndex
        for (i in start until data.size) {
            if (data[i] == target) return i
        }
        return -1
    }

    fun indexOf(ch: Char): Int {
        val code = ch.code
        if (code < 0x80) return indexOf(code.toUByte(), 0)
        return indexOf(stringOf(ch), 0)
    }

    fun indexOf(sub: String): Int = indexOf(sub, 0)

    fun indexOf(sub: String, fromIndex: Int): Int {
        val start = if (fromIndex < 0) 0 else fromIndex
        if (sub.data.size == 0) return if (start <= data.size) start else -1
        for (i in start..data.size - sub.data.size) {
            if (regionMatches(i, sub)) return i
        }
        return -1
    }

    fun contains(sub: String): Boolean = indexOf(sub) >= 0
}

// A String of `len` bytes of `src` from `from`, which must be valid UTF-8 (one allocation).
internal fun makeString(src: ReadOnlyArray<UByte>, from: Int, len: Int): String {
    val out = String(len)
    out.copyBytes(0, src, from, len)
    return out
}

internal fun makeStringFromByte(b: UByte): String {
    val out = String(1)
    out.setByte(0, b)
    return out
}

// The decimal text of a number: `count` digits stored least significant first in `digits`, after a '-' if `neg`.
internal fun makeStringFromDigits(digits: ReadOnlyArray<UByte>, count: Int, neg: Boolean): String {
    val out = String(if (neg) count + 1 else count)
    var pos = 0
    if (neg) {
        out.setByte(0, 45.toUByte())
        pos = 1
    }
    for (i in 0 until count) out.setByte(pos + i, digits[count - 1 - i])
    return out
}

// `==` on Strings (looked up by name by the front ends).
fun stringEquals(a: String?, b: String?): Boolean =
    if (a == null) b == null else b != null && a.contentEquals(b)
