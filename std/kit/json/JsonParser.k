package kit.json

import kit.collection.*
import kit.core.*
import kit.text.*

/// Parses one JSON text. Whitespace (space, tab, CR, LF) may surround the value;
/// anything else after it is an error. Arrays and objects nest at most 256 deep.
fun parseJson(text: String): JsonParseError!JsonValue = try JsonParser(text).parseDocument()

// The parser works on the bytes of its text. `pos` is the next unread byte.
internal class JsonParser(private val text: String) {
    private val n: Int = text.length
    private var pos: Int = 0

    fun parseDocument(): JsonParseError!JsonValue {
        skipWhitespace()
        val v = try parseValue(0)
        skipWhitespace()
        if (pos != n) return failAt(pos, "unexpected text after the JSON value")
        return v
    }

    // For `JsonNumber.fromString`: the whole text must be one number, with no whitespace around it.
    fun parseStandaloneNumber(): JsonParseError!JsonNumber {
        val c = peekAt(0)
        if (c != 45 && !(c in 48..57))
            return failAt(0, "a JSON number must start with '-' or a digit")
        val v = try parseNumberValue()
        if (pos != n) return failAt(pos, "unexpected text after the JSON number")
        return v
    }

    // The byte at `i`, or -1 past the end.
    private fun peekAt(i: Int): Int = if (i >= 0 && i < n) text.rawByte(i).toInt() else -1

    private fun isDigitAt(i: Int): Boolean {
        val c = peekAt(i)
        return c in 48..57
    }

    private fun skipWhitespace() {
        while (pos < n) {
            val c = peekAt(pos)
            if (c != 32 && c != 9 && c != 10 && c != 13) return
            pos++
        }
    }

    // An error at byte `at`, with its line and column worked out from the text.
    private fun failAt(at: Int, message: String): JsonParseError {
        var line = 1
        var col = 1
        for (i in 0 until at) {
            if (peekAt(i) == 10) {
                line++
                col = 1
            } else {
                col++
            }
        }
        return JsonParseError(at, line, col, message)
    }

    // `depth` is the number of arrays and objects around this value.
    private fun parseValue(depth: Int): JsonParseError!JsonValue {
        val c = peekAt(pos)
        if (c == 123) return try parseObject(depth)
        if (c == 91) return try parseArray(depth)
        if (c == 34) {
            val s = try parseString()
            return JsonString(s)
        }
        if (c == 45 || c in 48..57) return try parseNumber()
        if (c == 116) {
            if (!matchWord("true")) return failAt(pos, "invalid literal")
            return JsonBool(true)
        }
        if (c == 102) {
            if (!matchWord("false")) return failAt(pos, "invalid literal")
            return JsonBool(false)
        }
        if (c == 110) {
            if (!matchWord("null")) return failAt(pos, "invalid literal")
            return JsonNull()
        }
        if (c == -1) return failAt(pos, "unexpected end of input")
        return failAt(pos, "unexpected character where a JSON value was expected")
    }

    private fun matchWord(word: String): Boolean {
        val len = word.length
        if (pos + len > n) return false
        for (i in 0 until len) {
            if (peekAt(pos + i) != word.byteAt(i).toInt()) return false
        }
        pos += len
        return true
    }

    // `pos` is at the opening quote.
    private fun parseString(): JsonParseError!String {
        pos++
        // Fast path: no escapes, so the string is a slice of the text (the quotes are ASCII, so both
        // ends are character boundaries of the valid UTF-8 text).
        val start = pos
        var scan = pos
        while (scan < n) {
            val b = text.rawByte(scan).toInt()
            if (b == 34 || b == 92 || b < 32) break
            scan++
        }
        if (scan < n && text.rawByte(scan).toInt() == 34) {
            pos = scan + 1
            return String.slice(text, start, scan)
        }
        val sb = StringBuilder()
        while (true) {
            val c = peekAt(pos)
            if (c == -1) return failAt(pos, "unterminated string")
            if (c == 34) {
                pos++
                return sb.toString()
            }
            if (c < 32) return failAt(pos, "control character in string must be escaped")
            if (c == 92) {
                val cp = try parseEscape()
                sb.append(cp.toChar())
            } else {
                sb.appendByte(text.byteAt(pos))
                pos++
            }
        }
    }

    // `pos` is at a backslash. Returns the code point the escape stands for.
    private fun parseEscape(): JsonParseError!Int {
        val e = peekAt(pos + 1)
        if (e == -1) return failAt(pos, "unterminated string")
        if (e == 117) return try parseUnicodeEscape()
        pos += 2
        if (e == 34) return 34
        if (e == 92) return 92
        if (e == 47) return 47
        if (e == 98) return 8
        if (e == 102) return 12
        if (e == 110) return 10
        if (e == 114) return 13
        if (e == 116) return 9
        return failAt(pos - 2, "invalid escape sequence")
    }

    // `pos` is at the backslash of `\uXXXX`. A high surrogate must be followed by
    // an escaped low surrogate; the pair is one code point.
    private fun parseUnicodeEscape(): JsonParseError!Int {
        val start = pos
        val first = try readHex4(pos + 2)
        pos += 6
        if (first >= 0xDC00 && first <= 0xDFFF) return failAt(start, "unpaired low surrogate")
        if (first < 0xD800 || first > 0xDBFF) return first
        if (peekAt(pos) != 92 || peekAt(pos + 1) != 117)
            return failAt(start, "unpaired high surrogate")
        val second = try readHex4(pos + 2)
        if (second < 0xDC00 || second > 0xDFFF) return failAt(start, "unpaired high surrogate")
        pos += 6
        return 0x10000 + (first - 0xD800 shl 10) + (second - 0xDC00)
    }

    // The value of the four hex digits starting at byte `at`.
    private fun readHex4(at: Int): JsonParseError!Int {
        var v = 0
        for (i in 0..<4) {
            val d = hexDigitValue(peekAt(at + i))
            if (d < 0)
                return failAt(
                    if (at + i < n) at + i else n, "invalid \\u escape: four hex digits expected"
                )
            v = v * 16 + d
        }
        return v
    }

    // `pos` is at the first byte of a number. Enforces the RFC 8259 grammar, so
    // leading zeros, a bare sign, and a trailing '.' or 'e' are errors.
    private fun parseNumber(): JsonParseError!JsonValue {
        val v = try parseNumberValue()
        return v
    }

    // The same scan as `parseNumber`, returning the number itself.
    private fun parseNumberValue(): JsonParseError!JsonNumber {
        val start = pos
        var isInteger = true
        if (peekAt(pos) == 45) pos++
        if (peekAt(pos) == 48) {
            pos++
            if (isDigitAt(pos)) return failAt(pos, "leading zeros are not allowed in a number")
        } else if (isDigitAt(pos)) {
            while (isDigitAt(pos)) pos++
        } else {
            return failAt(pos, "digit expected in number")
        }
        if (peekAt(pos) == 46) {
            isInteger = false
            pos++
            if (!isDigitAt(pos)) return failAt(pos, "digit expected after decimal point")
            while (isDigitAt(pos)) pos++
        }
        if (peekAt(pos) == 101 || peekAt(pos) == 69) {
            isInteger = false
            pos++
            if (peekAt(pos) == 43 || peekAt(pos) == 45) pos++
            if (!isDigitAt(pos)) return failAt(pos, "digit expected in exponent")
            while (isDigitAt(pos)) pos++
        }
        val raw = text.substring(start, pos)
        val d = try parseDouble(raw) catch {
            else -> return failAt(start, "number is out of range")
        }
        // An integer too large for Long keeps only its Double value.
        var intValue: Long? = null
        if (isInteger) intValue = try? parseLong(raw)
        return JsonNumber.of(raw, d, intValue)
    }

    // `pos` is at '['.
    private fun parseArray(depth: Int): JsonParseError!JsonValue {
        val level = depth + 1
        if (level > 256) return failAt(pos, "JSON nesting is deeper than 256 levels")
        pos++
        val items = ArrayList<JsonValue>()
        skipWhitespace()
        if (peekAt(pos) == 93) {
            pos++
            return JsonArray.of(items)
        }
        while (true) {
            skipWhitespace()
            val item = try parseValue(level)
            items.add(item)
            skipWhitespace()
            val c = peekAt(pos)
            if (c == 44) {
                pos++
            } else if (c == 93) {
                pos++
                return JsonArray.of(items)
            } else {
                return failAt(pos, "expected ',' or ']' after an array element")
            }
        }
    }

    // `pos` is at '{'.
    private fun parseObject(depth: Int): JsonParseError!JsonValue {
        val level = depth + 1
        if (level > 256) return failAt(pos, "JSON nesting is deeper than 256 levels")
        pos++
        val obj = jsonObject()
        skipWhitespace()
        if (peekAt(pos) == 125) {
            pos++
            return obj
        }
        while (true) {
            skipWhitespace()
            if (peekAt(pos) != 34) return failAt(pos, "expected a string key in an object")
            val key = try parseString()
            skipWhitespace()
            if (peekAt(pos) != 58) return failAt(pos, "expected ':' after an object key")
            pos++
            skipWhitespace()
            val value = try parseValue(level)
            obj.put(key, value)
            skipWhitespace()
            val c = peekAt(pos)
            if (c == 44) {
                pos++
            } else if (c == 125) {
                pos++
                return obj
            } else {
                return failAt(pos, "expected ',' or '}' after an object member")
            }
        }
    }
}
