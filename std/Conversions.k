// Conversions between Strings, bytes and numbers.

@Native("kit.rt.doubleToBytes")
private external fun rtDoubleToBytes(d: Double): ByteArray

@Native("kit.rt.parseDouble")
private external fun rtParseDouble(bytes: ByteArray, len: Int): Double

@Native("kit.rt.stringFromBytes")
private external fun rtStringFromBytes(bytes: ByteArray, len: Int): String?

fun stringFromBytes(bytes: ByteArray, len: Int): String? = rtStringFromBytes(bytes, len)

fun stringOf(n: Int): String = intToString(n)
fun stringOf(b: Byte): String = intToString(b.toInt())
fun stringOf(n: Long): String = longToString(n)
fun stringOf(d: Double): String = doubleToString(d)
fun stringOf(b: Boolean): String = boolToString(b)
fun stringOf(c: Char): String = charToString(c)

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

fun byteToString(b: Byte): String {
    val out = ByteArray(2)
    out[0] = b
    return String(out)
}

// v read as an unsigned 64-bit value, in decimal.
fun ulongToString(v: Long): String {
    if (v >= 0L) return longToString(v)
    val q = (v ushr 1) / 5L
    return longToString(q) + longToString(v - q * 10L)
}

// a > b, both read as unsigned 64-bit values.
fun ulongGreater(a: Long, b: Long): Boolean =
    if ((a < 0L) != (b < 0L)) a < 0L else a > b

// Whether bytes[from, to) is valid UTF-8 (no overlongs, surrogates or code
// points above U+10FFFF); the same rules as kit::is_valid_utf8.
fun isValidUtf8(bytes: ByteArray, from: Int, to: Int): Boolean {
    var i = from
    while (i < to) {
        val b = bytes[i].toInt() and 0xFF
        if (b < 0x80) {
            i++
        } else if (b >= 0xC2 && b <= 0xDF) {
            if (!isUtf8Cont(bytes, i + 1, to)) return false
            i += 2
        } else if (b >= 0xE0 && b <= 0xEF) {
            if (!isUtf8Cont(bytes, i + 1, to) || !isUtf8Cont(bytes, i + 2, to)) return false
            val b1 = bytes[i + 1].toInt() and 0xFF
            if (b == 0xE0 && b1 < 0xA0) return false  // overlong
            if (b == 0xED && b1 > 0x9F) return false  // surrogates
            i += 3
        } else if (b >= 0xF0 && b <= 0xF4) {
            if (!isUtf8Cont(bytes, i + 1, to) || !isUtf8Cont(bytes, i + 2, to) || !isUtf8Cont(bytes, i + 3, to)) return false
            val b1 = bytes[i + 1].toInt() and 0xFF
            if (b == 0xF0 && b1 < 0x90) return false  // overlong
            if (b == 0xF4 && b1 > 0x8F) return false  // > U+10FFFF
            i += 4
        } else {
            return false
        }
    }
    return true
}

private fun isUtf8Cont(bytes: ByteArray, k: Int, to: Int): Boolean =
    k < to && ((bytes[k].toInt() and 0xFF) and 0xC0) == 0x80
