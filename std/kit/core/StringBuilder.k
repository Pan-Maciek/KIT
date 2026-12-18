package kit.core

import kit.collection.*

// Growable byte buffer for building Strings.

/// A growable UTF-8 byte buffer for building strings.
class StringBuilder {
    private var buf: Array<UByte>
    /// The number of bytes written.
    var length: Int = 0

    /// Creates an empty buffer.
    constructor fun new(): StringBuilder = StringBuilder { buf = Array<UByte>(16) }

    /// Reserves room for `capacity` bytes without changing the initial length of zero.
    constructor fun withCapacity(capacity: Int): StringBuilder {
        require(capacity >= 0, "negative buffer capacity")
        return StringBuilder { buf = Array<UByte>(capacity) }
    }

    // Small enough to inline: the growth stays out of line.
    private fun ensure(extra: Int) {
        if (extra > buf.size - length) grow(extra)
    }

    private fun grow(extra: Int) {
        val cap = grownCapacity(buf.size, length, extra)
        val next = Array<UByte>(cap)
        for (i in 0 until length) next[i] = buf[i]
        buf = next
    }

    /// Removes all written bytes.
    fun clear() {
        length = 0
    }

    /// Appends one raw byte and returns this builder.
    fun appendByte(b: UByte): StringBuilder {
        ensure(1)
        buf[length] = b
        length++
        return this
    }

    /// Appends the UTF-8 encoding of `c` and returns this builder.
    fun append(c: Char): StringBuilder {
        val cp = c.code
        if (cp < 0x80) return appendByte(cp.toUByte())
        return appendMultiByte(cp)
    }

    private fun appendMultiByte(cp: Int): StringBuilder {
        if (cp < 0x800) {
            ensure(2)
            buf[length] = (0xC0 or (cp shr 6)).toUByte()
            buf[length + 1] = (0x80 or (cp and 0x3F)).toUByte()
            length += 2
        } else if (cp < 0x10000) {
            ensure(3)
            buf[length] = (0xE0 or (cp shr 12)).toUByte()
            buf[length + 1] = (0x80 or (cp shr 6 and 0x3F)).toUByte()
            buf[length + 2] = (0x80 or (cp and 0x3F)).toUByte()
            length += 3
        } else {
            ensure(4)
            buf[length] = (0xF0 or (cp shr 18)).toUByte()
            buf[length + 1] = (0x80 or (cp shr 12 and 0x3F)).toUByte()
            buf[length + 2] = (0x80 or (cp shr 6 and 0x3F)).toUByte()
            buf[length + 3] = (0x80 or (cp and 0x3F)).toUByte()
            length += 4
        }
        return this
    }

    /// Appends the bytes of `s` and returns this builder.
    fun append(s: String): StringBuilder {
        val n = s.length
        if (n == 0) return this
        ensure(n)
        copyStringInto(s, buf, length)
        length += n
        return this
    }

    /// Appends `s` followed by a newline and returns this builder.
    fun appendLine(s: String): StringBuilder = append(s).appendByte(10.toUByte())

    /// Appends `parts` separated by `separator` and returns this builder.
    fun appendJoined(parts: List<String>, separator: String): StringBuilder {
        for (i in 0 until parts.size()) {
            if (i > 0) append(separator)
            append(parts[i])
        }
        return this
    }

    /// Appends the decimal text of `n` and returns this builder.
    fun append(n: Int): StringBuilder = append(n.toLong())
    /// Appends the decimal text of `n` and returns this builder (no temporary String).
    fun append(n: Long): StringBuilder {
        if (n >= 0L && n < 10L) return appendByte((48 + n.toInt()).toUByte())
        return appendDigits(n)
    }

    private fun appendDigits(n: Long): StringBuilder {
        if (n == -9223372036854775808L) return append("-9223372036854775808")
        val neg = n < 0L
        var v = if (neg) -n else n
        var digits = 1
        var t = v / 10L
        while (t > 0L) {
            digits++
            t /= 10L
        }
        val total = if (neg) digits + 1 else digits
        ensure(total)
        var p = length + total
        while (p > length + (total - digits)) {
            p--
            buf[p] = (48 + (v % 10L).toInt()).toUByte()
            v /= 10L
        }
        if (neg) buf[length] = 45.toUByte()
        length += total
        return this
    }
    /// Appends the decimal text of `n` and returns this builder.
    fun append(n: UInt): StringBuilder = append(n.toLong())
    /// Appends the decimal text of `n` and returns this builder.
    fun append(n: ULong): StringBuilder =
        if (n <= 9223372036854775807uL) append(n.toLong()) else append(stringOf(n))
    /// Appends the decimal text of `d` and returns this builder.
    fun append(d: Double): StringBuilder = append(stringOf(d))
    /// Appends `"true"` or `"false"` and returns this builder.
    fun append(b: Boolean): StringBuilder = append(stringOf(b))

    /// A new String of the written bytes.
    override fun toString(): String {
        return makeString(buf, 0, length)
    }
}

/// The strings of `parts` joined with `separator`.
fun joinToString(parts: List<String>, separator: String): String =
    StringBuilder().appendJoined(parts, separator).toString()
