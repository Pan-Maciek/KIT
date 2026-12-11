// Fluent assertions for tests, modelled on AssertJ: `assertThat(x).isEqualTo(y)`.
// This is the module `std-test`, visible only to test builds (`kit test`,
// `--with-tests`). A failed assertion panics, which fails the test.
//
// kit has no overloading, so kitc picks `assertThatInt`, `assertThatString`,
// ... from the argument's static type of `assertThat` (compiler/Sema.k).

private fun fail(expected: String, actual: String): Nothing =
    panic("assertion failed: expected " + expected + " but was " + actual)

private fun quoted(s: String?): String = if (s == null) "null" else "\"" + s + "\""

// Any other type: compares with `==`; values cannot be printed (no `toString()`).
class ValueAssert<T>(private val actual: T) {
    fun isEqualTo(expected: T) {
        if (actual != expected) panic("assertion failed: expected equal values")
    }
    fun isNotEqualTo(other: T) {
        if (actual == other) panic("assertion failed: expected different values")
    }
}

fun <T> assertThat(actual: T): ValueAssert<T> = ValueAssert<T>(actual)

class IntAssert(private val actual: Int) {
    fun isEqualTo(expected: Int) {
        if (actual != expected) fail(intToString(expected), intToString(actual))
    }
    fun isNotEqualTo(other: Int) {
        if (actual == other) fail("a value other than " + intToString(other), intToString(actual))
    }
    fun isGreaterThan(other: Int) {
        if (actual <= other) fail("a value greater than " + intToString(other), intToString(actual))
    }
    fun isLessThan(other: Int) {
        if (actual >= other) fail("a value less than " + intToString(other), intToString(actual))
    }
}

fun assertThatInt(actual: Int): IntAssert = IntAssert(actual)

class LongAssert(private val actual: Long) {
    fun isEqualTo(expected: Long) {
        if (actual != expected) fail(longToString(expected), longToString(actual))
    }
    fun isNotEqualTo(other: Long) {
        if (actual == other) fail("a value other than " + longToString(other), longToString(actual))
    }
    fun isGreaterThan(other: Long) {
        if (actual <= other) fail("a value greater than " + longToString(other), longToString(actual))
    }
    fun isLessThan(other: Long) {
        if (actual >= other) fail("a value less than " + longToString(other), longToString(actual))
    }
}

fun assertThatLong(actual: Long): LongAssert = LongAssert(actual)

// `isEqualTo` is exact (`==`).
class DoubleAssert(private val actual: Double) {
    fun isEqualTo(expected: Double) {
        if (actual != expected) fail(doubleToString(expected), doubleToString(actual))
    }
    fun isNotEqualTo(other: Double) {
        if (actual == other) fail("a value other than " + doubleToString(other), doubleToString(actual))
    }
    fun isGreaterThan(other: Double) {
        if (!(actual > other)) fail("a value greater than " + doubleToString(other), doubleToString(actual))
    }
    fun isLessThan(other: Double) {
        if (!(actual < other)) fail("a value less than " + doubleToString(other), doubleToString(actual))
    }
}

fun assertThatDouble(actual: Double): DoubleAssert = DoubleAssert(actual)

class BooleanAssert(private val actual: Boolean) {
    fun isEqualTo(expected: Boolean) {
        if (actual != expected) fail(boolToString(expected), boolToString(actual))
    }
    fun isTrue() {
        isEqualTo(true)
    }
    fun isFalse() {
        isEqualTo(false)
    }
}

fun assertThatBoolean(actual: Boolean): BooleanAssert = BooleanAssert(actual)

class CharAssert(private val actual: Char) {
    fun isEqualTo(expected: Char) {
        if (actual != expected) fail("'" + charToString(expected) + "'", "'" + charToString(actual) + "'")
    }
    fun isNotEqualTo(other: Char) {
        if (actual == other) fail("a value other than '" + charToString(other) + "'", "'" + charToString(actual) + "'")
    }
}

fun assertThatChar(actual: Char): CharAssert = CharAssert(actual)

class StringAssert(private val actual: String?) {
    fun isEqualTo(expected: String?) {
        if (actual != expected) fail(quoted(expected), quoted(actual))
    }
    fun isNotEqualTo(other: String?) {
        if (actual == other) fail("a value other than " + quoted(other), quoted(actual))
    }
    fun isNull() {
        if (actual != null) fail("null", quoted(actual))
    }
    fun isNotNull() {
        if (actual == null) fail("a non-null string", "null")
    }
    fun isEmpty() {
        val s = actual
        if (s == null || !s.isEmpty()) fail(quoted(""), quoted(actual))
    }
    fun contains(part: String) {
        val s = actual
        if (s == null || !s.contains(part)) fail("a string containing " + quoted(part), quoted(actual))
    }
    fun startsWith(prefix: String) {
        val s = actual
        if (s == null || !s.startsWith(prefix)) fail("a string starting with " + quoted(prefix), quoted(actual))
    }
    fun endsWith(suffix: String) {
        val s = actual
        if (s == null || !s.endsWith(suffix)) fail("a string ending with " + quoted(suffix), quoted(actual))
    }
}

fun assertThatString(actual: String?): StringAssert = StringAssert(actual)
