// Fluent assertions for tests, modelled on AssertJ: `assertThat(x).isEqualTo(y)`.
// This is the module `std-test`, visible only to test builds (`kit test`,
// `--with-tests`). A failed assertion panics, which fails the test.
//
// `assertThat` is overloaded by the argument's type; every result is an `Assert`
// (a `Result` gets a `ResultAssert`). `assertThrows` runs a body that must throw.

interface Assert<T> {
    fun isEqualTo(expected: T)
    fun isNotEqualTo(other: T)
}

private fun failExpected(expected: String, actual: String): Nothing =
    panic("assertion failed: expected " + expected + " but was " + actual)

fun fail(message: String): Nothing = panic("assertion failed: " + message)

fun assertTrue(condition: Boolean, message: String) {
    if (!condition) fail(message)
}

fun assertFalse(condition: Boolean, message: String) {
    if (condition) fail(message)
}

fun assertNull(actual: Any?) {
    if (actual != null) failExpected("null", "non-null")
}

fun assertNotNull(actual: Any?) {
    if (actual == null) failExpected("non-null", "null")
}

fun assertSame(actual: Any, expected: Any) {
    if (!(actual === expected)) fail("expected same object identity")
}

fun assertNotSame(actual: Any, other: Any) {
    if (actual === other) fail("expected different object identities")
}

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

class ByteAssert(private val actual: Byte) : Assert<Byte> {
    override fun isEqualTo(expected: Byte) {
        if (actual != expected) failExpected(stringOf(expected), stringOf(actual))
    }
    override fun isNotEqualTo(other: Byte) {
        if (actual == other) failExpected("a value other than " + stringOf(other), stringOf(actual))
    }
    fun isGreaterThan(other: Byte) {
        if (actual <= other) failExpected("a value greater than " + stringOf(other), stringOf(actual))
    }
    fun isGreaterThanOrEqualTo(other: Byte) {
        if (actual < other) failExpected("a value >= " + stringOf(other), stringOf(actual))
    }
    fun isLessThan(other: Byte) {
        if (actual >= other) failExpected("a value less than " + stringOf(other), stringOf(actual))
    }
    fun isLessThanOrEqualTo(other: Byte) {
        if (actual > other) failExpected("a value <= " + stringOf(other), stringOf(actual))
    }
    fun isZero() = isEqualTo(0.toByte())
}

fun assertThat(actual: Byte): ByteAssert = ByteAssert(actual)

class UByteAssert(private val actual: UByte) : Assert<UByte> {
    override fun isEqualTo(expected: UByte) {
        if (actual != expected) failExpected(stringOf(expected), stringOf(actual))
    }
    override fun isNotEqualTo(other: UByte) {
        if (actual == other) failExpected("a value other than " + stringOf(other), stringOf(actual))
    }
    fun isGreaterThan(other: UByte) {
        if (actual <= other) failExpected("a value greater than " + stringOf(other), stringOf(actual))
    }
    fun isGreaterThanOrEqualTo(other: UByte) {
        if (actual < other) failExpected("a value >= " + stringOf(other), stringOf(actual))
    }
    fun isLessThan(other: UByte) {
        if (actual >= other) failExpected("a value less than " + stringOf(other), stringOf(actual))
    }
    fun isLessThanOrEqualTo(other: UByte) {
        if (actual > other) failExpected("a value <= " + stringOf(other), stringOf(actual))
    }
    fun isZero() = isEqualTo(0.toUByte())
}

fun assertThat(actual: UByte): UByteAssert = UByteAssert(actual)

class ShortAssert(private val actual: Short) : Assert<Short> {
    override fun isEqualTo(expected: Short) {
        if (actual != expected) failExpected(stringOf(expected), stringOf(actual))
    }
    override fun isNotEqualTo(other: Short) {
        if (actual == other) failExpected("a value other than " + stringOf(other), stringOf(actual))
    }
    fun isGreaterThan(other: Short) {
        if (actual <= other) failExpected("a value greater than " + stringOf(other), stringOf(actual))
    }
    fun isGreaterThanOrEqualTo(other: Short) {
        if (actual < other) failExpected("a value >= " + stringOf(other), stringOf(actual))
    }
    fun isLessThan(other: Short) {
        if (actual >= other) failExpected("a value less than " + stringOf(other), stringOf(actual))
    }
    fun isLessThanOrEqualTo(other: Short) {
        if (actual > other) failExpected("a value <= " + stringOf(other), stringOf(actual))
    }
    fun isZero() = isEqualTo(0.toShort())
}

fun assertThat(actual: Short): ShortAssert = ShortAssert(actual)

class UShortAssert(private val actual: UShort) : Assert<UShort> {
    override fun isEqualTo(expected: UShort) {
        if (actual != expected) failExpected(stringOf(expected), stringOf(actual))
    }
    override fun isNotEqualTo(other: UShort) {
        if (actual == other) failExpected("a value other than " + stringOf(other), stringOf(actual))
    }
    fun isGreaterThan(other: UShort) {
        if (actual <= other) failExpected("a value greater than " + stringOf(other), stringOf(actual))
    }
    fun isGreaterThanOrEqualTo(other: UShort) {
        if (actual < other) failExpected("a value >= " + stringOf(other), stringOf(actual))
    }
    fun isLessThan(other: UShort) {
        if (actual >= other) failExpected("a value less than " + stringOf(other), stringOf(actual))
    }
    fun isLessThanOrEqualTo(other: UShort) {
        if (actual > other) failExpected("a value <= " + stringOf(other), stringOf(actual))
    }
    fun isZero() = isEqualTo(0.toUShort())
}

fun assertThat(actual: UShort): UShortAssert = UShortAssert(actual)

class IntAssert(private val actual: Int) : Assert<Int> {
    override fun isEqualTo(expected: Int) {
        if (actual != expected) failExpected(stringOf(expected), stringOf(actual))
    }
    override fun isNotEqualTo(other: Int) {
        if (actual == other) failExpected("a value other than " + stringOf(other), stringOf(actual))
    }
    fun isGreaterThan(other: Int) {
        if (actual <= other) failExpected("a value greater than " + stringOf(other), stringOf(actual))
    }
    fun isGreaterThanOrEqualTo(other: Int) {
        if (actual < other) failExpected("a value >= " + stringOf(other), stringOf(actual))
    }
    fun isLessThan(other: Int) {
        if (actual >= other) failExpected("a value less than " + stringOf(other), stringOf(actual))
    }
    fun isLessThanOrEqualTo(other: Int) {
        if (actual > other) failExpected("a value <= " + stringOf(other), stringOf(actual))
    }
    fun isZero() = isEqualTo(0)
}

fun assertThat(actual: Int): IntAssert = IntAssert(actual)

class LongAssert(private val actual: Long) : Assert<Long> {
    override fun isEqualTo(expected: Long) {
        if (actual != expected) failExpected(stringOf(expected), stringOf(actual))
    }
    override fun isNotEqualTo(other: Long) {
        if (actual == other) failExpected("a value other than " + stringOf(other), stringOf(actual))
    }
    fun isGreaterThan(other: Long) {
        if (actual <= other) failExpected("a value greater than " + stringOf(other), stringOf(actual))
    }
    fun isGreaterThanOrEqualTo(other: Long) {
        if (actual < other) failExpected("a value >= " + stringOf(other), stringOf(actual))
    }
    fun isLessThan(other: Long) {
        if (actual >= other) failExpected("a value less than " + stringOf(other), stringOf(actual))
    }
    fun isLessThanOrEqualTo(other: Long) {
        if (actual > other) failExpected("a value <= " + stringOf(other), stringOf(actual))
    }
    fun isZero() = isEqualTo(0L)
}

fun assertThat(actual: Long): LongAssert = LongAssert(actual)

class UIntAssert(private val actual: UInt) : Assert<UInt> {
    override fun isEqualTo(expected: UInt) {
        if (actual != expected) failExpected(stringOf(expected), stringOf(actual))
    }
    override fun isNotEqualTo(other: UInt) {
        if (actual == other) failExpected("a value other than " + stringOf(other), stringOf(actual))
    }
    fun isGreaterThan(other: UInt) {
        if (actual <= other) failExpected("a value greater than " + stringOf(other), stringOf(actual))
    }
    fun isGreaterThanOrEqualTo(other: UInt) {
        if (actual < other) failExpected("a value >= " + stringOf(other), stringOf(actual))
    }
    fun isLessThan(other: UInt) {
        if (actual >= other) failExpected("a value less than " + stringOf(other), stringOf(actual))
    }
    fun isLessThanOrEqualTo(other: UInt) {
        if (actual > other) failExpected("a value <= " + stringOf(other), stringOf(actual))
    }
    fun isZero() = isEqualTo(0u)
}

fun assertThat(actual: UInt): UIntAssert = UIntAssert(actual)

class ULongAssert(private val actual: ULong) : Assert<ULong> {
    override fun isEqualTo(expected: ULong) {
        if (actual != expected) failExpected(stringOf(expected), stringOf(actual))
    }
    override fun isNotEqualTo(other: ULong) {
        if (actual == other) failExpected("a value other than " + stringOf(other), stringOf(actual))
    }
    fun isGreaterThan(other: ULong) {
        if (actual <= other) failExpected("a value greater than " + stringOf(other), stringOf(actual))
    }
    fun isGreaterThanOrEqualTo(other: ULong) {
        if (actual < other) failExpected("a value >= " + stringOf(other), stringOf(actual))
    }
    fun isLessThan(other: ULong) {
        if (actual >= other) failExpected("a value less than " + stringOf(other), stringOf(actual))
    }
    fun isLessThanOrEqualTo(other: ULong) {
        if (actual > other) failExpected("a value <= " + stringOf(other), stringOf(actual))
    }
    fun isZero() = isEqualTo(0uL)
}

fun assertThat(actual: ULong): ULongAssert = ULongAssert(actual)

// `isEqualTo` is exact (`==`).
class DoubleAssert(private val actual: Double) : Assert<Double> {
    override fun isEqualTo(expected: Double) {
        if (actual != expected) failExpected(stringOf(expected), stringOf(actual))
    }
    override fun isNotEqualTo(other: Double) {
        if (actual == other) failExpected("a value other than " + stringOf(other), stringOf(actual))
    }
    fun isGreaterThan(other: Double) {
        if (!(actual > other)) failExpected("a value greater than " + stringOf(other), stringOf(actual))
    }
    fun isGreaterThanOrEqualTo(other: Double) {
        if (!(actual >= other)) failExpected("a value >= " + stringOf(other), stringOf(actual))
    }
    fun isLessThan(other: Double) {
        if (!(actual < other)) failExpected("a value less than " + stringOf(other), stringOf(actual))
    }
    fun isLessThanOrEqualTo(other: Double) {
        if (!(actual <= other)) failExpected("a value <= " + stringOf(other), stringOf(actual))
    }
    fun isCloseTo(expected: Double, tolerance: Double) {
        if (tolerance < 0.0 || tolerance != tolerance) failExpected("non-negative tolerance", stringOf(tolerance))
        val diff = actual - expected
        val absDiff = if (diff < 0.0) -diff else diff
        if (!(absDiff <= tolerance)) failExpected(stringOf(expected) + " +/- " + stringOf(tolerance), stringOf(actual))
    }
    fun isNaN() {
        if (actual == actual) failExpected("NaN", stringOf(actual))
    }
    fun isInfinite() {
        if (actual != actual || (actual - actual) == 0.0) failExpected("Infinity", stringOf(actual))
    }
    fun isFinite() {
        if (actual != actual || (actual - actual) != 0.0) failExpected("a finite Double", stringOf(actual))
    }
    fun isEqualBits(expected: Double) {
        val gotBits = doubleToBits(actual)
        val wantBits = doubleToBits(expected)
        if (gotBits != wantBits) failExpected(stringOf(expected) + " (bits " + stringOf(wantBits) + ")", stringOf(actual) + " (bits " + stringOf(gotBits) + ")")
    }
}

fun assertThat(actual: Double): DoubleAssert = DoubleAssert(actual)

class BooleanAssert(private val actual: Boolean) : Assert<Boolean> {
    override fun isEqualTo(expected: Boolean) {
        if (actual != expected) failExpected(stringOf(expected), stringOf(actual))
    }
    override fun isNotEqualTo(other: Boolean) {
        if (actual == other) failExpected("a value other than " + stringOf(other), stringOf(actual))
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
        if (actual != expected) failExpected("'" + stringOf(expected) + "'", "'" + stringOf(actual) + "'")
    }
    override fun isNotEqualTo(other: Char) {
        if (actual == other) failExpected("a value other than '" + stringOf(other) + "'", "'" + stringOf(actual) + "'")
    }
}

fun assertThat(actual: Char): CharAssert = CharAssert(actual)

class StringAssert(private val actual: String?) : Assert<String?> {
    override fun isEqualTo(expected: String?) {
        if (actual != expected) failExpected(quoted(expected), quoted(actual))
    }
    override fun isNotEqualTo(other: String?) {
        if (actual == other) failExpected("a value other than " + quoted(other), quoted(actual))
    }
    fun isNull() {
        if (actual != null) failExpected("null", quoted(actual))
    }
    fun isNotNull() {
        if (actual == null) failExpected("a non-null string", "null")
    }
    fun isEmpty() {
        val s = actual
        if (s == null || !s.isEmpty()) failExpected(quoted(""), quoted(actual))
    }
    fun isNotEmpty() {
        val s = actual
        if (s == null || s.isEmpty()) failExpected("a non-empty string", quoted(actual))
    }
    fun hasLength(expected: Int) {
        val s = actual
        if (s == null) failExpected("string of length " + stringOf(expected), "null")
        else if (s.length != expected) failExpected("string of length " + stringOf(expected), "length " + stringOf(s.length) + " (" + quoted(s) + ")")
    }
    fun contains(part: String) {
        val s = actual
        if (s == null || !s.contains(part)) failExpected("a string containing " + quoted(part), quoted(actual))
    }
    fun startsWith(prefix: String) {
        val s = actual
        if (s == null || !s.startsWith(prefix)) failExpected("a string starting with " + quoted(prefix), quoted(actual))
    }
    fun endsWith(suffix: String) {
        val s = actual
        if (s == null || !s.endsWith(suffix)) failExpected("a string ending with " + quoted(suffix), quoted(actual))
    }
}

fun assertThat(actual: String?): StringAssert = StringAssert(actual)

class ListAssert<T>(private val actual: List<T>) : Assert<List<T>> {
    override fun isEqualTo(expected: List<T>) {
        if (actual.size() != expected.size()) {
            failExpected("list of size " + stringOf(expected.size()), "size " + stringOf(actual.size()))
        }
        for (i in 0 until actual.size()) {
            if (actual.get(i) != expected.get(i)) fail("list elements differ at index " + stringOf(i))
        }
    }
    override fun isNotEqualTo(other: List<T>) {
        if (actual == other) fail("expected lists not to be equal")
    }
    fun hasSize(expected: Int) {
        if (actual.size() != expected) failExpected("size " + stringOf(expected), "size " + stringOf(actual.size()))
    }
    fun isEmpty() {
        if (!actual.isEmpty()) failExpected("empty list", "list of size " + stringOf(actual.size()))
    }
    fun isNotEmpty() {
        if (actual.isEmpty()) failExpected("non-empty list", "empty list")
    }
    fun contains(element: T) {
        if (!actual.contains(element)) fail("expected list to contain element")
    }
    fun doesNotContain(element: T) {
        if (actual.contains(element)) fail("expected list not to contain element")
    }
}

fun <T> assertThat(actual: List<T>): ListAssert<T> = ListAssert<T>(actual)

class ArrayAssert<T>(private val actual: ReadOnlyArray<T>) : Assert<ReadOnlyArray<T>> {
    override fun isEqualTo(expected: ReadOnlyArray<T>) {
        if (actual.size != expected.size) {
            failExpected("array of size " + stringOf(expected.size), "size " + stringOf(actual.size))
        }
        for (i in 0 until actual.size) {
            if (actual[i] != expected[i]) fail("array elements differ at index " + stringOf(i))
        }
    }
    override fun isNotEqualTo(other: ReadOnlyArray<T>) {
        if (actual.size != other.size) return
        for (i in 0 until actual.size) {
            if (actual[i] != other[i]) return
        }
        fail("expected arrays not to be equal")
    }
    fun hasSize(expected: Int) {
        if (actual.size != expected) failExpected("size " + stringOf(expected), "size " + stringOf(actual.size))
    }
    fun isEmpty() {
        if (actual.size != 0) failExpected("empty array", "array of size " + stringOf(actual.size))
    }
    fun isNotEmpty() {
        if (actual.size == 0) failExpected("non-empty array", "empty array")
    }
    fun contains(element: T) {
        for (i in 0 until actual.size) {
            if (actual[i] == element) return
        }
        fail("expected array to contain element")
    }
    fun doesNotContain(element: T) {
        for (i in 0 until actual.size) {
            if (actual[i] == element) fail("expected array not to contain element")
        }
    }
}

fun <T> assertThat(actual: ReadOnlyArray<T>): ArrayAssert<T> = ArrayAssert<T>(actual)

// A `Result`: `assertThat(resultOf { try f() }).hasValue(1)`. `isOk` and `isError`
// hand back the value or the error so the test can look at it.
class ResultAssert<T, error E>(private val actual: Result<T, E>) : Assert<Result<T, E>> {
    override fun isEqualTo(expected: Result<T, E>) {
        if (actual != expected) fail("expected equal results")
    }
    override fun isNotEqualTo(other: Result<T, E>) {
        if (actual == other) fail("expected different results")
    }
    fun isOk(): T = try actual.unwrap() catch { else -> fail("expected a successful result but it failed") }
    fun isError(): E = actual.errorOrNull() ?: fail("expected a failed result but it succeeded")
    fun hasValue(expected: T) {
        if (isOk() != expected) fail("expected the result to hold a different value")
    }
    fun hasError(expected: E) {
        if (isError() != expected) fail("expected the result to fail with a different error")
    }
}

fun <T, error E> assertThat(actual: Result<T, E>): ResultAssert<T, E> = ResultAssert<T, E>(actual)

// Runs `body`, which must throw, and returns what it threw.
fun assertThrows(body: () -> Unit): Exception {
    try {
        body()
    } catch (e: Exception) {
        return e
    }
    fail("expected an exception, but none was thrown")
}
