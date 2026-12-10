// Growable byte buffer for building Strings.

class StringBuilder {
    private var buf: ByteArray = ByteArray(16)
    var length: Int = 0

    private fun ensure(extra: Int) {
        val need = length + extra
        if (need <= buf.size) return
        var cap = buf.size * 2
        while (cap < need) cap *= 2
        val next = ByteArray(cap)
        for (i in 0 until length) next[i] = buf[i]
        buf = next
    }

    fun clear() {
        length = 0
    }

    fun appendByte(b: Byte): StringBuilder {
        ensure(1)
        buf[length] = b
        length++
        return this
    }

    fun appendChar(c: Char): StringBuilder {
        val cp = c.code
        if (cp < 0x80) {
            appendByte(cp.toByte())
        } else if (cp < 0x800) {
            ensure(2)
            buf[length] = (0xC0 or (cp shr 6)).toByte()
            buf[length + 1] = (0x80 or (cp and 0x3F)).toByte()
            length += 2
        } else if (cp < 0x10000) {
            ensure(3)
            buf[length] = (0xE0 or (cp shr 12)).toByte()
            buf[length + 1] = (0x80 or ((cp shr 6) and 0x3F)).toByte()
            buf[length + 2] = (0x80 or (cp and 0x3F)).toByte()
            length += 3
        } else {
            ensure(4)
            buf[length] = (0xF0 or (cp shr 18)).toByte()
            buf[length + 1] = (0x80 or ((cp shr 12) and 0x3F)).toByte()
            buf[length + 2] = (0x80 or ((cp shr 6) and 0x3F)).toByte()
            buf[length + 3] = (0x80 or (cp and 0x3F)).toByte()
            length += 4
        }
        return this
    }

    fun append(s: String): StringBuilder {
        val n = s.length
        if (n == 0) return this
        ensure(n)
        for (i in 0 until n) buf[length + i] = s.byteAt(i)
        length += n
        return this
    }

    fun appendLine(s: String): StringBuilder = append(s).appendByte(10.toByte())

    // The parts separated by `separator`.
    fun appendJoined(parts: List<String>, separator: String): StringBuilder {
        for (i in 0 until parts.size()) {
            if (i > 0) append(separator)
            append(parts.get(i))
        }
        return this
    }

    fun appendInt(n: Int): StringBuilder = append(intToString(n))
    fun appendLong(n: Long): StringBuilder = append(longToString(n))
    fun appendDouble(d: Double): StringBuilder = append(doubleToString(d))
    fun appendBool(b: Boolean): StringBuilder = append(boolToString(b))

    fun toString(): String {
        val out = ByteArray(length + 1)
        for (i in 0 until length) out[i] = buf[i]
        return String(out)
    }
}

fun joinToString(parts: List<String>, separator: String): String =
    StringBuilder().appendJoined(parts, separator).toString()
