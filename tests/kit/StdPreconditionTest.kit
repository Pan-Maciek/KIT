// Self-tests for IllegalArgumentException, require/check, and the std functions that
// raise exceptions instead of stopping the program.

import kit.core.*
import kit.io.*
import kit.test.*

private fun describe(body: () -> Unit): String {
    try {
        body()
    } catch (e: IllegalArgumentException) {
        return "argument: " + e.message
    } catch (e: IllegalStateException) {
        return "state: " + e.message
    } catch (e: IndexOutOfBoundsException) {
        return "index: " + e.message
    }
    return "ok"
}

@Test
fun requireThrowsIllegalArgument() {
    require(1 < 2)
    require(true, "never")
    assertThat(describe { require(1 > 2) }).isEqualTo("argument: failed requirement")
    assertThat(describe { require(false, "bad input") }).isEqualTo("argument: bad input")
    val e = assertThrows { require(false, "x") }
    assertTrue(e is IllegalArgumentException, "require throws IllegalArgumentException")
    assertFalse(e is IllegalStateException, "and not IllegalStateException")
}

@Test
fun checkThrowsIllegalState() {
    check(1 < 2)
    check(true, "never")
    assertThat(describe { check(1 > 2) }).isEqualTo("state: check failed")
    assertThat(describe { check(false, "not ready") }).isEqualTo("state: not ready")
    val e = assertThrows { check(false) }
    assertTrue(e is IllegalStateException, "check throws IllegalStateException")
}

@Test
fun substringOffUtf8BoundaryThrows() {
    val s = "héllo"
    assertThat(s.substring(1, 3)).isEqualTo("é")
    val msg = "argument: substring index is not on a UTF-8 character boundary"
    assertThat(describe { s.substring(2, 4) }).isEqualTo(msg)
    assertThat(describe { s.substring(0, 2) }).isEqualTo(msg)
    assertThat(describe { "a€b".substring(1, 3) }).isEqualTo(msg)
    assertThat(describe { "😀x".substring(0, 3) }).isEqualTo(msg)
    val e = assertThrows { s.substring(2) }
    assertTrue(e is IllegalArgumentException, "a mid-character start is an argument error")
    assertThat(describe { s.substring(1, 9) }).isEqualTo("index: range [1, 9) out of bounds for length 6")
}

@Test
fun copyOfRangeChecksItsRange() {
    val bytes = "abcd".toByteArray()
    assertThat(copyOfRange(bytes, 1, 3).size).isEqualTo(2)
    assertThat(copyOfRange(bytes, 4, 4).size).isEqualTo(0)
    assertThat(copyOfRange(bytes, 0, bytes.size).size).isEqualTo(bytes.size)
    val bad = "index: range [2, 9) out of bounds for length " + stringOf(bytes.size)
    assertThat(describe { copyOfRange(bytes, 2, 9) }).isEqualTo(bad)
    assertThat(describe { copyOfRange(bytes, -1, 2) }).isEqualTo("index: range [-1, 2) out of bounds for length " + stringOf(bytes.size))
    assertThat(describe { copyOfRange(bytes, 3, 2) }).isEqualTo("index: range [3, 2) out of bounds for length " + stringOf(bytes.size))
    val e = assertThrows { copyOfRange(bytes, 0, 100) }
    assertTrue(e is IndexOutOfBoundsException, "a bad range is IndexOutOfBoundsException")
}
