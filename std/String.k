// Standard String (backed by an ImmutableArray<Byte> with a hidden trailing NUL
// byte so C interop is zero-copy).

class String(private val bytes: ImmutableArray<Byte>) {
    val length: Int = bytes.size - 1

    fun isEmpty(): Boolean = length == 0

    fun byteAt(index: Int): Byte {
        if (index < 0 || index >= length) indexOutOfBounds(index, length)
        return bytes[index]
    }

    fun toByteArray(): Array<Byte> {
        val out = Array<Byte>(length)
        for (i in 0 until length) out[i] = bytes[i]
        return out
    }

    override fun toString(): String = this

    operator fun equals(other: String): Boolean = contentEquals(other)

    fun contentEquals(other: String): Boolean {
        if (this === other) return true
        if (length != other.length) return false
        for (i in 0 until length) {
            if (bytes[i] != other.bytes[i]) return false
        }
        return true
    }

    fun compareTo(other: String): Int {
        val n = if (length < other.length) length else other.length
        for (i in 0 until n) {
            val a = bytes[i].toInt() and 0xFF
            val b = other.bytes[i].toInt() and 0xFF
            if (a != b) return a - b
        }
        return length - other.length
    }

    override fun hashCode(): Int {
        var h = -2128831035
        for (i in 0 until length) {
            h = (h xor (bytes[i].toInt() and 0xFF)) * 16777619
        }
        return h
    }

    fun plus(other: String): String {
        val out = Array<Byte>(length + other.length + 1)
        for (i in 0 until length) out[i] = bytes[i]
        for (i in 0 until other.length) out[length + i] = other.bytes[i]
        return String(out.unsafeFreeze())
    }

    fun substring(start: Int, end: Int): String {
        if (start < 0 || end < start || end > length) {
            panic("range [" + stringOf(start) + ", " + stringOf(end) + ") out of bounds for length " + stringOf(length))
        }
        val n = end - start
        val out = Array<Byte>(n + 1)
        for (i in 0 until n) out[i] = bytes[start + i]
        return String(out.unsafeFreeze())
    }

    fun substring(start: Int): String = substring(start, length)

    // Whether `other` occurs in this string at byte offset `off`.
    private fun regionMatches(off: Int, other: String): Boolean {
        if (off < 0 || off + other.length > length) return false
        for (i in 0 until other.length) {
            if (bytes[off + i] != other.bytes[i]) return false
        }
        return true
    }

    fun startsWith(prefix: String): Boolean = regionMatches(0, prefix)

    fun endsWith(suffix: String): Boolean = regionMatches(length - suffix.length, suffix)

    fun indexOf(target: Byte, fromIndex: Int): Int {
        val start = if (fromIndex < 0) 0 else fromIndex
        for (i in start until length) {
            if (bytes[i] == target) return i
        }
        return -1
    }

    fun indexOf(ch: Char): Int {
        val code = ch.code
        if (code < 0x80) return indexOf(code.toByte(), 0)
        return indexOf(stringOf(ch), 0)
    }

    fun indexOf(sub: String): Int = indexOf(sub, 0)

    fun indexOf(sub: String, fromIndex: Int): Int {
        val start = if (fromIndex < 0) 0 else fromIndex
        if (sub.length == 0) return if (start <= length) start else -1
        for (i in start..length - sub.length) {
            if (regionMatches(i, sub)) return i
        }
        return -1
    }

    fun contains(sub: String): Boolean = indexOf(sub) >= 0
}

// `==` on Strings (looked up by name by the front ends).
fun stringEquals(a: String?, b: String?): Boolean =
    if (a == null) b == null else b != null && a.contentEquals(b)
