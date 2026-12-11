// ASCII classification of Chars, or of byte / code-point values (as Int, e.g.
// `s.byteAt(i).toInt() and 0xFF`).

fun isAsciiDigit(c: Int): Boolean = c >= 48 && c <= 57

fun isAsciiLetter(c: Int): Boolean = (c >= 97 && c <= 122) || (c >= 65 && c <= 90)

fun isAsciiLetterOrDigit(c: Int): Boolean = isAsciiLetter(c) || isAsciiDigit(c)

fun isAsciiHexDigit(c: Int): Boolean =
    isAsciiDigit(c) || (c >= 97 && c <= 102) || (c >= 65 && c <= 70)

// The value of a hex digit (0-9, a-f, A-F), or -1.
fun hexDigitValue(c: Int): Int {
    if (isAsciiDigit(c)) return c - 48
    if (c >= 97 && c <= 102) return c - 97 + 10
    if (c >= 65 && c <= 70) return c - 65 + 10
    return -1
}

fun isAsciiDigit(c: Char): Boolean = isAsciiDigit(c.code)
fun isAsciiLetter(c: Char): Boolean = isAsciiLetter(c.code)
fun isAsciiLetterOrDigit(c: Char): Boolean = isAsciiLetterOrDigit(c.code)
fun isAsciiHexDigit(c: Char): Boolean = isAsciiHexDigit(c.code)
fun hexDigitValue(c: Char): Int = hexDigitValue(c.code)
