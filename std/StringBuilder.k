// Growable byte buffer for building Strings.

class StringBuilder {
    private var buf: Array<UByte> = Array<UByte>(16)
    var length: Int = 0

    private fun ensure(extra: Int) {
        val need = length + extra
        if (need <= buf.size) return
        var cap = buf.size * 2
        while (cap < need) cap *= 2
        val next = Array<UByte>(cap)
        for (i in 0 until length) next[i] = buf[i]
        buf = next
    }

    fun clear() {
        length = 0
    }

    fun appendByte(b: UByte): StringBuilder {
        ensure(1)
        buf[length] = b
        length++
        return this
    }

    fun append(c: Char): StringBuilder {
        val cp = c.code
        if (cp < 0x80) {
            appendByte(cp.toUByte())
        } else if (cp < 0x800) {
            ensure(2)
            buf[length] = (0xC0 or (cp shr 6)).toUByte()
            buf[length + 1] = (0x80 or (cp and 0x3F)).toUByte()
            length += 2
        } else if (cp < 0x10000) {
            ensure(3)
            buf[length] = (0xE0 or (cp shr 12)).toUByte()
            buf[length + 1] = (0x80 or ((cp shr 6) and 0x3F)).toUByte()
            buf[length + 2] = (0x80 or (cp and 0x3F)).toUByte()
            length += 3
        } else {
            ensure(4)
            buf[length] = (0xF0 or (cp shr 18)).toUByte()
            buf[length + 1] = (0x80 or ((cp shr 12) and 0x3F)).toUByte()
            buf[length + 2] = (0x80 or ((cp shr 6) and 0x3F)).toUByte()
            buf[length + 3] = (0x80 or (cp and 0x3F)).toUByte()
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

    fun appendLine(s: String): StringBuilder = append(s).appendByte(10.toUByte())

    // The parts separated by `separator`.
    fun appendJoined(parts: List<String>, separator: String): StringBuilder {
        for (i in 0 until parts.size()) {
            if (i > 0) append(separator)
            append(parts.get(i))
        }
        return this
    }

    fun append(n: Int): StringBuilder = append(stringOf(n))
    fun append(n: Long): StringBuilder = append(stringOf(n))
    fun append(n: UInt): StringBuilder = append(stringOf(n))
    fun append(n: ULong): StringBuilder = append(stringOf(n))
    fun append(d: Double): StringBuilder = append(stringOf(d))
    fun append(b: Boolean): StringBuilder = append(stringOf(b))

    override fun toString(): String {
        val out = Array<UByte>(length + 1)
        for (i in 0 until length) out[i] = buf[i]
        return String(out.unsafeFreeze())
    }
}

fun joinToString(parts: List<String>, separator: String): String =
    StringBuilder().appendJoined(parts, separator).toString()
