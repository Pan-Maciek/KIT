package driver

import kit.collection.*
import kit.core.*
import kit.text.*

// The subset of TOML that kit.toml uses: `[table]` headers, `key = value`
// with string, integer, boolean, string-array and inline-table values, and
// `#` comments.

sealed trait TomlValue

class TomlString(val text: String) : TomlValue
class TomlInteger(val text: String) : TomlValue
class TomlBoolean(val value: Boolean) : TomlValue
class TomlArray(val items: ArrayList<String>) : TomlValue
class TomlInlineTable(val fields: SortedMap<String>) : TomlValue

// String keys iterated in byte order, so that what is built from a manifest
// does not depend on hashing.
class SortedMap<V> {
    private val map = HashMap<String, V>()
    val keys = ArrayList<String>()

    fun isEmpty(): Boolean = keys.isEmpty()
    fun size(): Int = keys.size()
    fun containsKey(key: String): Boolean = key in map
    operator fun contains(key: String): Boolean = containsKey(key)
    operator fun get(key: String): V? = map[key]

    operator fun set(key: String, value: V) {
        if (key !in map) {
            var i = keys.size()
            while (i > 0 && keys[i - 1] > key) i--
            keys.addAt(i, key)
        }
        map[key] = value
    }
}

// table name ("" for keys before any header) -> key -> value.
type TomlDocument = SortedMap<SortedMap<TomlValue>>

private fun isSpace(c: Int): Boolean = c == 32 || (c in 9..13)

private fun trim(s: String): String {
    var start = 0
    var end = s.length
    while (start < end && isSpace(s.byteAt(start).toInt())) start++
    while (end > start && isSpace(s.byteAt(end - 1).toInt())) end--
    return s.substring(start, end)
}

private fun isBareKeyByte(c: Int): Boolean = isAsciiLetterOrDigit(c) || c == '_'.code || c == '-'.code

// Parsing stops at the first error, which names the file and line.
private class TomlParser(val src: String, val filename: String) {
    var pos = 0
    var line = 1

    fun fail(message: String): DriverError = DriverError("$filename:$line: error: $message")

    // The byte at `pos`, or -1 at the end of input.
    fun peek(): Int = if (pos < src.length) src.byteAt(pos).toInt() else -1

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

    fun parse(): DriverError!TomlDocument {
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
                if (peek() != ']'.code) return fail("expected ']' to close the table header")
                tableName = trim(src.substring(start, pos))
                if (tableName.isEmpty()) return fail("empty table name")
                pos++
                val old = doc[tableName]
                if (old != null && !old.isEmpty()) return fail("table '[$tableName]' is defined twice")
                table = SortedMap<TomlValue>()
                doc[tableName] = table
            } else {
                val key = try parseKey()
                try expectEquals(key)
                val value = try parseValue()
                if (key in table) return fail("key '$key' is defined twice")
                table[key] = value
            }
            skipSpace()
            if (!atLineEnd()) return fail("unexpected text after the value")
            if (!nextLine()) break
        }
        return doc
    }

    // `=` and the space around it, after a key.
    fun expectEquals(key: String): DriverError!Unit {
        skipSpace()
        if (!eat('=')) return fail("expected '=' after key '$key'")
        skipSpace()
    }

    fun parseKey(): DriverError!String {
        if (peek() == '"'.code) return try parseString()
        val start = pos
        while (isBareKeyByte(peek())) pos++
        if (pos == start) return fail("expected a key")
        return src.substring(start, pos)
    }

    fun parseString(): DriverError!String {
        pos++  // opening quote
        val out = StringBuilder()
        var runStart = pos  // start of the bytes not yet copied to `out`
        while (peek() != -1 && peek() != '"'.code) {
            val c = peek()
            if (c == '\n'.code) return fail("unterminated string")
            if (c != '\\'.code) {
                pos++
                continue
            }
            out.append(src.substring(runStart, pos))
            pos++
            if (peek() == -1) break
            val e = peek()
            pos++
            if (e == 'n'.code) {
                out.append('\n')
            } else if (e == 't'.code) {
                out.append('\t')
            } else if (e == '"'.code || e == '\\'.code) {
                out.appendByte(e.toUByte())
            } else {
                return fail("unsupported escape '\\${byteToString(e.toUByte())}' in a string")
            }
            runStart = pos
        }
        if (peek() == -1) return fail("unterminated string")
        out.append(src.substring(runStart, pos))
        pos++  // closing quote
        return out.toString()
    }

    fun parseValue(): DriverError!TomlValue {
        if (peek() == -1) return fail("expected a value")
        if (peek() == '"'.code) return TomlString(try parseString())
        if (eat('[')) return try parseArray()
        if (eat('{')) return try parseInlineTable()
        return try parseWord()
    }

    // After the '['.
    fun parseArray(): DriverError!TomlValue {
        val items = ArrayList<String>()
        while (true) {
            skipSpace()
            if (eat(']')) return TomlArray(items)
            if (peek() != '"'.code) return fail("arrays may only contain strings (on one line)")
            items.add(try parseString())
            skipSpace()
            if (!eat(',') && peek() != ']'.code) return fail("expected ',' or ']' in an array")
        }
    }

    // After the '{'.
    fun parseInlineTable(): DriverError!TomlValue {
        val fields = SortedMap<String>()
        while (true) {
            skipSpace()
            if (eat('}')) return TomlInlineTable(fields)
            val key = try parseKey()
            try expectEquals(key)
            if (peek() != '"'.code) return fail("inline tables may only contain strings")
            val s = try parseString()
            if (key in fields) return fail("key '$key' is defined twice")
            fields[key] = s
            skipSpace()
            if (!eat(',') && peek() != '}'.code) return fail("expected ',' or '}' in an inline table")
        }
    }

    // A boolean or an integer.
    fun parseWord(): DriverError!TomlValue {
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
        return fail("unsupported value '$word'")
    }
}

fun parseToml(src: String, filename: String): DriverError!TomlDocument = try TomlParser(src, filename).parse()
