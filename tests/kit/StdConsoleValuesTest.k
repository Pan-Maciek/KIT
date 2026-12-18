// Tests for kit.console value parsers (std/kit/console/Values.k).

import kit.collection.*
import kit.console.*
import kit.core.*
import kit.test.*

enum class Mode { Fast, Slow }

@Test
fun stringIdentity() {
    assertThat(stringValue("abc")).isEqualTo("abc")
    assertThat(stringValue("")).isEqualTo("")
}

@Test
fun intParses() {
    assertThat(try! intValue("42")).isEqualTo(42)
    assertThat(try! intValue("-7")).isEqualTo(-7)
}

@Test
fun intErrors() {
    val a = try intValue("x") catch {
        is InvalidNumber -> -1
        is NumberOverflow -> -2
    }
    assertThat(a).isEqualTo(-1)
    val b = try intValue("99999999999") catch {
        is InvalidNumber -> -1
        is NumberOverflow -> -2
    }
    assertThat(b).isEqualTo(-2)
    assertThat(try? intValue("") == null).isTrue()
}

@Test
fun longParses() {
    assertThat(try! longValue("5000000000")).isEqualTo(5000000000L)
    assertThat(try? longValue("1.5") == null).isTrue()
    val e = try longValue("99999999999999999999") catch {
        is InvalidNumber -> -1L
        is NumberOverflow -> -2L
    }
    assertThat(e).isEqualTo(-2L)
}

@Test
fun doubleParses() {
    assertThat(try! doubleValue("2.5")).isEqualTo(2.5)
    assertThat(try! doubleValue("-1")).isEqualTo(-1.0)
    assertThat(try? doubleValue("abc") == null).isTrue()
}

@Test
fun pathNonEmpty() {
    assertThat(try! pathValue("src/main.k")).isEqualTo("src/main.k")
    assertThat(try! pathValue("does/not/exist")).isEqualTo("does/not/exist")
    val r = try pathValue("") catch {
        is EmptyPath -> "empty"
    }
    assertThat(r).isEqualTo("empty")
}

@Test
fun boolTrueForms() {
    assertThat(try! boolValue("true")).isTrue()
    assertThat(try! boolValue("TRUE")).isTrue()
    assertThat(try! boolValue("Yes")).isTrue()
    assertThat(try! boolValue("yes")).isTrue()
    assertThat(try! boolValue("1")).isTrue()
}

@Test
fun boolFalseForms() {
    assertThat(try! boolValue("false")).isFalse()
    assertThat(try! boolValue("False")).isFalse()
    assertThat(try! boolValue("NO")).isFalse()
    assertThat(try! boolValue("no")).isFalse()
    assertThat(try! boolValue("0")).isFalse()
}

@Test
fun boolRejectsOthers() {
    var seen = ""
    val r = try boolValue("maybe") catch {
        is InvalidBool -> {
            seen = ex.text
            false
        }
    }
    assertThat(r).isFalse()
    assertThat(seen).isEqualTo("maybe")
    assertThat(try? boolValue("") == null).isTrue()
    assertThat(try? boolValue("2") == null).isTrue()
    assertThat(try? boolValue("yess") == null).isTrue()
}

@Test
fun rangeAccepts() {
    val port = intRange(1, 65535)
    assertThat(try! port("1")).isEqualTo(1)
    assertThat(try! port("8080")).isEqualTo(8080)
    assertThat(try! port("65535")).isEqualTo(65535)
}

@Test
fun rangeRejectsOutOfRange() {
    val port = intRange(1, 65535)
    var seen = ""
    val lo = try port("0") catch {
        is RangeError -> {
            seen = "${ex.text}:${ex.min}:${ex.max}"
            -1
        }
    }
    assertThat(lo).isEqualTo(-1)
    assertThat(seen).isEqualTo("0:1:65535")
    val hi = try port("65536") catch {
        is RangeError -> {
            seen = ex.text
            -1
        }
    }
    assertThat(hi).isEqualTo(-1)
    assertThat(seen).isEqualTo("65536")
}

@Test
fun rangeRejectsNonNumbers() {
    val port = intRange(1, 65535)
    assertThat(try? port("abc") == null).isTrue()
    assertThat(try? port("") == null).isTrue()
    assertThat(try? port("99999999999") == null).isTrue()
    var seen = ""
    val r = try port("abc") catch {
        is RangeError -> {
            seen = ex.text
            -1
        }
    }
    assertThat(r).isEqualTo(-1)
    assertThat(seen).isEqualTo("abc")
}

@Test
fun choiceMaps() {
    val parse = choiceValue(arrayOf("fast", "slow"), arrayOf(Mode.Fast, Mode.Slow))
    assertThat(try! parse("fast") == Mode.Fast).isTrue()
    assertThat(try! parse("slow") == Mode.Slow).isTrue()
}

@Test
fun choiceRejectsUnknown() {
    val parse = choiceValue(arrayOf("a", "b", "c"), arrayOf(1, 2, 3))
    assertThat(try! parse("b")).isEqualTo(2)
    var seen = ""
    val r = try parse("d") catch {
        is InvalidChoice -> {
            seen = ex.text + "|" + describeAllowed(ex)
            -1
        }
    }
    assertThat(r).isEqualTo(-1)
    assertThat(seen).isEqualTo("d|a, b, c")
    // Matching is case-sensitive.
    assertThat(try? parse("A") == null).isTrue()
    assertThat(try? parse("") == null).isTrue()
}

@Test
fun describeMessages() {
    assertThat(describeValueError(InvalidNumber)).isEqualTo("expected a number")
    assertThat(describeValueError(NumberOverflow)).isEqualTo("number out of range")
    assertThat(describeValueError(EmptyPath)).isEqualTo("expected a non-empty path")
    assertThat(describeValueError(InvalidBool("x"))).isEqualTo(
        "expected true, false, yes, no, 1 or 0"
    )
    assertThat(describeValueError(RangeError("0", 1, 65535))).isEqualTo(
        "expected an integer between 1 and 65535"
    )
    assertThat(describeValueError(InvalidChoice("z", arrayOf("a", "b")))).isEqualTo(
        "expected one of: a, b"
    )
    assertThat(describeValueError(InvalidValue("x", "a number of bytes"))).isEqualTo(
        "expected a number of bytes"
    )
}
