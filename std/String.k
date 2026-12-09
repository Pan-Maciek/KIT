// Standard String and StringBuilder (backed by an immutable ByteArray with a
// hidden trailing NUL byte so C interop is zero-copy).

@Native("kit.rt.doubleToBytes")
private external fun rtDoubleToBytes(d: Double): ByteArray

@Native("kit.rt.parseDouble")
private external fun rtParseDouble(bytes: ByteArray, len: Int): Double

@Native("kit.rt.stringFromBytes")
private external fun rtStringFromBytes(bytes: ByteArray, len: Int): String?

class String(private val bytes: ByteArray) {
    val length: Int = bytes.size - 1

    fun isEmpty(): Boolean = length == 0

    fun byteAt(index: Int): Byte {
        if (index < 0 || index >= length) return bytes[bytes.size]
        return bytes[index]
    }

    fun toByteArray(): ByteArray {
        val out = ByteArray(length)
        for (i in 0 until length) out[i] = bytes[i]
        return out
    }

    fun equals(other: String?): Boolean {
        if (other == null) return false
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

    fun hashCode(): Int {
        var h = -2128831035
        for (i in 0 until length) {
            h = (h xor (bytes[i].toInt() and 0xFF)) * 16777619
        }
        return h
    }

    fun plus(other: String): String {
        val out = ByteArray(length + other.length + 1)
        for (i in 0 until length) out[i] = bytes[i]
        for (i in 0 until other.length) out[length + i] = other.bytes[i]
        return String(out)
    }

    fun substring(start: Int, end: Int): String {
        if (start < 0 || end < start || end > length) {
            val boom = bytes[bytes.size]
        }
        val n = end - start
        val out = ByteArray(n + 1)
        for (i in 0 until n) out[i] = bytes[start + i]
        return String(out)
    }

    fun substringFrom(start: Int): String = substring(start, length)

    fun startsWith(prefix: String): Boolean {
        if (prefix.length > length) return false
        for (i in 0 until prefix.length) {
            if (bytes[i] != prefix.bytes[i]) return false
        }
        return true
    }

    fun endsWith(suffix: String): Boolean {
        if (suffix.length > length) return false
        val off = length - suffix.length
        for (i in 0 until suffix.length) {
            if (bytes[off + i] != suffix.bytes[i]) return false
        }
        return true
    }

    fun indexOfByte(target: Byte, fromIndex: Int): Int {
        val start = if (fromIndex < 0) 0 else fromIndex
        for (i in start until length) {
            if (bytes[i] == target) return i
        }
        return -1
    }

    fun indexOf(ch: Char): Int {
        val code = ch.code
        if (code < 0x80) return indexOfByte(code.toByte(), 0)
        return indexOfString(charToString(ch), 0)
    }

    fun indexOfString(sub: String, fromIndex: Int): Int {
        val start = if (fromIndex < 0) 0 else fromIndex
        if (sub.length == 0) return if (start <= length) start else -1
        val limit = length - sub.length
        for (i in start..limit) {
            var ok = true
            for (j in 0 until sub.length) {
                if (bytes[i + j] != sub.bytes[j]) {
                    ok = false
                    break
                }
            }
            if (ok) return i
        }
        return -1
    }

    fun contains(sub: String): Boolean = indexOfString(sub, 0) >= 0
}

fun stringEquals(a: String?, b: String?): Boolean {
    if (a === b) return true
    if (a == null || b == null) return false
    return a.equals(b)
}

fun stringFromBytes(bytes: ByteArray, len: Int): String? = rtStringFromBytes(bytes, len)

fun intToString(n: Int): String = longToString(n.toLong())

fun longToString(n: Long): String {
    if (n == 0L) return "0"
    if (n == -9223372036854775808L) return "-9223372036854775808"
    val neg = n < 0L
    var v = if (neg) -n else n
    val tmp = ByteArray(24)
    var count = 0
    while (v > 0L) {
        val d = (v % 10L).toInt()
        tmp[count] = (48 + d).toByte()
        count++
        v /= 10L
    }
    val total = count + if (neg) 1 else 0
    val out = ByteArray(total + 1)
    var pos = 0
    if (neg) {
        out[0] = 45.toByte()
        pos = 1
    }
    for (i in 0 until count) {
        out[pos + i] = tmp[count - 1 - i]
    }
    return String(out)
}

fun doubleToString(d: Double): String {
    val raw = rtDoubleToBytes(d)
    val out = ByteArray(raw.size + 1)
    for (i in 0 until raw.size) out[i] = raw[i]
    return String(out)
}

fun boolToString(b: Boolean): String = if (b) "true" else "false"

fun charToString(c: Char): String {
    val sb = StringBuilder()
    sb.appendChar(c)
    return sb.toString()
}

fun parseInt(s: String): Int = parseLong(s).toInt()

fun parseLong(s: String): Long {
    if (s.length == 0) return 0L
    var i = 0
    var neg = false
    if (s.byteAt(0) == 45.toByte()) {
        neg = true
        i = 1
    } else if (s.byteAt(0) == 43.toByte()) {
        i = 1
    }
    var acc = 0L
    while (i < s.length) {
        val d = (s.byteAt(i).toInt() and 0xFF) - 48
        if (d < 0 || d > 9) break
        acc = acc * 10L + d.toLong()
        i++
    }
    return if (neg) -acc else acc
}

fun parseDouble(s: String): Double {
    val raw = s.toByteArray()
    return rtParseDouble(raw, raw.size)
}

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

    fun appendLine(s: String): StringBuilder {
        append(s)
        appendByte(10.toByte())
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
