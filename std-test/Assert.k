// Fluent assertions for tests, modelled on AssertJ: `assertThat(x).isEqualTo(y)`.
// This is the module `std-test`, visible only to test builds (`kit test`,
// `--with-tests`). A failed assertion panics, which fails the test.
//
// `assertThat` is overloaded by the argument's type; every result is an `Assert`.

interface Assert<T> {
    fun isEqualTo(expected: T)
    fun isNotEqualTo(other: T)
}

private fun fail(expected: String, actual: String): Nothing =
    panic("assertion failed: expected " + expected + " but was " + actual)

private fun quoted(s: String?): String = if (s == null) "null" else "\"" + s + "\""

// Any other type: compares with `==`; values cannot be printed (no `toString()`).
class ValueAssert<T>(private val actual: T) : Assert<T> {
    override fun isEqualTo(expected: T) {
        if (actual != expected) panic("assertion failed: expected equal values")
    }
    override fun isNotEqualTo(other: T) {
        if (actual == other) panic("assertion failed: expected different values")
    }
}

fun <T> assertThat(actual: T): ValueAssert<T> = ValueAssert<T>(actual)

class IntAssert(private val actual: Int) : Assert<Int> {
    override fun isEqualTo(expected: Int) {
        if (actual != expected) fail(stringOf(expected), stringOf(actual))
    }
    override fun isNotEqualTo(other: Int) {
        if (actual == other) fail("a value other than " + stringOf(other), stringOf(actual))
    }
    fun isGreaterThan(other: Int) {
        if (actual <= other) fail("a value greater than " + stringOf(other), stringOf(actual))
    }
    fun isLessThan(other: Int) {
        if (actual >= other) fail("a value less than " + stringOf(other), stringOf(actual))
    }
}

fun assertThat(actual: Int): IntAssert = IntAssert(actual)

class LongAssert(private val actual: Long) : Assert<Long> {
    override fun isEqualTo(expected: Long) {
        if (actual != expected) fail(stringOf(expected), stringOf(actual))
    }
    override fun isNotEqualTo(other: Long) {
        if (actual == other) fail("a value other than " + stringOf(other), stringOf(actual))
    }
    fun isGreaterThan(other: Long) {
        if (actual <= other) fail("a value greater than " + stringOf(other), stringOf(actual))
    }
    fun isLessThan(other: Long) {
        if (actual >= other) fail("a value less than " + stringOf(other), stringOf(actual))
    }
}

fun assertThat(actual: Long): LongAssert = LongAssert(actual)

class UIntAssert(private val actual: UInt) : Assert<UInt> {
    override fun isEqualTo(expected: UInt) {
        if (actual != expected) fail(stringOf(expected), stringOf(actual))
    }
    override fun isNotEqualTo(other: UInt) {
        if (actual == other) fail("a value other than " + stringOf(other), stringOf(actual))
    }
    fun isGreaterThan(other: UInt) {
        if (actual <= other) fail("a value greater than " + stringOf(other), stringOf(actual))
    }
    fun isLessThan(other: UInt) {
        if (actual >= other) fail("a value less than " + stringOf(other), stringOf(actual))
    }
}

fun assertThat(actual: UInt): UIntAssert = UIntAssert(actual)

class ULongAssert(private val actual: ULong) : Assert<ULong> {
    override fun isEqualTo(expected: ULong) {
        if (actual != expected) fail(stringOf(expected), stringOf(actual))
    }
    override fun isNotEqualTo(other: ULong) {
        if (actual == other) fail("a value other than " + stringOf(other), stringOf(actual))
    }
    fun isGreaterThan(other: ULong) {
        if (actual <= other) fail("a value greater than " + stringOf(other), stringOf(actual))
    }
    fun isLessThan(other: ULong) {
        if (actual >= other) fail("a value less than " + stringOf(other), stringOf(actual))
    }
}

fun assertThat(actual: ULong): ULongAssert = ULongAssert(actual)

// `isEqualTo` is exact (`==`).
class DoubleAssert(private val actual: Double) : Assert<Double> {
    override fun isEqualTo(expected: Double) {
        if (actual != expected) fail(stringOf(expected), stringOf(actual))
    }
    override fun isNotEqualTo(other: Double) {
        if (actual == other) fail("a value other than " + stringOf(other), stringOf(actual))
    }
    fun isGreaterThan(other: Double) {
        if (!(actual > other)) fail("a value greater than " + stringOf(other), stringOf(actual))
    }
    fun isLessThan(other: Double) {
        if (!(actual < other)) fail("a value less than " + stringOf(other), stringOf(actual))
    }
}

fun assertThat(actual: Double): DoubleAssert = DoubleAssert(actual)

class BooleanAssert(private val actual: Boolean) : Assert<Boolean> {
    override fun isEqualTo(expected: Boolean) {
        if (actual != expected) fail(stringOf(expected), stringOf(actual))
    }
    override fun isNotEqualTo(other: Boolean) {
        if (actual == other) fail("a value other than " + stringOf(other), stringOf(actual))
    }
    fun isTrue() {
        isEqualTo(true)
    }
    fun isFalse() {
        isEqualTo(false)
    }
}

fun assertThat(actual: Boolean): BooleanAssert = BooleanAssert(actual)

class CharAssert(private val actual: Char) : Assert<Char> {
    override fun isEqualTo(expected: Char) {
        if (actual != expected) fail("'" + stringOf(expected) + "'", "'" + stringOf(actual) + "'")
    }
    override fun isNotEqualTo(other: Char) {
        if (actual == other) fail("a value other than '" + stringOf(other) + "'", "'" + stringOf(actual) + "'")
    }
}

fun assertThat(actual: Char): CharAssert = CharAssert(actual)

class StringAssert(private val actual: String?) : Assert<String?> {
    override fun isEqualTo(expected: String?) {
        if (actual != expected) fail(quoted(expected), quoted(actual))
    }
    override fun isNotEqualTo(other: String?) {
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

fun assertThat(actual: String?): StringAssert = StringAssert(actual)
