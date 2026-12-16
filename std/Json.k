package kit.json

import kit.collection.*
import kit.core.*
import kit.text.*

// JSON (RFC 8259): values, a builder API for making them, and a strict parser.
//
// Builders chain, and `put` / `add` return the receiver:
//     jsonObject().put("name", "kit").put("tags", jsonArray().add("json"))
// Parse with `parseJson`. A failure is a `JsonParseError`: `offset` is the 0-based
// byte offset of the problem, and `line` / `col` (1-based) give the same place in
// the text. `col` counts bytes, not characters.

/// A failure to parse JSON, with the 0-based byte `offset` and the 1-based
/// `line` and `col` (in bytes) of the problem.
error class JsonParseError(val offset: Int, val line: Int, val col: Int, val message: String)

/// A JSON value: null, boolean, number, string, array or object.
sealed trait JsonValue {
    /// The compact JSON text of this value (no whitespace).
    fun toJson(): String {
        val sb = StringBuilder()
        writeJsonTo(sb)
        return sb.toString()
    }

    /// The pretty-printed JSON text: two-space indentation, one member or element per line.
    fun toPrettyJson(): String {
        val sb = StringBuilder()
        writePrettyJsonTo(sb, 0)
        return sb.toString()
    }

    /// Appends the compact JSON text of this value to `sb`.
    fun writeJsonTo(sb: StringBuilder)

    /// Appends the pretty JSON text of this value to `sb`; `indent` is the column of the enclosing line.
    fun writePrettyJsonTo(sb: StringBuilder, indent: Int)

    // Extraction: each concrete type overrides the one it is. Null otherwise.

    /// Whether this is `JsonNull`.
    fun isNull(): Boolean = false

    /// This value as a Boolean, or null if it is not a JSON boolean.
    fun asBool(): Boolean? = null

    /// This value as a Long, or null if it is not an integer within Long.
    fun asLong(): Long? = null

    /// This value as an Int, or null if it is not an integer within Int.
    fun asInt(): Int? = null

    /// This value as a Double, or null if it is not a JSON number.
    fun asDouble(): Double? = null

    /// This value as a String, or null if it is not a JSON string.
    fun asString(): String? = null

    /// This value as a JsonArray, or null if it is not a JSON array.
    fun asArray(): JsonArray? = null

    /// This value as a JsonObject, or null if it is not a JSON object.
    fun asObject(): JsonObject? = null

    /// Structural equality; objects compare without regard to key order.
    operator fun equals(other: JsonValue): Boolean

    /// The hash code matching structural equality.
    override fun hashCode(): ULong
}

// Singletons: `JsonNull()` and `JsonBool(b)` always return these cached instances.
private val jsonNullInstance: JsonNull = JsonNull.create()

/// The JSON `null` value. There is one shared instance.
class JsonNull : JsonValue {
    internal constructor fun create(): JsonNull = JsonNull {}

    /// The shared `null` instance.
    constructor fun new(): JsonNull = jsonNullInstance

    /// Whether this is `JsonNull` (always true).
    override fun isNull(): Boolean = true

    /// Appends `null`.
    override fun writeJsonTo(sb: StringBuilder) {
        sb.append("null")
    }

    /// Appends `null`.
    override fun writePrettyJsonTo(sb: StringBuilder, indent: Int) {
        sb.append("null")
    }

    /// Structural equality.
    override operator fun equals(other: JsonValue): Boolean = other is JsonNull

    /// The hash code matching structural equality.
    override fun hashCode(): ULong = 17uL
}

private val jsonTrueInstance: JsonBool = JsonBool.create(true)
private val jsonFalseInstance: JsonBool = JsonBool.create(false)

/// A JSON boolean. `JsonBool(true)` and `JsonBool(false)` return shared instances.
class JsonBool : JsonValue {
    /// The boolean value.
    val value: Boolean

    internal constructor fun create(value: Boolean): JsonBool = JsonBool { value }

    /// The shared instance for `value`.
    constructor fun new(value: Boolean): JsonBool =
        if (value) jsonTrueInstance else jsonFalseInstance

    /// The Boolean value.
    override fun asBool(): Boolean? = value

    override fun writeJsonTo(sb: StringBuilder) {
        sb.append(if (value) "true" else "false")
    }

    /// Appends the pretty JSON text of this value to `sb`.
    override fun writePrettyJsonTo(sb: StringBuilder, indent: Int) {
        sb.append(if (value) "true" else "false")
    }

    /// Structural equality.
    override operator fun equals(other: JsonValue): Boolean {
        if (other !is JsonBool) return false
        return value == other.value
    }

    /// The hash code matching structural equality.
    override fun hashCode(): ULong = if (value) 1231uL else 1237uL
}

/// A JSON number: either an integer (within Long) or a Double value.
///
/// Two numbers are equal when their values are; `1` equals `1.0`.
class JsonNumber : JsonValue {
    /// The number as written in its source text.
    val raw: String

    /// The value as a Double.
    val doubleValue: Double

    /// The integer value when it is an integer within Long, else null.
    val intValue: Long?

    internal constructor fun of(
        raw: String, doubleValue: Double, intValue: Long?
    ): JsonNumber = JsonNumber { raw, doubleValue, intValue }

    /// A number with the value of `value`.
    constructor fun new(value: Int): JsonNumber = JsonNumber {
        raw = stringOf(value),
        doubleValue = value.toDouble(),
        intValue = value.toLong()
    }

    /// A number with the value of `value`.
    constructor fun new(value: Long): JsonNumber = JsonNumber {
        raw = stringOf(value),
        doubleValue = value.toDouble(),
        intValue = value
    }

    /// A finite number with the value of `value`. Fails for NaN and the infinities.
    constructor fun new(value: Double): JsonNumber {
        require(value - value == 0.0, "JSON numbers must be finite")
        return JsonNumber { raw = stringOf(value), doubleValue = value, intValue = null }
    }

    /// Parses `text` as exactly one JSON number: no surrounding whitespace, no trailing text.
    constructor fun fromString(text: String): JsonParseError!JsonNumber =
        try JsonParser(text).parseStandaloneNumber()

    /// The integer value when it is within Long, else null.
    override fun asLong(): Long? = intValue

    /// The integer value when it is within Int, else null.
    override fun asInt(): Int? {
        val v = intValue ?: return null
        if (v < -2147483648L || v > 2147483647L) return null
        return v.toInt()
    }

    /// The value as a Double.
    override fun asDouble(): Double? = doubleValue

    override fun writeJsonTo(sb: StringBuilder) {
        sb.append(raw)
    }

    /// Appends the pretty JSON text of this value to `sb`.
    override fun writePrettyJsonTo(sb: StringBuilder, indent: Int) {
        sb.append(raw)
    }

    // Two integers are equal when their values are. Otherwise the Double values
    // are compared, so 1 equals 1.0.
    /// Structural equality.
    override operator fun equals(other: JsonValue): Boolean {
        if (other !is JsonNumber) return false
        val a = intValue
        val b = other.intValue
        if (a != null && b != null) return a == b
        return doubleValue == other.doubleValue
    }

    // Equal numbers must hash alike, and an integer may equal a Double, so this
    // hashes the Double value (with -0.0 as 0.0).
    /// The hash code matching structural equality.
    override fun hashCode(): ULong {
        val d = if (doubleValue == 0.0) 0.0 else doubleValue
        return doubleToBits(d).toULong()
    }
}

/// A JSON string.
class JsonString(val value: String) : JsonValue {
    /// The decoded string.
    override fun asString(): String? = value

    override fun writeJsonTo(sb: StringBuilder) {
        writeJsonString(sb, value)
    }

    /// Appends the pretty JSON text of this value to `sb`.
    override fun writePrettyJsonTo(sb: StringBuilder, indent: Int) {
        writeJsonString(sb, value)
    }

    /// Structural equality.
    override operator fun equals(other: JsonValue): Boolean {
        if (other !is JsonString) return false
        return value == other.value
    }

    /// The hash code matching structural equality.
    override fun hashCode(): ULong = value.hashCode()
}

/// A JSON array. Its elements are kept in insertion order.
class JsonArray : JsonValue {
    private val data: ArrayList<JsonValue> = ArrayList<JsonValue>()

    /// A read-only view of the elements in order.
    val items: List<JsonValue> get() = data

    internal constructor fun of(items: ArrayList<JsonValue>): JsonArray = JsonArray { data = items }

    /// An empty array.
    constructor fun new(): JsonArray = JsonArray {}

    /// This array (always non-null).
    override fun asArray(): JsonArray? = this

    /// The number of elements.
    fun size(): Int = data.size()

    /// Whether the array has no elements.
    fun isEmpty(): Boolean = data.isEmpty()

    /// The element at `index`.
    operator fun get(index: Int): JsonValue = data[index]

    /// Appends `v` and returns this array.
    fun add(v: JsonValue): JsonArray {
        data.add(v)
        return this
    }

    /// Appends every value of `values` in order and returns this array.
    fun addAll(values: List<JsonValue>): JsonArray {
        for (i in 0 until values.size()) data.add(values[i])
        return this
    }

    /// Appends a string value and returns this array.
    fun add(v: String): JsonArray = add(JsonString(v))

    /// Appends an integer value and returns this array.
    fun add(v: Int): JsonArray = add(jsonInt(v))

    /// Appends an integer value and returns this array.
    fun add(v: Long): JsonArray = add(jsonLong(v))

    /// Appends a number value and returns this array.
    fun add(v: Double): JsonArray = add(jsonDouble(v))

    /// Appends a boolean value and returns this array.
    fun add(v: Boolean): JsonArray = add(JsonBool(v))

    /// Appends JSON null and returns this array.
    fun addNull(): JsonArray = add(JsonNull())

    override fun writeJsonTo(sb: StringBuilder) {
        sb.append("[")
        for (i in 0 until data.size()) {
            if (i > 0) sb.append(",")
            data[i].writeJsonTo(sb)
        }
        sb.append("]")
    }

    /// Appends the pretty JSON text of this value to `sb`.
    override fun writePrettyJsonTo(sb: StringBuilder, indent: Int) {
        if (data.isEmpty()) {
            sb.append("[]")
            return
        }
        sb.append("[\n")
        for (i in 0 until data.size()) {
            if (i > 0) sb.append(",\n")
            writeIndent(sb, indent + 2)
            data[i].writePrettyJsonTo(sb, indent + 2)
        }
        sb.append("\n")
        writeIndent(sb, indent)
        sb.append("]")
    }

    /// Structural equality.
    override operator fun equals(other: JsonValue): Boolean {
        if (other !is JsonArray) return false
        if (data.size() != other.data.size()) return false
        for (i in 0 until data.size()) {
            if (data[i] != other.data[i]) return false
        }
        return true
    }

    /// The hash code matching structural equality.
    override fun hashCode(): ULong {
        var h = 1uL
        for (i in 0 until data.size()) h = h * 31uL + data[i].hashCode()
        return h
    }
}

/// One member of a JSON object.
type JsonEntry = (key: String, value: JsonValue)

/// A JSON object with unique keys, kept in insertion order.
class JsonObject : JsonValue {
    private val entryList: ArrayList<JsonEntry> = ArrayList<JsonEntry>()
    private val index: HashMap<String, Int> = HashMap<String, Int>()

    /// The members in insertion order (read-only).
    val entries: List<JsonEntry> get() = entryList

    /// An empty object.
    constructor fun new(): JsonObject = JsonObject {}

    /// An object with the members of `items`; duplicate keys keep the first position and the last value.
    constructor fun of(items: List<JsonEntry>): JsonObject {
        val obj = JsonObject()
        for (entry in items) obj.put(entry.key, entry.value)
        return obj
    }

    /// This object (always non-null).
    override fun asObject(): JsonObject? = this

    /// The number of members.
    fun size(): Int = entryList.size()

    /// Whether the object has no members.
    fun isEmpty(): Boolean = entryList.isEmpty()

    /// Whether `key` is a member, even when its value is null.
    fun containsKey(key: String): Boolean = index.containsKey(key)

    /// The value of `key`, or null when the member is absent.
    operator fun get(key: String): JsonValue? {
        val i = index.get(key) ?: return null
        return entryList[i].value
    }

    /// The string value of `key`, or null if it is absent or not a string.
    fun getString(key: String): String? = this[key]?.asString()

    /// The Int value of `key`, or null if it is absent or not an Int.
    fun getInt(key: String): Int? = this[key]?.asInt()

    /// The Long value of `key`, or null if it is absent or not a Long.
    fun getLong(key: String): Long? = this[key]?.asLong()

    /// The Double value of `key`, or null if it is absent or not a number.
    fun getDouble(key: String): Double? = this[key]?.asDouble()

    /// The Boolean value of `key`, or null if it is absent or not a boolean.
    fun getBool(key: String): Boolean? = this[key]?.asBool()

    /// The array value of `key`, or null if it is absent or not an array.
    fun getArray(key: String): JsonArray? = this[key]?.asArray()

    /// The object value of `key`, or null if it is absent or not an object.
    fun getObject(key: String): JsonObject? = this[key]?.asObject()

    /// Replaces the value of an existing key in place, or adds the key at the end.
    fun put(key: String, value: JsonValue): JsonObject {
        val i = index.get(key)
        if (i != null) {
            entryList[i] = (key = key, value = value)
            return this
        }
        index[key] = entryList.size()
        entryList.add((key = key, value = value))
        return this
    }

    /// Stores a string value and returns this object.
    fun put(key: String, value: String): JsonObject = put(key, JsonString(value))

    /// Stores an Int value and returns this object.
    fun put(key: String, value: Int): JsonObject = put(key, jsonInt(value))

    /// Stores a Long value and returns this object.
    fun put(key: String, value: Long): JsonObject = put(key, jsonLong(value))

    /// Stores a number value and returns this object.
    fun put(key: String, value: Double): JsonObject = put(key, jsonDouble(value))

    /// Stores a Boolean value and returns this object.
    fun put(key: String, value: Boolean): JsonObject = put(key, JsonBool(value))

    /// Stores JSON null under `key` and returns this object.
    fun putNull(key: String): JsonObject = put(key, JsonNull())

    override fun writeJsonTo(sb: StringBuilder) {
        sb.append("{")
        for (i in 0 until entryList.size()) {
            if (i > 0) sb.append(",")
            writeJsonString(sb, entryList[i].key)
            sb.append(":")
            entryList[i].value.writeJsonTo(sb)
        }
        sb.append("}")
    }

    /// Appends the pretty JSON text of this value to `sb`.
    override fun writePrettyJsonTo(sb: StringBuilder, indent: Int) {
        if (entryList.isEmpty()) {
            sb.append("{}")
            return
        }
        sb.append("{\n")
        for (i in 0 until entryList.size()) {
            if (i > 0) sb.append(",\n")
            writeIndent(sb, indent + 2)
            writeJsonString(sb, entryList[i].key)
            sb.append(": ")
            entryList[i].value.writePrettyJsonTo(sb, indent + 2)
        }
        sb.append("\n")
        writeIndent(sb, indent)
        sb.append("}")
    }

    /// Structural equality.
    override operator fun equals(other: JsonValue): Boolean {
        if (other !is JsonObject) return false
        if (size() != other.size()) return false
        for (entry in entryList) {
            val theirs = other[entry.key] ?: return false
            if (entry.value != theirs) return false
        }
        return true
    }

    // A sum over the entries, so the order of the keys does not matter.
    /// The hash code matching structural equality.
    override fun hashCode(): ULong {
        var h = 0uL
        for (entry in entryList) h += entry.key.hashCode() * 31uL + entry.value.hashCode()
        return h
    }
}

/// The shared JSON null value.
fun jsonNull(): JsonNull = JsonNull()

/// The shared JSON Boolean value for `v`.
fun jsonBool(v: Boolean): JsonBool = JsonBool(v)

/// A JSON number holding `v`.
fun jsonInt(v: Int): JsonNumber = JsonNumber(v)

/// A JSON number holding `v`.
fun jsonLong(v: Long): JsonNumber = JsonNumber(v)

/// A finite JSON number holding `v`.
fun jsonDouble(v: Double): JsonNumber = JsonNumber(v)

/// A JSON string holding `v`.
fun jsonString(v: String): JsonString = JsonString(v)

/// An empty JSON array.
fun jsonArray(): JsonArray = JsonArray()

/// An empty JSON object.
fun jsonObject(): JsonObject = JsonObject()

private val jsonHexDigits: String = "0123456789abcdef"

/// Appends `s` as a quoted JSON string to `sb`. Quotes, backslashes and control
/// characters are escaped; every other byte, including multi-byte UTF-8, is copied as it is.
fun writeJsonString(sb: StringBuilder, s: String) {
    sb.appendByte(34.toUByte())
    for (i in 0 until s.length) {
        val c = s.byteAt(i).toInt()
        if (c == 34) {
            sb.append("\\\"")
        } else if (c == 92) {
            sb.append("\\\\")
        } else if (c == 8) {
            sb.append("\\b")
        } else if (c == 12) {
            sb.append("\\f")
        } else if (c == 10) {
            sb.append("\\n")
        } else if (c == 13) {
            sb.append("\\r")
        } else if (c == 9) {
            sb.append("\\t")
        } else if (c < 32) {
            sb.append("\\u00")
            sb.appendByte(jsonHexDigits.byteAt(c shr 4))
            sb.appendByte(jsonHexDigits.byteAt(c and 15))
        } else {
            sb.appendByte(s.byteAt(i))
        }
    }
    sb.appendByte(34.toUByte())
}

private fun writeIndent(sb: StringBuilder, n: Int) {
    for (i in 0 until n) sb.appendByte(32.toUByte())
}

/// Parses one JSON text. Whitespace (space, tab, CR, LF) may surround the value;
/// anything else after it is an error. Arrays and objects nest at most 256 deep.
fun parseJson(text: String): JsonParseError!JsonValue = try JsonParser(text).parseDocument()

// The parser works on the bytes of its text. `pos` is the next unread byte.
private class JsonParser(private val text: String) {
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
    private fun peekAt(i: Int): Int = if (i < n) text.byteAt(i).toInt() else -1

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
