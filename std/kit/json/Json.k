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
