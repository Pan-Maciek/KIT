package driver

// The subset of TOML that kit.toml uses: `[table]` headers, `key = value`
// with string, integer, boolean, string-array and inline-table values, and
// `#` comments.
//
// The kit port of the TOML parser in src/project.cpp.

sealed class TomlValue

class TomlString(val text: String) : TomlValue()
class TomlInteger(val text: String) : TomlValue()
class TomlBoolean(val value: Boolean) : TomlValue()
class TomlArray(val items: ArrayList<String>) : TomlValue()
class TomlInlineTable(val fields: SortedMap<String>) : TomlValue()

// String keys iterated in byte order, so that what is built from a manifest
// does not depend on hashing.
class SortedMap<V> {
    private val map = HashMap<String, V>()
    val keys = ArrayList<String>()

    fun isEmpty(): Boolean = keys.isEmpty()
    fun size(): Int = keys.size()
    fun containsKey(key: String): Boolean = map.containsKey(key)
    fun get(key: String): V? = map.get(key)

    fun set(key: String, value: V) {
        if (!map.containsKey(key)) {
            var i = keys.size()
            while (i > 0 && keys[i - 1].compareTo(key) > 0) i--
            keys.addAt(i, key)
        }
        map[key] = value
    }
}

// table name ("" for keys before any header) -> key -> value.
type TomlDocument = SortedMap<SortedMap<TomlValue>>

private fun isSpace(c: Int): Boolean = c == 32 || (c >= 9 && c <= 13)

private fun trim(s: String): String {
    var start = 0
    var end = s.length
    while (start < end && isSpace(s.byteAt(start).toInt())) start++
    while (end > start && isSpace(s.byteAt(end - 1).toInt())) end--
    return s.substring(start, end)
}

private fun isBareKeyByte(c: Int): Boolean = isAsciiLetterOrDigit(c) || c == '_'.code || c == '-'.code

// Parsing stops at the first error: the helpers return null (or false) and
// leave the message in `error`.
private class TomlParser(val src: String, val filename: String) {
    var pos = 0
    var line = 1
    var error = ""

    fun fail(message: String): Boolean {
        error = "$filename:$line: error: $message"
        return false
    }

    // The byte at `pos`, or -1 at the end of input.
    fun peek(): Int = if (pos < src.length) src.byteAt(pos).toInt() and 0xFF else -1

    fun eat(c: Char): Boolean {
        if (peek() != c.code) return false
        pos++
        return true
    }

    fun skipSpace() {
        while (peek() == ' '.code || peek() == '\t'.code || peek() == '\r'.code) pos++
    }

    fun atLineEnd(): Boolean = peek() == -1 || peek() == '\n'.code || peek() == '#'.code

    // Skips the rest of the line (a comment); false at the end of input.
    fun nextLine(): Boolean {
        while (peek() != -1 && peek() != '\n'.code) pos++
        if (peek() == -1) return false
        pos++
        line++
        return true
    }

    fun parse(): TomlDocument? {
        val doc = SortedMap<SortedMap<TomlValue>>()
        var table = SortedMap<TomlValue>()
        doc[""] = table
        var tableName = ""
        while (pos < src.length) {
            skipSpace()
            if (atLineEnd()) {
                if (!nextLine()) break
                continue
            }
            if (eat('[')) {
                skipSpace()
                val start = pos
                while (peek() != -1 && peek() != ']'.code && peek() != '\n'.code) pos++
                if (peek() != ']'.code) {
                    fail("expected ']' to close the table header")
                    return null
                }
                tableName = trim(src.substring(start, pos))
                if (tableName.isEmpty()) {
                    fail("empty table name")
                    return null
                }
                pos++
                val old = doc.get(tableName)
                if (old != null && !old.isEmpty()) {
                    fail("table '[$tableName]' is defined twice")
                    return null
                }
                table = SortedMap<TomlValue>()
                doc[tableName] = table
            } else {
                val key = parseKey() ?: return null
                if (!expectEquals(key)) return null
                val value = parseValue() ?: return null
                if (table.containsKey(key)) {
                    fail("key '$key' is defined twice")
                    return null
                }
                table[key] = value
            }
            skipSpace()
            if (!atLineEnd()) {
                fail("unexpected text after the value")
                return null
            }
            if (!nextLine()) break
        }
        return doc
    }

    // `=` and the space around it, after a key.
    fun expectEquals(key: String): Boolean {
        skipSpace()
        if (!eat('=')) return fail("expected '=' after key '$key'")
        skipSpace()
        return true
    }

    fun parseKey(): String? {
        if (peek() == '"'.code) return parseString()
        val start = pos
        while (isBareKeyByte(peek())) pos++
        if (pos == start) {
            fail("expected a key")
            return null
        }
        return src.substring(start, pos)
    }

    fun parseString(): String? {
        pos++  // opening quote
        val out = StringBuilder()
        while (peek() != -1 && peek() != '"'.code) {
            val c = peek()
            pos++
            if (c == '\n'.code) {
                fail("unterminated string")
                return null
            }
            if (c != '\\'.code) {
                out.appendByte(c.toByte())
                continue
            }
            if (peek() == -1) break
            val e = peek()
            pos++
            if (e == 'n'.code) {
                out.append('\n')
            } else if (e == 't'.code) {
                out.append('\t')
            } else if (e == '"'.code || e == '\\'.code) {
                out.appendByte(e.toByte())
            } else {
                fail("unsupported escape '\\${byteToString(e.toByte())}' in a string")
                return null
            }
        }
        if (peek() == -1) {
            fail("unterminated string")
            return null
        }
        pos++  // closing quote
        return out.toString()
    }

    fun parseValue(): TomlValue? {
        if (peek() == -1) {
            fail("expected a value")
            return null
        }
        if (peek() == '"'.code) {
            val s = parseString() ?: return null
            return TomlString(s)
        }
        if (eat('[')) return parseArray()
        if (eat('{')) return parseInlineTable()
        return parseWord()
    }

    // After the '['.
    fun parseArray(): TomlValue? {
        val items = ArrayList<String>()
        while (true) {
            skipSpace()
            if (eat(']')) return TomlArray(items)
            if (peek() != '"'.code) {
                fail("arrays may only contain strings (on one line)")
                return null
            }
            val s = parseString() ?: return null
            items.add(s)
            skipSpace()
            if (!eat(',') && peek() != ']'.code) {
                fail("expected ',' or ']' in an array")
                return null
            }
        }
    }

    // After the '{'.
    fun parseInlineTable(): TomlValue? {
        val fields = SortedMap<String>()
        while (true) {
            skipSpace()
            if (eat('}')) return TomlInlineTable(fields)
            val key = parseKey() ?: return null
            if (!expectEquals(key)) return null
            if (peek() != '"'.code) {
                fail("inline tables may only contain strings")
                return null
            }
            val s = parseString() ?: return null
            if (fields.containsKey(key)) {
                fail("key '$key' is defined twice")
                return null
            }
            fields[key] = s
            skipSpace()
            if (!eat(',') && peek() != '}'.code) {
                fail("expected ',' or '}' in an inline table")
                return null
            }
        }
    }

    // A boolean or an integer.
    fun parseWord(): TomlValue? {
        val start = pos
        while (peek() != -1 && !isSpace(peek()) && peek() != '#'.code) pos++
        val word = src.substring(start, pos)
        if (word == "true") return TomlBoolean(true)
        if (word == "false") return TomlBoolean(false)
        var digits = !word.isEmpty()
        for (i in 0 until word.length) {
            val d = word.byteAt(i).toInt()
            val sign = i == 0 && (d == '-'.code || d == '+'.code) && word.length > 1
            if (!isAsciiDigit(d) && !sign) digits = false
        }
        if (digits) return TomlInteger(word)
        fail("unsupported value '$word'")
        return null
    }
}

fun parseToml(src: String, filename: String): Outcome<TomlDocument> {
    val parser = TomlParser(src, filename)
    val doc = parser.parse()
    return if (doc != null) Ok<TomlDocument>(doc) else Fail<TomlDocument>(parser.error)
}
