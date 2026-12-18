package kit.core

import kit.collection.*

// Standard String: one heap object whose UTF-8 bytes are stored inline after the header
// (`private inline val`, see docs/design/inline-fields.md); there is no terminating NUL.
// `s.length` is the byte count (the compiler reads it straight from the object).
//
// The bytes are an `ImmutableArray<UByte>`, so a String never changes after it is built. Only the
// `internal constructor fun`s below build one: each is a single object literal whose bytes are copied or
// filled inline (no closure, one allocation). There is no `String(...)` constructor.

private fun isAsciiSpace(b: Int): Boolean = b == 32 || (b in 9..13)

/// An immutable UTF-8 string. `s.length` is its byte count (not its character
/// count), and bytes are indexed with `byteAt(index)`.
class String {
    private inline val data: ImmutableArray<UByte>

    // A String of `len` bytes of `src` from `from`.
    internal constructor fun copyOf(
        src: ReadOnlyArray<UByte>, from: Int, len: Int
    ): String = String { data = ImmutableArray<UByte>.copyOf(src, from, len) }

    internal constructor fun concat(a: String, b: String): String = String {
        data = ImmutableArray<UByte>.copyConcat(a.data, b.data)
    }

    // `a + b + c` in one allocation. The initializer runs for i = 0, 1, ... in order.
    internal constructor fun concat3(a: String, b: String, c: String): String = String {
        data = ImmutableArray<UByte>(a.data.size + b.data.size + c.data.size) { i ->
            if (i < a.data.size) a.data[i]
            else if (i < a.data.size + b.data.size) b.data[i - a.data.size]
            else c.data[i - a.data.size - b.data.size]
        }
    }

    // `a + b + c + d` in one allocation.
    internal constructor fun concat4(a: String, b: String, c: String, d: String): String = String {
        data = ImmutableArray<UByte>(a.data.size + b.data.size + c.data.size + d.data.size) { i ->
            if (i < a.data.size) a.data[i]
            else if (i < a.data.size + b.data.size) b.data[i - a.data.size]
            else if (i < a.data.size + b.data.size + c.data.size) c.data[i - a.data.size - b.data.size]
            else d.data[i - a.data.size - b.data.size - c.data.size]
        }
    }

    // The bytes of `s` from `start` to `end` (the caller checks the bounds and the UTF-8 boundaries).
    internal constructor fun slice(s: String, start: Int, end: Int): String = String {
        data = ImmutableArray<UByte>.copyOf(s.data, start, end - start)
    }

    internal constructor fun ofByte(b: UByte): String = String {
        data = ImmutableArray<UByte>(1) { i -> b }
    }

    // The UTF-8 encoding of code point `cp` (valid, below 0x110000): one allocation.
    internal constructor fun ofCodePoint(cp: Int): String =
        if (cp < 0x80) {
            String { data = ImmutableArray<UByte>(1) { i -> cp.toUByte() } }
        } else if (cp < 0x800) {
            String {
                data = ImmutableArray<UByte>(2) { i ->
                    if (i == 0) (0xC0 or (cp shr 6)).toUByte() else (0x80 or (cp and 0x3F)).toUByte()
                }
            }
        } else if (cp < 0x10000) {
            String {
                data = ImmutableArray<UByte>(3) { i ->
                    if (i == 0) (0xE0 or (cp shr 12)).toUByte()
                    else if (i == 1) (0x80 or (cp shr 6 and 0x3F)).toUByte()
                    else (0x80 or (cp and 0x3F)).toUByte()
                }
            }
        } else {
            String {
                data = ImmutableArray<UByte>(4) { i ->
                    if (i == 0) (0xF0 or (cp shr 18)).toUByte()
                    else if (i == 1) (0x80 or (cp shr 12 and 0x3F)).toUByte()
                    else if (i == 2) (0x80 or (cp shr 6 and 0x3F)).toUByte()
                    else (0x80 or (cp and 0x3F)).toUByte()
                }
            }
        }

    // The decimal text of a number whose `count` digits (at most 18) are those of `rev` read least significant
    // first (so `rev` is the digits reversed; trailing zeros of the number are leading zeros of `rev`), after a
    // '-' if `neg`: one allocation. The lambda runs for i = 0, 1, ... in order.
    internal constructor fun ofReversed(rev: Long, count: Int, neg: Boolean): String {
        var rest = rev
        return if (neg) {
            String {
                data = ImmutableArray<UByte>(count + 1) { i ->
                    if (i == 0) {
                        45.toUByte()
                    } else {
                        val d = (rest % 10L).toInt()
                        rest /= 10L
                        (48 + d).toUByte()
                    }
                }
            }
        } else {
            String {
                data = ImmutableArray<UByte>(count) { i ->
                    val d = (rest % 10L).toInt()
                    rest /= 10L
                    (48 + d).toUByte()
                }
            }
        }
    }

    // Copies the bytes into `dst` starting at `at` (the caller made room).
    internal fun copyInto(dst: Array<UByte>, at: Int) {
        for (i in 0 until data.size) dst[at + i] = data[i]
    }

    // The byte at `index`, which the caller knows is in range.
    internal fun rawByte(index: Int): UByte = data[index]

    // The decimal text of a number: `count` digits stored least significant first in `digits`, after a '-' if `neg`.
    internal constructor fun ofDigits(
        digits: ReadOnlyArray<UByte>, count: Int, neg: Boolean
    ): String = if (neg) {
        String {
            data = ImmutableArray<UByte>(count + 1) { i ->
                if (i == 0) 45.toUByte() else digits[count - i]
            }
        }
    } else {
        String { data = ImmutableArray<UByte>(count) { i -> digits[count - 1 - i] } }
    }

    /// Whether the string has no bytes.
    fun isEmpty(): Boolean = data.size == 0

    /// Whether the string contains at least one byte.
    fun isNotEmpty(): Boolean = data.size != 0

    /// The byte at `index`. Fails with IndexOutOfBoundsException when out of range.
    fun byteAt(index: Int): UByte {
        if (index !in 0..<data.size) indexOutOfBounds(index, data.size)
        return data[index]
    }

    /// A new mutable array of the UTF-8 bytes.
    fun toByteArray(): Array<UByte> {
        val out = Array<UByte>(data.size)
        for (i in 0 until data.size) out[i] = data[i]
        return out
    }

    /// This string.
    override fun toString(): String = this

    /// Whether `other` has the same UTF-8 bytes.
    operator fun equals(other: String): Boolean = contentEquals(other)

    /// Whether `other` has the same UTF-8 bytes. Same as `==`.
    fun contentEquals(other: String): Boolean {
        if (this === other) return true
        if (data.size != other.data.size) return false
        for (i in 0 until data.size) {
            if (data[i] != other.data[i]) return false
        }
        return true
    }

    /// Lexicographic comparison by UTF-8 bytes: negative, zero or positive.
    operator fun compareTo(other: String): Int {
        val n = if (data.size < other.data.size) data.size else other.data.size
        for (i in 0 until n) {
            val a = data[i].toInt()
            val b = other.data[i].toInt()
            if (a != b) return a - b
        }
        return data.size - other.data.size
    }

    /// The FNV-1a hash of the UTF-8 bytes.
    override fun hashCode(): ULong {
        var h = 14695981039346656037uL
        for (i in 0 until data.size) {
            h = (h xor data[i].toULong()) * 1099511628211uL
        }
        return h
    }

    /// Concatenates this string and `other` into a new string.
    operator fun plus(other: String): String {
        return String.concat(this, other)
    }

    /// The bytes `[start, end)`. Both indices must be UTF-8 character boundaries;
    /// otherwise fails with IllegalArgumentException or IndexOutOfBoundsException.
    fun substring(start: Int, end: Int): String {
        val length = data.size
        if (start < 0 || end !in start..length) {
            outOfBounds(
                "range [" + stringOf(start) + ", " + stringOf(end) + ") out of bounds for length " +
                    stringOf(length)
            )
        }
        if (start < length && data[start].toInt() and 0xC0 == 0x80 ||
            end < length && data[end].toInt() and 0xC0 == 0x80) {
            throw IllegalArgumentException("substring index is not on a UTF-8 character boundary")
        }
        return String.slice(this, start, end)
    }

    /// The bytes from `start` to the end of the string.
    fun substring(start: Int): String = substring(start, data.size)

    // Whether `other` occurs in this string at byte offset `off`.
    private fun regionMatches(off: Int, other: String): Boolean {
        if (off < 0 || off + other.data.size > data.size) return false
        for (i in 0 until other.data.size) {
            if (data[off + i] != other.data[i]) return false
        }
        return true
    }

    /// Whether the string begins with `prefix`.
    fun startsWith(prefix: String): Boolean = regionMatches(0, prefix)

    /// Whether the string ends with `suffix`.
    fun endsWith(suffix: String): Boolean = regionMatches(data.size - suffix.data.size, suffix)

    /// Removes one matching prefix. Returns this string if the prefix is empty or absent.
    fun removePrefix(prefix: String): String =
        if (prefix.isNotEmpty() && startsWith(prefix)) substring(prefix.length) else this

    /// Removes one matching suffix. Returns this string if the suffix is empty or absent.
    fun removeSuffix(suffix: String): String =
        if (suffix.isNotEmpty() && endsWith(suffix)) substring(0, data.size - suffix.length) else this

    /// The byte offset of the first `target` byte at or after `fromIndex`, or -1.
    fun indexOf(target: UByte, fromIndex: Int): Int {
        val start = if (fromIndex < 0) 0 else fromIndex
        for (i in start until data.size) {
            if (data[i] == target) return i
        }
        return -1
    }

    /// The byte offset of `ch`, or -1 when it does not occur.
    fun indexOf(ch: Char): Int {
        val code = ch.code
        if (code < 0x80) return indexOf(code.toUByte(), 0)
        return indexOf(stringOf(ch), 0)
    }

    /// The byte offset of the first occurrence of `sub`, or -1.
    fun indexOf(sub: String): Int = indexOf(sub, 0)

    /// The byte offset of the first occurrence of `sub` at or after `fromIndex`, or -1.
    fun indexOf(sub: String, fromIndex: Int): Int {
        val start = if (fromIndex < 0) 0 else fromIndex
        val m = sub.data.size
        if (m == 0) return if (start <= data.size) start else -1
        // Scan for the first byte, then compare the rest.
        val first = sub.data[0]
        val last = data.size - m
        var i = start
        while (i <= last) {
            if (data[i] == first) {
                var j = 1
                while (j < m && data[i + j] == sub.data[j]) j++
                if (j == m) return i
            }
            i++
        }
        return -1
    }

    /// Whether `sub` occurs in this string.
    operator fun contains(sub: String): Boolean = indexOf(sub) >= 0

    /// This string without leading and trailing ASCII whitespace (space, tab,
    /// CR, LF, VT, FF).
    fun trim(): String {
        var start = 0
        var end = data.size
        while (start < end && isAsciiSpace(data[start].toInt())) start++
        while (end > start && isAsciiSpace(data[end - 1].toInt())) end--
        if (start == 0 && end == data.size) return this
        return String.slice(this, start, end)  // ASCII whitespace edges are character boundaries
    }

    /// Splits the string at every occurrence of `separator`. Empty fields are kept.
    fun split(separator: Char): List<String> {
        val code = separator.code
        if (code >= 0x80) return split(stringOf(separator))
        val out = ArrayList<String>()
        var start = 0
        var i = 0
        while (i < data.size) {
            if (data[i].toInt() == code) {
                out.add(String.slice(this, start, i))
                i++
                start = i
            } else {
                i++
            }
        }
        out.add(String.slice(this, start, data.size))
        return out
    }

    /// Splits the string at every occurrence of `separator`. Empty fields are
    /// kept. Fails with IllegalArgumentException when `separator` is empty.
    fun split(separator: String): List<String> {
        require(separator.isNotEmpty(), "empty separator")
        val out = ArrayList<String>()
        var start = 0
        var i = 0
        val step = separator.length
        while (i + step <= data.size) {
            if (regionMatches(i, separator)) {
                out.add(String.slice(this, start, i))
                i += step
                start = i
            } else {
                i++
            }
        }
        out.add(String.slice(this, start, data.size))
        return out
    }

    /// Splits the string into fields separated by runs of ASCII whitespace.
    /// Leading and trailing whitespace is ignored; whitespace-only text has no fields.
    fun splitWhitespace(): List<String> {
        val out = ArrayList<String>()
        var i = 0
        while (i < data.size) {
            while (i < data.size && isAsciiSpace(data[i].toInt())) i++
            if (i >= data.size) break
            val start = i
            while (i < data.size && !isAsciiSpace(data[i].toInt())) i++
            out.add(String.slice(this, start, i))
        }
        return out
    }

    /// Splits the string into lines, treating CRLF, LF and CR as terminators.
    ///
    /// Terminators are not included. A final terminator does not add an empty
    /// trailing line; an empty string has no lines.
    fun lines(): List<String> {
        val out = ArrayList<String>()
        var start = 0
        var i = 0
        while (i < data.size) {
            val b = data[i].toInt()
            if (b == 10 || b == 13) {
                out.add(String.slice(this, start, i))
                if (b == 13 && i + 1 < data.size && data[i + 1].toInt() == 10) i++
                i++
                start = i
            } else {
                i++
            }
        }
        if (start < data.size) out.add(String.slice(this, start, data.size))
        return out
    }
}

// A String of `len` bytes of `src` from `from`, which must be valid UTF-8 (one allocation).
internal fun makeString(src: ReadOnlyArray<UByte>, from: Int, len: Int): String =
    String.copyOf(src, from, len)

internal fun makeStringFromByte(b: UByte): String = String.ofByte(b)

internal fun makeStringFromCodePoint(cp: Int): String = String.ofCodePoint(cp)

// The decimal text of a number of at most 18 digits given as `rev`, its digits reversed (see `String.ofReversed`).
internal fun makeStringFromReversed(rev: Long, count: Int, neg: Boolean): String =
    String.ofReversed(rev, count, neg)

// Appends the bytes of `s` to `dst` at `at` (the caller made room).
internal fun copyStringInto(s: String, dst: Array<UByte>, at: Int) = s.copyInto(dst, at)

// The decimal text of a number: `count` digits stored least significant first in `digits`, after a '-' if `neg`.
internal fun makeStringFromDigits(digits: ReadOnlyArray<UByte>, count: Int, neg: Boolean): String =
    String.ofDigits(digits, count, neg)

/// `a + b + c` in one allocation (used by the compiler for string templates).
fun concatStrings(a: String, b: String, c: String): String = String.concat3(a, b, c)

/// `a + b + c + d` in one allocation (used by the compiler for string templates).
fun concatStrings(a: String, b: String, c: String, d: String): String = String.concat4(a, b, c, d)

/// `==` on Strings (used by the compiler).
fun stringEquals(a: String?, b: String?): Boolean =
    if (a == null) b == null else b != null && a.contentEquals(b)
