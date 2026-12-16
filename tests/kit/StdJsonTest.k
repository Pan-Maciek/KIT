// Self-tests for std/kit/json/Json.k: values, builders, equality, the parser and its errors.

// The value of a parse that must succeed.

import kit.collection.*
import kit.core.*
import kit.json.*
import kit.test.*

private fun parsed(text: String): JsonValue = try! parseJson(text)

// The error of a parse that must fail.
private fun parseError(text: String): JsonParseError {
    return assertThat(resultOf { try parseJson(text) }).isError()
}

// `[[...]]` with `depth` levels of arrays.
private fun nestedArrays(depth: Int): String {
    val sb = StringBuilder()
    for (i in 0 until depth) sb.appendByte(91.toUByte())
    for (i in 0 until depth) sb.appendByte(93.toUByte())
    return sb.toString()
}

@Test
fun nullAndBooleans() {
    val nul = parsed("null")
    assertTrue(nul.isNull(), "null is null")
    assertThat(nul.toJson()).isEqualTo("null")
    assertNull(nul.asBool())

    val t = parsed(" true ")
    assertThat(t.asBool()).isEqualTo(true)
    assertThat(t.toJson()).isEqualTo("true")
    assertFalse(t.isNull(), "true is not null")

    val f = parsed("false")
    assertThat(f.asBool()).isEqualTo(false)
    assertThat(f.toJson()).isEqualTo("false")

    assertThat(jsonNull().toJson()).isEqualTo("null")
    assertThat(jsonBool(true).toJson()).isEqualTo("true")
    assertThat(jsonBool(false).toJson()).isEqualTo("false")
}

@Test
fun integersAndLongs() {
    assertThat(parsed("0").toJson()).isEqualTo("0")
    assertThat(parsed("-0").toJson()).isEqualTo("-0")
    assertThat(parsed("42").asInt()).isEqualTo(42)
    assertThat(parsed("-17").asLong()).isEqualTo(-17L)

    assertThat(parsed("2147483647").asInt()).isEqualTo(2147483647)
    assertThat(parsed("-2147483648").asInt()).isEqualTo(-2147483648)
    assertNull(parsed("2147483648").asInt())
    assertNull(parsed("-2147483649").asInt())

    val max = parsed("9223372036854775807")
    assertThat(max.asLong()).isEqualTo(9223372036854775807L)
    assertThat(max.toJson()).isEqualTo("9223372036854775807")

    val min = parsed("-9223372036854775808")
    assertThat(min.asLong()).isEqualTo(-9223372036854775807L - 1L)
    assertThat(min.toJson()).isEqualTo("-9223372036854775808")

    // Beyond Long: no integer value, but the Double value still parses.
    val huge = parsed("9223372036854775808")
    assertNull(huge.asLong())
    assertThat(huge.asDouble()).isEqualTo(9223372036854775808.0)
    assertThat(huge.toJson()).isEqualTo("9223372036854775808")

    assertThat(jsonInt(-5).toJson()).isEqualTo("-5")
    assertThat(jsonLong(-9223372036854775807L - 1L).toJson()).isEqualTo("-9223372036854775808")
    assertThat(jsonLong(9223372036854775807L).toJson()).isEqualTo("9223372036854775807")
}

@Test
fun doubles() {
    val d = parsed("1.5")
    assertThat(d.asDouble()).isEqualTo(1.5)
    assertNull(d.asInt())
    assertNull(d.asLong())
    assertThat(d.toJson()).isEqualTo("1.5")

    val e = parsed("-12.25E-2")
    assertThat(e.asDouble()).isEqualTo(-0.1225)
    assertThat(e.toJson()).isEqualTo("-12.25E-2")

    assertThat(parsed("1e3").asDouble()).isEqualTo(1000.0)
    assertThat(parsed("1e-400").asDouble()).isEqualTo(0.0)

    assertThat(jsonDouble(1.5).toJson()).isEqualTo("1.5")
    assertThat(jsonDouble(0.0).toJson()).isEqualTo("0.0")
    assertThat(jsonDouble(-2.0).toJson()).isEqualTo("-2.0")

    // A value written by a builder parses back to an equal value.
    val big: JsonValue = jsonDouble(1e21)
    assertThat(parsed(big.toJson())).isEqualTo(big)
}

@Test
fun stringEscapesDecode() {
    val text = "\"" + "\\\"" + "\\\\" + "\\/" + "\\b\\f\\n\\r\\t" + "\""
    val expected = "\"\\/" + stringOf(8.toChar()) + stringOf(12.toChar()) + "\n\r\t"
    val v = parsed(text)
    assertThat(v.asString()).isEqualTo(expected)
    assertThat(v.toJson()).isEqualTo("\"\\\"\\\\/\\b\\f\\n\\r\\t\"")
}

@Test
fun unicodeEscapesDecode() {
    assertThat(parsed("\"\\u0041\"").asString()).isEqualTo("A")
    assertThat(parsed("\"\\u20AC\"").asString()).isEqualTo("€")
    assertThat(parsed("\"\\u0000\"").asString()).isEqualTo(stringOf(0.toChar()))
    assertThat(parsed("\"\\uD83D\\uDE00\"").asString()).isEqualTo("😀")
    assertThat(parsed("\"\\ud83d\\ude00\"").asString()).isEqualTo("😀")
}

@Test
fun multiByteUtf8PassesThrough() {
    val v = parsed("\"€ and 😀\"")
    assertThat(v.asString()).isEqualTo("€ and 😀")
    assertThat(v.toJson()).isEqualTo("\"€ and 😀\"")
    assertThat(jsonString("日本").toJson()).isEqualTo("\"日本\"")
}

@Test
fun controlCharactersAreEscapedOnOutput() {
    assertThat(jsonString("a" + stringOf(1.toChar()) + "b").toJson()).isEqualTo("\"a\\u0001b\"")
    assertThat(jsonString("a" + stringOf(31.toChar())).toJson()).isEqualTo("\"a\\u001f\"")
    assertThat(jsonString("\"\\").toJson()).isEqualTo("\"\\\"\\\\\"")
    assertThat(jsonString("tab\there").toJson()).isEqualTo("\"tab\\there\"")
    assertThat(jsonString("a/b").toJson()).isEqualTo("\"a/b\"")
}

@Test
fun builderWritesStringsDirectly() {
    val sb = StringBuilder()
    writeJsonString(sb, "x\ny")
    assertThat(sb.toString()).isEqualTo("\"x\\ny\"")
}

@Test
fun arraysBuildAndWrite() {
    assertThat(jsonArray().toJson()).isEqualTo("[]")
    assertThat(jsonArray().isEmpty()).isTrue()
    val a = jsonArray().add(1).add(2L).add(1.5).add("s").add(true).addNull()
    assertThat(a.size()).isEqualTo(6)
    assertThat(a.toJson()).isEqualTo("[1,2,1.5,\"s\",true,null]")
    assertThat(a[1].asLong()).isEqualTo(2L)
    val nested = jsonArray().add(jsonArray().add(1)).add(jsonObject())
    assertThat(nested.toJson()).isEqualTo("[[1],{}]")
    assertThat(parsed(" [ 1 , [ ] , { } ] ").toJson()).isEqualTo("[1,[],{}]")
}

@Test
fun objectsBuildAndWrite() {
    assertThat(jsonObject().toJson()).isEqualTo("{}")
    assertThat(jsonObject().isEmpty()).isTrue()
    val o = jsonObject().put("name", "kit").put("n", 3).put("ok", true).putNull("none")
    assertThat(o.size()).isEqualTo(4)
    assertThat(o.toJson()).isEqualTo("{\"name\":\"kit\",\"n\":3,\"ok\":true,\"none\":null}")
    assertThat(o.getString("name")).isEqualTo("kit")
    assertThat(o.getInt("n")).isEqualTo(3)
    assertThat(o.getLong("n")).isEqualTo(3L)
    assertThat(o.getDouble("n")).isEqualTo(3.0)
    assertThat(o.getBool("ok")).isEqualTo(true)
    assertTrue(o.containsKey("none"), "a null member is still a member")
    assertTrue(o["none"]!!.isNull(), "the null member reads as null")
    assertTrue(o["missing"] == null, "a missing key reads as null")
    assertFalse(o.containsKey("missing"), "a missing key is absent")
    assertNull(o.getString("missing"))
    assertNull(o.getString("n"))
    assertNull(o.getObject("name"))
}

@Test
fun duplicateKeysOverwriteInPlace() {
    val o = jsonObject().put("b", 1).put("a", "x").put("b", 2)
    assertThat(o.size()).isEqualTo(2)
    assertThat(o.toJson()).isEqualTo("{\"b\":2,\"a\":\"x\"}")
    assertThat(o.getInt("b")).isEqualTo(2)

    val parsed = parsed("{\"k\":1,\"j\":2,\"k\":3}")
    assertThat(parsed.toJson()).isEqualTo("{\"k\":3,\"j\":2}")
    assertThat(parsed.asObject()!!.getInt("k")).isEqualTo(3)
}

@Test
fun nestedObjectsAndArraysParse() {
    val v = parsed("{\"a\": [1, {\"b\": null}], \"c\": {\"d\": \"e\"}}")
    val o = v.asObject()!!
    assertThat(o.getArray("a")!!.size()).isEqualTo(2)
    assertTrue(o.getArray("a")!![1].asObject()!!["b"]!!.isNull(), "nested null")
    assertThat(o.getObject("c")!!.getString("d")).isEqualTo("e")
    assertNull(o.getArray("c"))
    assertNull(v.asArray())
    assertThat(v.toJson()).isEqualTo("{\"a\":[1,{\"b\":null}],\"c\":{\"d\":\"e\"}}")
}

@Test
fun objectEqualityIgnoresKeyOrder() {
    val a: JsonValue = jsonObject().put("x", 1).put("y", jsonArray().add("s"))
    val b: JsonValue = jsonObject().put("y", jsonArray().add("s")).put("x", 1)
    assertThat(a).isEqualTo(b)
    assertThat(a.hashCode()).isEqualTo(b.hashCode())

    val c: JsonValue = jsonObject().put("x", 1).put("y", jsonArray().add("t"))
    assertThat(a).isNotEqualTo(c)

    val fewer: JsonValue = jsonObject().put("x", 1)
    assertThat(a).isNotEqualTo(fewer)
}

@Test
fun arrayEqualityKeepsOrder() {
    val a: JsonValue = jsonArray().add(1).add(2)
    val b: JsonValue = jsonArray().add(2).add(1)
    assertThat(a).isNotEqualTo(b)
    assertThat(a).isEqualTo(parsed("[1, 2]"))
    assertThat(a.hashCode()).isEqualTo(parsed("[1,2]").hashCode())
}

@Test
fun equalNumbersHashAlike() {
    val one: JsonValue = jsonInt(1)
    assertThat(parsed("1.0")).isEqualTo(one)
    assertThat(parsed("1.0").hashCode()).isEqualTo(one.hashCode())
    assertThat(parsed("-0")).isEqualTo(parsed("0"))
    assertThat(parsed("-0").hashCode()).isEqualTo(parsed("0").hashCode())
    assertThat(jsonLong(7L)).isEqualTo(jsonInt(7))
    assertThat(parsed("1")).isNotEqualTo(parsed("\"1\""))
}

@Test
fun prettyOutputIsIndented() {
    val v = jsonObject().put("a", 1).put("b", jsonArray().add(true).add("x")).put("c", jsonObject()).put("d", jsonArray())
    val expected = "{\n  \"a\": 1,\n  \"b\": [\n    true,\n    \"x\"\n  ],\n  \"c\": {},\n  \"d\": []\n}"
    assertThat(v.toPrettyJson()).isEqualTo(expected)
    assertThat(jsonArray().toPrettyJson()).isEqualTo("[]")
    assertThat(jsonInt(5).toPrettyJson()).isEqualTo("5")
}

@Test
fun prettyOutputRoundTrips() {
    val deep = jsonObject().put("deep", jsonArray().add(jsonObject().put("k", false)))
    val v = jsonObject().put("s", "line\nbreak \"quoted\" €").put("n", jsonArray().add(-1).add(2.5).addNull()).put("o", deep)
    assertThat(parsed(v.toPrettyJson())).isEqualTo(v)
    assertThat(parsed(v.toJson())).isEqualTo(v)
}

@Test
fun parsesWhitespaceAroundTokens() {
    val v = parsed(" \t\r\n{ \"a\" \r\n : \t[ ] } \n ")
    assertThat(v.toJson()).isEqualTo("{\"a\":[]}")
}

@Test
fun parseErrorsAreReported() {
    assertThat(parseError("").offset).isEqualTo(0)
    assertThat(parseError("   ").offset).isEqualTo(3)
    assertThat(parseError("1 2").offset).isEqualTo(2)
    assertThat(parseError("truex").offset).isEqualTo(4)
    assertThat(parseError("[1 2]").offset).isEqualTo(3)
    assertThat(parseError("{\"a\" 1}").offset).isEqualTo(5)
    assertThat(parseError("[1").offset).isEqualTo(2)
    assertThat(parseError("{\"a\":1").offset).isEqualTo(6)
    assertThat(parseError("tru").offset).isEqualTo(0)
    assertThat(parseError("nul").offset).isEqualTo(0)
    assertThat(parseError("NaN").offset).isEqualTo(0)
    assertThat(parseError("+1").offset).isEqualTo(0)
    assertThat(parseError("Infinity").offset).isEqualTo(0)
}

@Test
fun invalidNumbersAreRejected() {
    assertThat(parseError("01").offset).isEqualTo(1)
    assertThat(parseError("-01").offset).isEqualTo(2)
    assertThat(parseError("00").offset).isEqualTo(1)
    assertThat(parseError(".5").offset).isEqualTo(0)
    assertThat(parseError("1.").offset).isEqualTo(2)
    assertThat(parseError("1e").offset).isEqualTo(2)
    assertThat(parseError("1e+").offset).isEqualTo(3)
    assertThat(parseError("-").offset).isEqualTo(1)
    assertThat(parseError("-a").offset).isEqualTo(1)
    assertThat(parseError("1.e5").offset).isEqualTo(2)
    assertThat(parseError("1e400").offset).isEqualTo(0)
}

@Test
fun trailingCommasAreRejected() {
    assertThat(parseError("[1,]").offset).isEqualTo(3)
    assertTrue(parseError("{\"a\":1,}").offset == 7, "trailing comma in object")
    assertThat(parseError("[,1]").offset).isEqualTo(1)
    assertThat(parseError("{,}").offset).isEqualTo(1)
}

@Test
fun unclosedContainersAndStringsAreRejected() {
    assertThat(parseError("\"abc").offset).isEqualTo(4)
    assertThat(parseError("\"abc\\").offset).isEqualTo(4)
    assertThat(parseError("[").offset).isEqualTo(1)
    assertThat(parseError("{").offset).isEqualTo(1)
    assertThat(parseError("{\"a\"").offset).isEqualTo(4)
}

@Test
fun badStringsAreRejected() {
    // Raw control characters must be escaped.
    assertThat(parseError("\"a\nb\"").offset).isEqualTo(2)
    assertThat(parseError("\"a\tb\"").offset).isEqualTo(2)
    assertThat(parseError("\"a" + stringOf(1.toChar()) + "\"").offset).isEqualTo(2)
    // Invalid escapes.
    assertThat(parseError("\"\\x\"").offset).isEqualTo(1)
    assertThat(parseError("\"\\'\"").offset).isEqualTo(1)
    assertThat(parseError("\"\\u12G4\"").offset).isEqualTo(5)
    assertThat(parseError("\"\\u12\"").offset).isEqualTo(5)
    // Surrogates must come in pairs, high then low.
    assertThat(parseError("\"\\uD800\"").offset).isEqualTo(1)
    assertThat(parseError("\"\\uDC00\"").offset).isEqualTo(1)
    assertThat(parseError("\"\\uD800\\u0041\"").offset).isEqualTo(1)
    assertThat(parseError("\"\\uD800\\uD800\"").offset).isEqualTo(1)
    assertThat(parseError("\"\\uDBFF\"").offset).isEqualTo(1)
}

@Test
fun errorsGiveLineAndColumn() {
    // "{", newline, two spaces, "a", ":", space, then the bad "x" on line 2.
    val e = parseError("{\n  \"a\": x\n}")
    assertThat(e.offset).isEqualTo(9)
    assertThat(e.line).isEqualTo(2)
    assertThat(e.col).isEqualTo(8)

    val first = parseError("[1,\n]")
    assertThat(first.offset).isEqualTo(4)
    assertThat(first.line).isEqualTo(2)
    assertThat(first.col).isEqualTo(1)
}

// `s` repeated `count` times.
private fun repeatText(s: String, count: Int): String {
    val sb = StringBuilder()
    for (i in 0 until count) sb.append(s)
    return sb.toString()
}

@Test
fun nestingIsLimitedTo256() {
    assertThat(resultOf { try parseJson(nestedArrays(256)) }).isOk()
    // The 257th array opens at byte 256.
    val e = parseError(nestedArrays(257))
    assertThat(e.offset).isEqualTo(256)

    // `{"a":` is at level 1, so 256 objects in a row are still allowed.
    val objects = repeatText("{\"a\":", 256) + "1" + repeatText("}", 256)
    assertThat(resultOf { try parseJson(objects) }).isOk()

    // Object at level 1 opens with `{"a":`, so the array at byte 5 is level 2;
    // the 256th array is level 257 and opens at byte 5 + 255 = 260.
    val deep = "{\"a\":" + repeatText("[", 256) + "1" + repeatText("]", 256) + "}"
    assertThat(parseError(deep).offset).isEqualTo(260)
}

// The value of `JsonNumber.fromString` that must succeed.
private fun number(text: String): JsonNumber = try! JsonNumber.fromString(text)

// The error of `JsonNumber.fromString` that must fail.
private fun numberError(text: String): JsonParseError {
    return assertThat(resultOf { try JsonNumber.fromString(text) }).isError()
}

// One member of a JSON object.
private fun entryOf(key: String, value: JsonValue): JsonEntry = (key = key, value = value)

@Test
fun nullAndBoolSingletonsAreShared() {
    assertTrue(JsonNull() === JsonNull(), "JsonNull() is one shared instance")
    assertTrue(jsonNull() === JsonNull(), "jsonNull() is the shared instance")
    assertTrue(parsed("null") === JsonNull(), "parsed null is the shared instance")

    assertTrue(JsonBool(true) === JsonBool(true), "true is shared")
    assertTrue(JsonBool(false) === JsonBool(false), "false is shared")
    assertTrue(JsonBool(true) !== JsonBool(false), "true and false are distinct")
    assertTrue(jsonBool(true) === JsonBool(true), "jsonBool(true) is the shared instance")
    assertTrue(parsed("true") === JsonBool(true), "parsed true is the shared instance")
    assertTrue(parsed("false") === JsonBool(false), "parsed false is the shared instance")
    assertThat(JsonBool(true).value).isEqualTo(true)
    assertThat(JsonBool(false).value).isEqualTo(false)
}

@Test
fun numberConstructors() {
    assertThat(JsonNumber(42).toJson()).isEqualTo("42")
    assertThat(JsonNumber(42).intValue).isEqualTo(42L)
    assertThat(JsonNumber(42L).toJson()).isEqualTo("42")
    assertThat(JsonNumber(42L).asInt()).isEqualTo(42)
    assertThat(JsonNumber(42)).isEqualTo(JsonNumber(42L))

    assertThat(JsonNumber(1.5).toJson()).isEqualTo("1.5")
    assertThat(JsonNumber(1.5).doubleValue).isEqualTo(1.5)
    assertNull(JsonNumber(1.5).intValue)
    val fromBuilder: JsonValue = JsonNumber(1.5)
    assertThat(fromBuilder).isEqualTo(parsed("1.5"))
}

@Test
fun numberFromStringParsesOneNumber() {
    val e = number("1.5e2")
    assertThat(e.raw).isEqualTo("1.5e2")
    assertThat(e.doubleValue).isEqualTo(150.0)
    assertNull(e.intValue)
    assertThat(e.toJson()).isEqualTo("1.5e2")

    val min = number("-9223372036854775808")
    assertThat(min.asLong()).isEqualTo(-9223372036854775807L - 1L)
    assertThat(min.toJson()).isEqualTo("-9223372036854775808")

    val huge = number("9223372036854775808")
    assertNull(huge.asLong())
    assertThat(huge.asDouble()).isEqualTo(9223372036854775808.0)
    assertThat(huge.toJson()).isEqualTo("9223372036854775808")
}

@Test
fun numberFromStringIsStrict() {
    assertThat(numberError("").offset).isEqualTo(0)
    assertThat(numberError("01").offset).isEqualTo(1)
    assertThat(numberError("-01").offset).isEqualTo(2)
    assertThat(numberError("1.").offset).isEqualTo(2)
    assertThat(numberError("1.5x").offset).isEqualTo(3)
    assertThat(numberError(" 1").offset).isEqualTo(0)
    assertThat(numberError("1 ").offset).isEqualTo(1)
    assertThat(numberError("NaN").offset).isEqualTo(0)
}

@Test
fun objectConstructorsAndEntries() {
    assertThat(JsonObject().toJson()).isEqualTo("{}")
    assertTrue(JsonObject().isEmpty(), "a new object is empty")
    assertThat(jsonObject().toJson()).isEqualTo("{}")

    val items = ArrayList<JsonEntry>()
    items.add(entryOf("b", jsonInt(1)))
    items.add(entryOf("a", JsonString("x")))
    items.add(entryOf("b", jsonInt(2)))
    val o = JsonObject.of(items)
    assertThat(items.size()).isEqualTo(3)
    assertThat(o.size()).isEqualTo(2)
    assertThat(o.toJson()).isEqualTo("{\"b\":2,\"a\":\"x\"}")
    assertThat(o.getInt("b")).isEqualTo(2)

    assertThat(o.entries.size()).isEqualTo(2)
    assertThat(o.entries[0].key).isEqualTo("b")
    assertThat(o.entries[0].value.asInt()).isEqualTo(2)
    assertThat(o.entries[1].key).isEqualTo("a")
    assertThat(o.entries[1].value.asString()).isEqualTo("x")

    assertTrue(JsonObject.of(ArrayList<JsonEntry>()).isEmpty(), "of(empty) is empty")
}
