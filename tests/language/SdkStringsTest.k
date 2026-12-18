// Ported from tests/compiler/sdk_string_io.cpp: String methods, UTF-8
// substrings, and StringBuilder/parse formatting.

package language.sdk_strings

import kit.collection.*
import kit.core.*
import kit.test.*

private fun errorOf(body: () -> Unit): String = assertThrows(body).message

fun matchKw(s: String?): Int = when (s) {
    "fun" -> 1
    "class", "val" -> 2
    null -> 3
    else -> 0
}

private fun sdkStringMethodsScore(): Int {
    val a = "hello"
    val b = " world"
    val c = a + b
    var ok = 0
    if (c == "hello world") ok += 1
    if (c != "hello") ok += 2
    if (a.substring(1, 4) == "ell") ok += 4
    if (c.substring(6) == "world") ok += 8
    if (c.startsWith("hello") && !c.startsWith("world")) ok += 16
    if (c.endsWith("world") && !c.endsWith("hello")) ok += 32
    if (c.contains("lo wo") && !c.contains("xyz")) ok += 64
    if (c.indexOf('w') == 6 && c.indexOf('z') == -1) ok += 128
    if (a.compareTo("hf") < 0 && a.compareTo("hello") == 0 && b.compareTo(" a") > 0) ok += 256
    if (c.hashCode() == ("hello" + " world").hashCode()) ok += 512
    if (a.byteAt(0) == 104.toUByte() && !a.isEmpty() && "".isEmpty()) ok += 1024
    val nullS: String? = null
    if (nullS == null && !(nullS == "x") && nullS != "x") ok += 2048
    val raw = a.toByteArray()
    val rebuilt = try? stringFromBytes(raw, raw.size)
    if (rebuilt == "hello") ok += 4096
    val badUtf8 = arrayOf<UByte>(255u, 254u)
    if ((try? stringFromBytes(badUtf8, 2)) == null) ok += 8192
    val w = matchKw("fun") * 1000 + matchKw("val") * 100 + matchKw(null) * 10 + matchKw("other")
    return ok * 10000 + w
}

@Test
fun sdkStringMethodsAndOps() {
    assertThat(sdkStringMethodsScore()).isEqualTo(16383 * 10000 + 1230)
    // String.byteAt out-of-bounds (including at `length`, one past the last byte) must trap.
    assertThat(errorOf { "hi".byteAt(2).toInt() }).contains("out of bounds")
    assertThat(errorOf { "hi".substring(1, 5) }).contains("out of bounds")
}

private fun substringUtf8Score(): Int {
    val s1 = "héllo"
    val s2 = "a€b"
    val s3 = "😀x"
    var ok = 0
    if (s1.substring(0, 1) == "h" && s1.substring(1, 3) == "é" && s1.substring(3, 6) == "llo") ok += 1
    if (s1.substring(1) == "éllo" && s1.substring(0, 0) == "" && s1.substring(6, 6) == "") ok += 2
    if (s2.substring(0, 1) == "a" && s2.substring(1, 4) == "€" && s2.substring(4, 5) == "b") ok += 4
    if (s2.substring(1) == "€b" && s3.substring(0, 4) == "😀" && s3.substring(4, 5) == "x") ok += 8
    if (s3.substring(4) == "x") ok += 16
    return ok
}

@Test
fun sdkStringSubstringUtf8() {
    assertThat(substringUtf8Score()).isEqualTo(31)
    assertThat(errorOf { "héllo".substring(2, 4) }).contains("UTF-8 character boundary")
    assertThat(errorOf { "héllo".substring(0, 2) }).contains("UTF-8 character boundary")
    assertThat(errorOf { "héllo".substring(2, 2) }).contains("UTF-8 character boundary")
    assertThat(errorOf { "a€b".substring(2, 4) }).contains("UTF-8 character boundary")
    assertThat(errorOf { "a€b".substring(1, 3) }).contains("UTF-8 character boundary")
    assertThat(errorOf { "😀x".substring(1, 4) }).contains("UTF-8 character boundary")
    assertThat(errorOf { "😀x".substring(0, 3) }).contains("UTF-8 character boundary")
}

private fun stringBuilderScore(): Int {
    val sb = StringBuilder()
    sb.append("nums:")
    sb.append(0)
    sb.append(',')
    sb.append(-2147483648)
    sb.append(',')
    sb.append(-9223372036854775808L)
    sb.append(',')
    sb.append(1234567890123L)
    sb.append(',')
    sb.append(1.5)
    sb.append(',')
    sb.append(true)
    sb.append(',')
    sb.append('€')
    sb.append(0x1F600.toChar())
    val s = sb.toString()
    val want = "nums:0,-2147483648,-9223372036854775808,1234567890123,1.5,true,€\uD83D\uDE00"
    var ok = 0
    if (s == want) ok += 1
    if ((try! parseInt("-42")) == -42) ok += 2
    if ((try! parseLong("9000000000")) == 9000000000L) ok += 4
    if ((try! parseDouble("3.25")) == 3.25) ok += 8
    sb.clear()
    sb.appendLine("line1")
    if (sb.toString() == "line1\n") ok += 16
    return ok
}

@Test
fun sdkStringBuilderAndFormatting() {
    assertThat(stringBuilderScore()).isEqualTo(31)
}

// --- ParseNumbersAndUtf8 ---
private fun pl(s: String): String {
    val v = try parseLong(s) catch {
        is InvalidNumber -> return "invalid"
        is NumberOverflow -> return "overflow"
    }
    return "$v"
}

private fun pi(s: String): String {
    val v = try parseInt(s) catch {
        is InvalidNumber -> return "invalid"
        is NumberOverflow -> return "overflow"
    }
    return "$v"
}

// "ok" when the text parses to `want`.
private fun pd(s: String, want: Double): String {
    val v = try parseDouble(s) catch {
        is InvalidNumber -> return "invalid"
        is NumberOverflow -> return "overflow"
    }
    return if (v == want) "ok" else "got $v"
}

@Test
fun parseNumbersAndUtf8() {
    assertThat(captureOutput {
        for (s in arrayOf("0", "-0", "+5", "-42", "007", "9223372036854775807", "-9223372036854775808",
                          "9223372036854775808", "-9223372036854775809", "99999999999999999999",
                          "", "-", "+", "abc", "12x", " 1", "1 ", "--1", "+-1", "1.5", "99999999999999999999x"))
            println("long '$s': ${pl(s)}")
        for (s in arrayOf("-2147483648", "2147483647", "2147483648", "-2147483649", "9999999999", "99999999999999999999",
                          "", "-", "x", "12x"))
            println("int '$s': ${pi(s)}")
        println(pd("3.25", 3.25))
        println(pd("-0.5", -0.5))
        println(pd("+1.5", 1.5))
        println(pd("42", 42.0))
        println(pd("1e3", 1000.0))
        println(pd("1.5E-2", 0.015))
        println(pd("2.5e+2", 250.0))
        println(pd("1e-400", 0.0))
        println(pd("1e400", 0.0))
        println(pd("-1e400", 0.0))
        println(pd("", 0.0))
        println(pd("-", 0.0))
        println(pd("+", 0.0))
        println(pd("+-1", 0.0))
        println(pd("abc", 0.0))
        println(pd("1.5x", 0.0))
        println(pd(" 1.5", 0.0))
        println(pd("1.5 ", 0.0))
        println((try? parseInt("12")) == 12)
        println((try? parseInt("x")) == null)
        println((try! parseLong("-9223372036854775808")) == -9223372036854775807L - 1L)
        val good = "ok".toByteArray()
        val bad = arrayOf<UByte>(0xC3u, 0x28u)
        println(try! stringFromBytes(good, good.size))
        println(try stringFromBytes(bad, 2) catch { is InvalidUtf8 -> "InvalidUtf8" })
        println((try? stringFromBytes(bad, 2)) == null)
        println(try? stringFromBytes(bad, 2) ?: "fallback")
    }).isEqualTo("""
        long '0': 0
        long '-0': 0
        long '+5': 5
        long '-42': -42
        long '007': 7
        long '9223372036854775807': 9223372036854775807
        long '-9223372036854775808': -9223372036854775808
        long '9223372036854775808': overflow
        long '-9223372036854775809': overflow
        long '99999999999999999999': overflow
        long '': invalid
        long '-': invalid
        long '+': invalid
        long 'abc': invalid
        long '12x': invalid
        long ' 1': invalid
        long '1 ': invalid
        long '--1': invalid
        long '+-1': invalid
        long '1.5': invalid
        long '99999999999999999999x': invalid
        int '-2147483648': -2147483648
        int '2147483647': 2147483647
        int '2147483648': overflow
        int '-2147483649': overflow
        int '9999999999': overflow
        int '99999999999999999999': overflow
        int '': invalid
        int '-': invalid
        int 'x': invalid
        int '12x': invalid
        ok
        ok
        ok
        ok
        ok
        ok
        ok
        ok
        overflow
        overflow
        invalid
        invalid
        invalid
        invalid
        invalid
        invalid
        invalid
        invalid
        true
        true
        true
        ok
        InvalidUtf8
        true
        fallback
        
        """)
}

// HashMap / HashSet with String keys across growth, tombstones, reinsertion and clear.
@Test
fun sdkStringKeyedHashCollections() {
    val m = HashMap<String, Int>()
    val s = HashSet<String>()
    for (i in 0..<1000) {
        assertThat(m.put("key-$i", i)).isEqualTo(null)
        assertThat(s.add("key-$i")).isEqualTo(true)
    }
    assertThat(m.size()).isEqualTo(1000)
    assertThat(s.add("key-7")).isEqualTo(false)
    assertThat(m.put("key-7", 70)).isEqualTo(7)
    for (i in 0..<1000 step 2) {
        assertThat(m.remove("key-$i")).isEqualTo(if (i == 7) 70 else i)
        assertThat(s.remove("key-$i")).isEqualTo(true)
    }
    assertThat(m.size()).isEqualTo(500)
    assertThat(m.remove("key-0")).isEqualTo(null)
    for (i in 0..<1000) {
        val expected: Int? = if (i % 2 == 0) null else if (i == 7) 70 else i
        assertThat(m["key-$i"]).isEqualTo(expected)
        assertThat("key-$i" in s).isEqualTo(i % 2 != 0)
        assertThat(m.containsKey("key-$i")).isEqualTo(i % 2 != 0)
    }
    // Reinsert over the tombstones, then churn so that the table is rebuilt in place.
    for (i in 0..<1000 step 2) m.put("key-$i", -i)
    for (r in 0..<50) {
        for (i in 0..<100) m.put("tmp-$i", r)
        for (i in 0..<100) m.remove("tmp-$i")
    }
    assertThat(m.size()).isEqualTo(1000)
    assertThat(m["key-998"]).isEqualTo(-998)
    assertThat(m.keys().size()).isEqualTo(1000)
    assertThat(m.getOrDefault("absent", 5)).isEqualTo(5)
    m.clear()
    s.clear()
    assertThat(m.size() + s.size()).isEqualTo(0)
    assertThat(m["key-1"]).isEqualTo(null)
    m.put("é€😀", 1)
    assertThat(m["é€😀"]).isEqualTo(1)
}

private class Ticker {
    private var n: Int = 0

    fun next(): Int {
        n++
        return n
    }
}

private fun appended(n: Long): String = StringBuilder().append("<").append(n).append(">").toString()

// The allocation-light paths: number text (also appended straight into a builder), characters of every
// UTF-8 width, substring search and splitting.
@Test
fun sdkStringFastPaths() {
    val numbers = arrayOf<Long>(
        0L, 5L, 9L, 10L, 99L, 100L, 1010L, 1000000L, -1L, -10L, -1000L, 123456789012345678L,
        999999999999999999L, 1000000000000000000L, 1000000000000000001L, 9223372036854775807L,
        -999999999999999999L, -1000000000000000000L, -9223372036854775807L, -9223372036854775808L
    )
    val texts = arrayOf<String>(
        "0", "5", "9", "10", "99", "100", "1010", "1000000", "-1", "-10", "-1000", "123456789012345678",
        "999999999999999999", "1000000000000000000", "1000000000000000001", "9223372036854775807",
        "-999999999999999999", "-1000000000000000000", "-9223372036854775807", "-9223372036854775808"
    )
    for (i in 0..<numbers.size) {
        assertThat(stringOf(numbers[i])).isEqualTo(texts[i])
        assertThat(appended(numbers[i])).isEqualTo("<" + texts[i] + ">")
    }
    assertThat(StringBuilder().append(-7).append(' ').append(7u).append(' ').append(18446744073709551615uL).toString())
        .isEqualTo("-7 7 18446744073709551615")
    assertThat(stringOf('a') + stringOf('é') + stringOf('€') + stringOf(0x1F600.toChar())).isEqualTo("aé€\uD83D\uDE00")
    assertThat(stringOf('é').length).isEqualTo(2)
    assertThat(stringOf('€').length).isEqualTo(3)
    assertThat(stringOf(0x1F600.toChar()).length).isEqualTo(4)

    assertThat("aab aabaab".indexOf("aabaab")).isEqualTo(4)
    assertThat("aab".indexOf("aabaab")).isEqualTo(-1)
    assertThat("abcabc".indexOf("c", 3)).isEqualTo(5)
    assertThat("abcabc".indexOf("abc", 1)).isEqualTo(3)
    assertThat("abc".indexOf("", 3)).isEqualTo(3)
    assertThat("abc".indexOf("", 4)).isEqualTo(-1)
    assertThat("abc".indexOf("abcd")).isEqualTo(-1)
    assertThat("xxabc".indexOf("bc")).isEqualTo(3)

    val a = "α"
    val b = 42
    val c: String? = null
    val d = 'é'
    val e = ""
    assertThat("$a").isEqualTo("α")
    assertThat("$a$b").isEqualTo("α42")
    assertThat("<$a$b>").isEqualTo("<α42>")
    assertThat("x$a-$b-$c").isEqualTo("xα-42-null")
    assertThat("$a$b$c$d").isEqualTo("α42nullé")
    assertThat("1$a 2$b 3$c 4$d 5$e|").isEqualTo("1α 242 3null 4é 5|")
    assertThat("${a}${a}${a}${a}${a}${a}${a}${a}${a}").isEqualTo("ααααααααα")
    assertThat("lit" + "eral $e${e}tail ${e}").isEqualTo("literal tail ")
    val t = Ticker()
    assertThat("${t.next()},${t.next()},${t.next()},${t.next()},${t.next()}").isEqualTo("1,2,3,4,5")

    // String.create: the lambda written out runs in place, a function value is called per byte.
    var len = 3
    var next = 0
    val made = String.create(len) { i ->
        len = 100  // the length was read before the fill
        next++
        (65 + i).toUByte()
    }
    assertThat(made).isEqualTo("ABC")
    assertThat(next).isEqualTo(3)
    val lower: (Int) -> UByte = { i -> (97 + i).toUByte() }
    assertThat(String.create(4, lower)).isEqualTo("abcd")
    assertThat(String.create(0) { i -> 65.toUByte() }).isEqualTo("")

    assertThat("  hé \n".trim()).isEqualTo("hé")
    assertThat("a,,é,".split(',').size()).isEqualTo(4)
    assertThat("a,,é,".split(',')[2]).isEqualTo("é")
    assertThat("a\r\nb\rc\n".lines().size()).isEqualTo(3)
    assertThat(" a  é ".splitWhitespace()[1]).isEqualTo("é")
}
