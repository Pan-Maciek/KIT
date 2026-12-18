package kit.core

// Conversions between Strings, bytes and numbers.

@Native("kit.rt.doubleToBytes")
private external fun rtDoubleToBytes(d: Double): Array<UByte>

@C("kit_double_to_bits")
private external fun rtDoubleToBits(d: Double): Long

@C("kit_bits_to_double")
private external fun rtBitsToDouble(bits: Long): Double

@Native("kit.rt.parseDouble")
private external fun rtParseDouble(bytes: ReadOnlyArray<UByte>, len: Int): Double

@Native("kit.rt.parseDoubleStrict")
private external fun rtParseDoubleStrict(bytes: ReadOnlyArray<UByte>, len: Int): Double

@Native("kit.rt.lastParseStatus")
private external fun rtLastParseStatus(): Int

@Native("kit.rt.stringFromBytes")
private external fun rtStringFromBytes(bytes: ReadOnlyArray<UByte>, len: Int): String?

@C("kit_i32_popcount")
private external fun rtIntPopcount(value: Int): Int

@C("kit_i32_leading_zeros")
private external fun rtIntLeadingZeros(value: Int): Int

@C("kit_i32_trailing_zeros")
private external fun rtIntTrailingZeros(value: Int): Int

@C("kit_i64_popcount")
private external fun rtLongPopcount(value: Long): Int

@C("kit_i64_leading_zeros")
private external fun rtLongLeadingZeros(value: Long): Int

@C("kit_i64_trailing_zeros")
private external fun rtLongTrailingZeros(value: Long): Int

/// The number of 1 bits in the value.
fun popcount(value: Int): Int = rtIntPopcount(value)
/// The number of leading zero bits in the 32-bit value (32 for 0).
fun leadingZeros(value: Int): Int = rtIntLeadingZeros(value)
/// The number of trailing zero bits in the 32-bit value (32 for 0).
fun trailingZeros(value: Int): Int = rtIntTrailingZeros(value)
/// The number of 1 bits in the value.
fun popcount(value: Long): Int = rtLongPopcount(value)
/// The number of leading zero bits in the 64-bit value (64 for 0).
fun leadingZeros(value: Long): Int = rtLongLeadingZeros(value)
/// The number of trailing zero bits in the 64-bit value (64 for 0).
fun trailingZeros(value: Long): Int = rtLongTrailingZeros(value)

/// The bytes are not valid UTF-8.
error object InvalidUtf8

/// The text is not a number (empty, a lone sign, a stray character).
error object InvalidNumber

/// The text is a number, but outside the range of the type.
error object NumberOverflow

/// The errors of the decimal conversion functions.
error set ParseError = { InvalidNumber, NumberOverflow }

/// The String of the first `len` bytes, which must be valid UTF-8.
fun stringFromBytes(bytes: ReadOnlyArray<UByte>, len: Int): InvalidUtf8!String =
    rtStringFromBytes(bytes, len) ?: return InvalidUtf8

/// The decimal text of `n`; string templates call these overloads.
fun stringOf(n: Int): String = stringOf(n.toLong())
/// The decimal text of `b`.
fun stringOf(b: Byte): String = stringOf(b.toInt())
/// The decimal text of `b`.
fun stringOf(b: UByte): String = stringOf(b.toInt())
/// The decimal text of `n`.
fun stringOf(n: Short): String = stringOf(n.toInt())
/// The decimal text of `n`.
fun stringOf(n: UShort): String = stringOf(n.toInt())
/// The decimal text of `n`.
fun stringOf(n: UInt): String = stringOf(n.toLong())

/// The decimal text of `n`.
fun stringOf(n: ULong): String {
    // Above Long.MAX_VALUE: the last digit is split off first.
    if (n <= 9223372036854775807uL) return stringOf(n.toLong())
    return stringOf((n / 10u).toLong()) + stringOf((n % 10u).toLong())
}

/// The decimal text of `n`.
fun stringOf(n: Long): String {
    if (n == 0L) return "0"
    if (n == -9223372036854775808L) return "-9223372036854775808"
    val neg = n < 0L
    var v = if (neg) -n else n
    // Up to 18 digits: reverse them with constant divisions, then emit them in one allocation.
    if (v < 1000000000000000000L) {
        var rev = 0L
        var count = 0
        while (v > 0L) {
            rev = rev * 10L + v % 10L
            v /= 10L
            count++
        }
        return makeStringFromReversed(rev, count, neg)
    }
    val tmp = Array<UByte>(24)
    var count = 0
    while (v > 0L) {
        val d = (v % 10L).toInt()
        tmp[count] = (48 + d).toUByte()
        count++
        v /= 10L
    }
    return makeStringFromDigits(tmp, count, neg)
}

/// The 64-bit pattern of a double: the IR's i64 value for f64 constants
/// (`const.f64`, 64-bit constant-pool entries).
fun doubleToBits(d: Double): Long = rtDoubleToBits(d)

/// The Double with the 64-bit pattern `bits`.
fun bitsToDouble(bits: Long): Double = rtBitsToDouble(bits)

/// The decimal text of `d`.
fun stringOf(d: Double): String {
    val raw = rtDoubleToBytes(d)
    return makeString(raw, 0, raw.size)
}

/// `"true"` or `"false"`.
fun stringOf(b: Boolean): String = if (b) "true" else "false"

/// The UTF-8 text of the character `c`.
fun stringOf(c: Char): String = makeStringFromCodePoint(c.code)

// An absent value reads as "null", as string templates print it.

/// `"null"` for an absent value, else the decimal text of the value.
fun stringOf(x: Int?): String = if (x == null) "null" else stringOf(x)
/// `"null"` for an absent value, else the decimal text of the value.
fun stringOf(x: Long?): String = if (x == null) "null" else stringOf(x)
/// `"null"` for an absent value, else the decimal text of the value.
fun stringOf(x: Double?): String = if (x == null) "null" else stringOf(x)
/// `"null"` for an absent value, else `"true"` or `"false"`.
fun stringOf(x: Boolean?): String = if (x == null) "null" else stringOf(x)
/// `"null"` for an absent value, else the UTF-8 text of the character.
fun stringOf(x: Char?): String = if (x == null) "null" else stringOf(x)
/// `"null"` for an absent value, else the decimal text of the value.
fun stringOf(x: Byte?): String = if (x == null) "null" else stringOf(x)
/// `"null"` for an absent value, else the decimal text of the value.
fun stringOf(x: UByte?): String = if (x == null) "null" else stringOf(x)
/// `"null"` for an absent value, else the decimal text of the value.
fun stringOf(x: Short?): String = if (x == null) "null" else stringOf(x)
/// `"null"` for an absent value, else the decimal text of the value.
fun stringOf(x: UShort?): String = if (x == null) "null" else stringOf(x)
/// `"null"` for an absent value, else the decimal text of the value.
fun stringOf(x: UInt?): String = if (x == null) "null" else stringOf(x)
/// `"null"` for an absent value, else the decimal text of the value.
fun stringOf(x: ULong?): String = if (x == null) "null" else stringOf(x)

/// A decimal integer with an optional sign: the whole text must be a number
/// within the range of `Int`.
fun parseInt(s: String): ParseError!Int {
    val v = try parseLong(s)
    if (v < -2147483648L || v > 2147483647L) return NumberOverflow
    return v.toInt()
}

/// A decimal integer with an optional sign: the whole text must be a number
/// within the range of `Long`.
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

/// A decimal number with an optional sign, fraction and exponent (or inf / nan),
/// the whole text. A value too small for a Double is 0, not an error.
fun parseDouble(s: String): ParseError!Double {
    val raw = s.toByteArray()
    val d = rtParseDoubleStrict(raw, raw.size)
    val status = rtLastParseStatus()
    if (status == 1) return InvalidNumber
    if (status == 2) return NumberOverflow
    return d
}

/// A one-byte String holding `b`.
fun byteToString(b: UByte): String = makeStringFromByte(b)

/// Whether bytes[from, to) is valid UTF-8 (no overlongs, surrogates or code
/// points above U+10FFFF); the same rules as kit::is_valid_utf8.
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
            if (!isUtf8Cont(bytes, i + 1, to) || !isUtf8Cont(bytes, i + 2, to) ||
                !isUtf8Cont(bytes, i + 3, to)) return false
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
    k < to && bytes[k].toInt() and 0xC0 == 0x80

/// `a == b` where the values are generic: equality as `Any` has it.
fun <T> __sameValue(a: T, b: T): Boolean = a == b

// The primitives' methods. `this` is the value; the box that carries one as
// `Any` is generated from these.

/// The methods of a `Byte` value.
class Byte {
    /// The decimal text of the value.
    fun toString(): String = stringOf(this)
    /// The hash code of the value.
    fun hashCode(): ULong = hashOf(this)
    /// Whether `other` has the same value.
    fun equals(other: Byte): Boolean = this == other
}

/// The methods of a `UByte` value.
class UByte {
    /// The decimal text of the value.
    fun toString(): String = stringOf(this)
    /// The hash code of the value.
    fun hashCode(): ULong = hashOf(this)
    /// Whether `other` has the same value.
    fun equals(other: UByte): Boolean = this == other
}

/// The methods of a `Short` value.
class Short {
    /// The decimal text of the value.
    fun toString(): String = stringOf(this)
    /// The hash code of the value.
    fun hashCode(): ULong = hashOf(this)
    /// Whether `other` has the same value.
    fun equals(other: Short): Boolean = this == other
}

/// The methods of a `UShort` value.
class UShort {
    /// The decimal text of the value.
    fun toString(): String = stringOf(this)
    /// The hash code of the value.
    fun hashCode(): ULong = hashOf(this)
    /// Whether `other` has the same value.
    fun equals(other: UShort): Boolean = this == other
}

/// The methods of an `Int` value.
class Int {
    /// The decimal text of the value.
    fun toString(): String = stringOf(this)
    /// The hash code of the value.
    fun hashCode(): ULong = hashOf(this)
    /// Whether `other` has the same value.
    fun equals(other: Int): Boolean = this == other
    /// The number of 1 bits in the 32-bit value.
    fun popcount(): Int = kit.core.popcount(this)
    /// The number of leading zero bits in the 32-bit value (32 for 0).
    fun leadingZeros(): Int = kit.core.leadingZeros(this)
    /// The number of trailing zero bits in the 32-bit value (32 for 0).
    fun trailingZeros(): Int = kit.core.trailingZeros(this)
}

/// The methods of a `UInt` value.
class UInt {
    /// The decimal text of the value.
    fun toString(): String = stringOf(this)
    /// The hash code of the value.
    fun hashCode(): ULong = hashOf(this)
    /// Whether `other` has the same value.
    fun equals(other: UInt): Boolean = this == other
    /// The number of 1 bits in the 32-bit value.
    fun popcount(): Int = this.toInt().popcount()
    /// The number of leading zero bits in the 32-bit value (32 for 0).
    fun leadingZeros(): Int = this.toInt().leadingZeros()
    /// The number of trailing zero bits in the 32-bit value (32 for 0).
    fun trailingZeros(): Int = this.toInt().trailingZeros()
}

/// The methods of a `Long` value.
class Long {
    /// The decimal text of the value.
    fun toString(): String = stringOf(this)
    /// The hash code of the value.
    fun hashCode(): ULong = hashOf(this)
    /// Whether `other` has the same value.
    fun equals(other: Long): Boolean = this == other
    /// The number of 1 bits in the 64-bit value.
    fun popcount(): Int = kit.core.popcount(this)
    /// The number of leading zero bits in the 64-bit value (64 for 0).
    fun leadingZeros(): Int = kit.core.leadingZeros(this)
    /// The number of trailing zero bits in the 64-bit value (64 for 0).
    fun trailingZeros(): Int = kit.core.trailingZeros(this)
}

/// The methods of a `ULong` value.
class ULong {
    /// The decimal text of the value.
    fun toString(): String = stringOf(this)
    /// The hash code of the value.
    fun hashCode(): ULong = hashOf(this)
    /// Whether `other` has the same value.
    fun equals(other: ULong): Boolean = this == other
    /// The number of 1 bits in the 64-bit value.
    fun popcount(): Int = this.toLong().popcount()
    /// The number of leading zero bits in the 64-bit value (64 for 0).
    fun leadingZeros(): Int = this.toLong().leadingZeros()
    /// The number of trailing zero bits in the 64-bit value (64 for 0).
    fun trailingZeros(): Int = this.toLong().trailingZeros()
}

/// The methods of a `Char` value.
class Char {
    /// The UTF-8 text of the character.
    fun toString(): String = stringOf(this)
    /// The hash code of the code point.
    fun hashCode(): ULong = hashOf(this)
    /// Whether `other` is the same character.
    fun equals(other: Char): Boolean = this == other
}

/// The methods of a `Boolean` value.
class Boolean {
    /// `"true"` or `"false"`.
    fun toString(): String = stringOf(this)
    /// The hash code of the value.
    fun hashCode(): ULong = hashOf(this)
    /// Whether `other` has the same value.
    fun equals(other: Boolean): Boolean = this == other
}

/// The methods of a `Double` value.
class Double {
    /// The decimal text of the value.
    fun toString(): String = stringOf(this)
    /// The hash code of the value.
    fun hashCode(): ULong = hashOf(this)
    /// Whether `other` has the same value.
    fun equals(other: Double): Boolean = __sameValue(this, other)
}
