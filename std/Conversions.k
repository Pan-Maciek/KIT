// Conversions between Strings, bytes and numbers.

@Native("kit.rt.doubleToBytes")
private external fun rtDoubleToBytes(d: Double): Array<UByte>

@Native("kit.rt.doubleToBits")
private external fun rtDoubleToBits(d: Double): Long

@Native("kit.rt.bitsToDouble")
private external fun rtBitsToDouble(bits: Long): Double

@Native("kit.rt.parseDouble")
private external fun rtParseDouble(bytes: ReadOnlyArray<UByte>, len: Int): Double

@Native("kit.rt.parseDoubleStrict")
private external fun rtParseDoubleStrict(bytes: ReadOnlyArray<UByte>, len: Int): Double

@Native("kit.rt.lastParseStatus")
private external fun rtLastParseStatus(): Int

@Native("kit.rt.stringFromBytes")
private external fun rtStringFromBytes(bytes: ReadOnlyArray<UByte>, len: Int): String?

// The bytes are not valid UTF-8.
error object InvalidUtf8

// The text is not a number (empty, a lone sign, a stray character).
error object InvalidNumber

// The text is a number, but outside the range of the type.
error object NumberOverflow

error set ParseError = { InvalidNumber, NumberOverflow }

// The String of the first `len` bytes, which must be valid UTF-8.
fun stringFromBytes(bytes: ReadOnlyArray<UByte>, len: Int): InvalidUtf8!String =
    rtStringFromBytes(bytes, len) ?: return InvalidUtf8

// The text of a primitive value; string templates call these.
fun stringOf(n: Int): String = stringOf(n.toLong())
fun stringOf(b: Byte): String = stringOf(b.toInt())
fun stringOf(b: UByte): String = stringOf(b.toInt())
fun stringOf(n: Short): String = stringOf(n.toInt())
fun stringOf(n: UShort): String = stringOf(n.toInt())
fun stringOf(n: UInt): String = stringOf(n.toLong())

fun stringOf(n: ULong): String {
    // Above Long.MAX_VALUE: the last digit is split off first.
    if (n <= 9223372036854775807uL) return stringOf(n.toLong())
    return stringOf((n / 10u).toLong()) + stringOf((n % 10u).toLong())
}

fun stringOf(n: Long): String {
    if (n == 0L) return "0"
    if (n == -9223372036854775808L) return "-9223372036854775808"
    val neg = n < 0L
    var v = if (neg) -n else n
    val tmp = Array<UByte>(24)
    var count = 0
    while (v > 0L) {
        val d = (v % 10L).toInt()
        tmp[count] = (48 + d).toUByte()
        count++
        v /= 10L
    }
    val total = count + if (neg) 1 else 0
    val out = Array<UByte>(total + 1)
    var pos = 0
    if (neg) {
        out[0] = 45.toUByte()
        pos = 1
    }
    for (i in 0 until count) {
        out[pos + i] = tmp[count - 1 - i]
    }
    return String(out.unsafeFreeze())
}

// The 64-bit pattern of a double: the IR's i64 value for f64 constants
// (`const.f64`, 64-bit constant-pool entries).
fun doubleToBits(d: Double): Long = rtDoubleToBits(d)

fun bitsToDouble(bits: Long): Double = rtBitsToDouble(bits)

fun stringOf(d: Double): String {
    val raw = rtDoubleToBytes(d)
    val out = Array<UByte>(raw.size + 1)
    for (i in 0 until raw.size) out[i] = raw[i]
    return String(out.unsafeFreeze())
}

fun stringOf(b: Boolean): String = if (b) "true" else "false"

fun stringOf(c: Char): String {
    val sb = StringBuilder()
    sb.append(c)
    return sb.toString()
}

// An absent value reads as "null", as string templates print it.
fun stringOf(x: Int?): String = if (x == null) "null" else stringOf(x)
fun stringOf(x: Long?): String = if (x == null) "null" else stringOf(x)
fun stringOf(x: Double?): String = if (x == null) "null" else stringOf(x)
fun stringOf(x: Boolean?): String = if (x == null) "null" else stringOf(x)
fun stringOf(x: Char?): String = if (x == null) "null" else stringOf(x)
fun stringOf(x: Byte?): String = if (x == null) "null" else stringOf(x)
fun stringOf(x: UByte?): String = if (x == null) "null" else stringOf(x)
fun stringOf(x: Short?): String = if (x == null) "null" else stringOf(x)
fun stringOf(x: UShort?): String = if (x == null) "null" else stringOf(x)
fun stringOf(x: UInt?): String = if (x == null) "null" else stringOf(x)
fun stringOf(x: ULong?): String = if (x == null) "null" else stringOf(x)

// A decimal integer with an optional sign: the whole text, at least one digit.
fun parseInt(s: String): ParseError!Int {
    val v = try parseLong(s)
    if (v < -2147483648L || v > 2147483647L) return NumberOverflow
    return v.toInt()
}

fun parseLong(s: String): ParseError!Long {
    val n = s.length
    if (n == 0) return InvalidNumber
    var i = 0
    var neg = false
    val first = s.byteAt(0)
    if (first == 45.toUByte()) {
        neg = true
        i = 1
    } else if (first == 43.toUByte()) {
        i = 1
    }
    if (i == n) return InvalidNumber
    // The magnitude is built negative, as that range holds Long.MIN_VALUE. An
    // overflow does not stop the scan: a stray character after it is still
    // an InvalidNumber.
    var acc = 0L
    var overflow = false
    while (i < n) {
        val d = s.byteAt(i).toInt() - 48
        if (d !in 0..9) return InvalidNumber
        if (!overflow) {
            if (acc < (-9223372036854775807L - 1L + d.toLong()) / 10L) overflow = true
            else acc = acc * 10L - d.toLong()
        }
        i++
    }
    if (overflow) return NumberOverflow
    if (neg) return acc
    if (acc == -9223372036854775807L - 1L) return NumberOverflow
    return -acc
}

// A decimal number with an optional sign, fraction and exponent (or inf / nan),
// the whole text. A value too small for a Double is 0, not an error.
fun parseDouble(s: String): ParseError!Double {
    val raw = s.toByteArray()
    val d = rtParseDoubleStrict(raw, raw.size)
    val status = rtLastParseStatus()
    if (status == 1) return InvalidNumber
    if (status == 2) return NumberOverflow
    return d
}

fun byteToString(b: UByte): String {
    val out = Array<UByte>(2)
    out[0] = b
    return String(out.unsafeFreeze())
}

// Whether bytes[from, to) is valid UTF-8 (no overlongs, surrogates or code
// points above U+10FFFF); the same rules as kit::is_valid_utf8.
fun isValidUtf8(bytes: ReadOnlyArray<UByte>, from: Int, to: Int): Boolean {
    var i = from
    while (i < to) {
        val b = bytes[i].toInt()
        if (b < 0x80) {
            i++
        } else if (b in 0xC2..0xDF) {
            if (!isUtf8Cont(bytes, i + 1, to)) return false
            i += 2
        } else if (b in 0xE0..0xEF) {
            if (!isUtf8Cont(bytes, i + 1, to) || !isUtf8Cont(bytes, i + 2, to)) return false
            val b1 = bytes[i + 1].toInt()
            if (b == 0xE0 && b1 < 0xA0) return false  // overlong
            if (b == 0xED && b1 > 0x9F) return false  // surrogates
            i += 3
        } else if (b in 0xF0..0xF4) {
            if (!isUtf8Cont(bytes, i + 1, to) || !isUtf8Cont(bytes, i + 2, to) || !isUtf8Cont(bytes, i + 3, to)) return false
            val b1 = bytes[i + 1].toInt()
            if (b == 0xF0 && b1 < 0x90) return false  // overlong
            if (b == 0xF4 && b1 > 0x8F) return false  // > U+10FFFF
            i += 4
        } else {
            return false
        }
    }
    return true
}

private fun isUtf8Cont(bytes: ReadOnlyArray<UByte>, k: Int, to: Int): Boolean =
    k < to && (bytes[k].toInt() and 0xC0) == 0x80

// `a == b` where the values are generic: equality as `Any` has it.
fun <T> __sameValue(a: T, b: T): Boolean = a == b

// The primitives' methods. `this` is the value; the box that carries one as
// `Any` is generated from these.
class Byte {
    fun toString(): String = stringOf(this)
    fun hashCode(): ULong = hashOf(this)
    fun equals(other: Byte): Boolean = this == other
}

class UByte {
    fun toString(): String = stringOf(this)
    fun hashCode(): ULong = hashOf(this)
    fun equals(other: UByte): Boolean = this == other
}

class Short {
    fun toString(): String = stringOf(this)
    fun hashCode(): ULong = hashOf(this)
    fun equals(other: Short): Boolean = this == other
}

class UShort {
    fun toString(): String = stringOf(this)
    fun hashCode(): ULong = hashOf(this)
    fun equals(other: UShort): Boolean = this == other
}

class Int {
    fun toString(): String = stringOf(this)
    fun hashCode(): ULong = hashOf(this)
    fun equals(other: Int): Boolean = this == other
}

class UInt {
    fun toString(): String = stringOf(this)
    fun hashCode(): ULong = hashOf(this)
    fun equals(other: UInt): Boolean = this == other
}

class Long {
    fun toString(): String = stringOf(this)
    fun hashCode(): ULong = hashOf(this)
    fun equals(other: Long): Boolean = this == other
}

class ULong {
    fun toString(): String = stringOf(this)
    fun hashCode(): ULong = hashOf(this)
    fun equals(other: ULong): Boolean = this == other
}

class Char {
    fun toString(): String = stringOf(this)
    fun hashCode(): ULong = hashOf(this)
    fun equals(other: Char): Boolean = this == other
}

class Boolean {
    fun toString(): String = stringOf(this)
    fun hashCode(): ULong = hashOf(this)
    fun equals(other: Boolean): Boolean = this == other
}

class Double {
    fun toString(): String = stringOf(this)
    fun hashCode(): ULong = hashOf(this)
    fun equals(other: Double): Boolean = __sameValue(this, other)
}
