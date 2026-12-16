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

    private fun ensure(extra: Int) {
        if (extra <= buf.size - length) return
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
        for (i in 0 until n) buf[length + i] = s.byteAt(i)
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
    fun append(n: Int): StringBuilder = append(stringOf(n))
    /// Appends the decimal text of `n` and returns this builder.
    fun append(n: Long): StringBuilder = append(stringOf(n))
    /// Appends the decimal text of `n` and returns this builder.
    fun append(n: UInt): StringBuilder = append(stringOf(n))
    /// Appends the decimal text of `n` and returns this builder.
    fun append(n: ULong): StringBuilder = append(stringOf(n))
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
