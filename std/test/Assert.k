package kit.test

import kit.collection.*
import kit.core.*

// Fluent assertions for tests, modelled on AssertJ: `assertThat(x).isEqualTo(y)`.
// This is the module `std-test` (sources under `std/test/`), visible only to
// test builds (`kit test`, `--with-tests`). A failed assertion panics, which
// fails the test.
//
// `assertThat` is overloaded by the argument's type; every result is an `Assert`
// (a `Result` gets a `ResultAssert`). `assertThrows` runs a body that must throw.

/// A fluent assertion on a value of type `T`.
trait Assert<T> {
    /// Asserts that the value equals `expected`.
    fun isEqualTo(expected: T)
    /// Asserts that the value does not equal `other`.
    fun isNotEqualTo(other: T)
}

private fun failExpected(expected: String, actual: String): Nothing =
    panic("assertion failed: expected " + expected + " but was " + actual)

/// Fails the current test with `message`.
fun fail(message: String): Nothing = panic("assertion failed: " + message)

/// Asserts that `condition` is true, with `message` on failure.
fun assertTrue(condition: Boolean, message: String) {
    if (!condition) fail(message)
}

/// Asserts that `condition` is false, with `message` on failure.
fun assertFalse(condition: Boolean, message: String) {
    if (condition) fail(message)
}

/// Asserts that `actual` is null.
fun assertNull(actual: Any?) {
    if (actual != null) failExpected("null", "non-null")
}

/// Asserts that `actual` is not null.
fun assertNotNull(actual: Any?) {
    if (actual == null) failExpected("non-null", "null")
}

/// Asserts that `actual` and `expected` are the same object.
fun assertSame(actual: Any, expected: Any) {
    if (!(actual === expected)) fail("expected same object identity")
}

/// Asserts that `actual` and `other` are not the same object.
fun assertNotSame(actual: Any, other: Any) {
    if (actual === other) fail("expected different object identities")
}

private fun quoted(s: String?): String = if (s == null) "null" else "\"" + s + "\""

// Any other type: compares with `==`; values cannot be printed (no `toString()`).
/// Assertions for values compared with `==`.
class ValueAssert<T>(private val actual: T) : Assert<T> {
    /// Asserts that the value equals `expected`.
    override fun isEqualTo(expected: T) {
        if (actual != expected) panic("assertion failed: expected equal values")
    }
    /// Asserts that the value does not equal `other`.
    override fun isNotEqualTo(other: T) {
        if (actual == other) panic("assertion failed: expected different values")
    }
}

/// Wraps a value for assertions.
fun <T> assertThat(actual: T): ValueAssert<T> = ValueAssert<T>(actual)

/// Assertions for `Byte` values.
class ByteAssert(private val actual: Byte) : Assert<Byte> {
    /// Asserts that the value equals `expected`.
    override fun isEqualTo(expected: Byte) {
        if (actual != expected) failExpected(stringOf(expected), stringOf(actual))
    }
    /// Asserts that the value does not equal `other`.
    override fun isNotEqualTo(other: Byte) {
        if (actual == other) failExpected("a value other than " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is greater than `other`.
    fun isGreaterThan(other: Byte) {
        if (actual <= other)
            failExpected("a value greater than " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is at least `other`.
    fun isGreaterThanOrEqualTo(other: Byte) {
        if (actual < other) failExpected("a value >= " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is less than `other`.
    fun isLessThan(other: Byte) {
        if (actual >= other) failExpected("a value less than " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is at most `other`.
    fun isLessThanOrEqualTo(other: Byte) {
        if (actual > other) failExpected("a value <= " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the numeric value is zero.
    fun isZero() = isEqualTo(0.toByte())
}

/// Wraps a `Byte` for assertions.
fun assertThat(actual: Byte): ByteAssert = ByteAssert(actual)

/// Assertions for `UByte` values.
class UByteAssert(private val actual: UByte) : Assert<UByte> {
    /// Asserts that the value equals `expected`.
    override fun isEqualTo(expected: UByte) {
        if (actual != expected) failExpected(stringOf(expected), stringOf(actual))
    }
    /// Asserts that the value does not equal `other`.
    override fun isNotEqualTo(other: UByte) {
        if (actual == other) failExpected("a value other than " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is greater than `other`.
    fun isGreaterThan(other: UByte) {
        if (actual <= other)
            failExpected("a value greater than " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is at least `other`.
    fun isGreaterThanOrEqualTo(other: UByte) {
        if (actual < other) failExpected("a value >= " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is less than `other`.
    fun isLessThan(other: UByte) {
        if (actual >= other) failExpected("a value less than " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is at most `other`.
    fun isLessThanOrEqualTo(other: UByte) {
        if (actual > other) failExpected("a value <= " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the numeric value is zero.
    fun isZero() = isEqualTo(0.toUByte())
}

/// Wraps a `UByte` for assertions.
fun assertThat(actual: UByte): UByteAssert = UByteAssert(actual)

/// Assertions for `Short` values.
class ShortAssert(private val actual: Short) : Assert<Short> {
    /// Asserts that the value equals `expected`.
    override fun isEqualTo(expected: Short) {
        if (actual != expected) failExpected(stringOf(expected), stringOf(actual))
    }
    /// Asserts that the value does not equal `other`.
    override fun isNotEqualTo(other: Short) {
        if (actual == other) failExpected("a value other than " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is greater than `other`.
    fun isGreaterThan(other: Short) {
        if (actual <= other)
            failExpected("a value greater than " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is at least `other`.
    fun isGreaterThanOrEqualTo(other: Short) {
        if (actual < other) failExpected("a value >= " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is less than `other`.
    fun isLessThan(other: Short) {
        if (actual >= other) failExpected("a value less than " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is at most `other`.
    fun isLessThanOrEqualTo(other: Short) {
        if (actual > other) failExpected("a value <= " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the numeric value is zero.
    fun isZero() = isEqualTo(0.toShort())
}

/// Wraps a `Short` for assertions.
fun assertThat(actual: Short): ShortAssert = ShortAssert(actual)

/// Assertions for `UShort` values.
class UShortAssert(private val actual: UShort) : Assert<UShort> {
    /// Asserts that the value equals `expected`.
    override fun isEqualTo(expected: UShort) {
        if (actual != expected) failExpected(stringOf(expected), stringOf(actual))
    }
    /// Asserts that the value does not equal `other`.
    override fun isNotEqualTo(other: UShort) {
        if (actual == other) failExpected("a value other than " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is greater than `other`.
    fun isGreaterThan(other: UShort) {
        if (actual <= other)
            failExpected("a value greater than " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is at least `other`.
    fun isGreaterThanOrEqualTo(other: UShort) {
        if (actual < other) failExpected("a value >= " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is less than `other`.
    fun isLessThan(other: UShort) {
        if (actual >= other) failExpected("a value less than " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is at most `other`.
    fun isLessThanOrEqualTo(other: UShort) {
        if (actual > other) failExpected("a value <= " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the numeric value is zero.
    fun isZero() = isEqualTo(0.toUShort())
}

/// Wraps a `UShort` for assertions.
fun assertThat(actual: UShort): UShortAssert = UShortAssert(actual)

/// Assertions for `Int` values.
class IntAssert(private val actual: Int) : Assert<Int> {
    /// Asserts that the value equals `expected`.
    override fun isEqualTo(expected: Int) {
        if (actual != expected) failExpected(stringOf(expected), stringOf(actual))
    }
    /// Asserts that the value does not equal `other`.
    override fun isNotEqualTo(other: Int) {
        if (actual == other) failExpected("a value other than " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is greater than `other`.
    fun isGreaterThan(other: Int) {
        if (actual <= other)
            failExpected("a value greater than " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is at least `other`.
    fun isGreaterThanOrEqualTo(other: Int) {
        if (actual < other) failExpected("a value >= " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is less than `other`.
    fun isLessThan(other: Int) {
        if (actual >= other) failExpected("a value less than " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is at most `other`.
    fun isLessThanOrEqualTo(other: Int) {
        if (actual > other) failExpected("a value <= " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the numeric value is zero.
    fun isZero() = isEqualTo(0)
}

/// Wraps a `Int` for assertions.
fun assertThat(actual: Int): IntAssert = IntAssert(actual)

/// Assertions for `Long` values.
class LongAssert(private val actual: Long) : Assert<Long> {
    /// Asserts that the value equals `expected`.
    override fun isEqualTo(expected: Long) {
        if (actual != expected) failExpected(stringOf(expected), stringOf(actual))
    }
    /// Asserts that the value does not equal `other`.
    override fun isNotEqualTo(other: Long) {
        if (actual == other) failExpected("a value other than " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is greater than `other`.
    fun isGreaterThan(other: Long) {
        if (actual <= other)
            failExpected("a value greater than " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is at least `other`.
    fun isGreaterThanOrEqualTo(other: Long) {
        if (actual < other) failExpected("a value >= " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is less than `other`.
    fun isLessThan(other: Long) {
        if (actual >= other) failExpected("a value less than " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is at most `other`.
    fun isLessThanOrEqualTo(other: Long) {
        if (actual > other) failExpected("a value <= " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the numeric value is zero.
    fun isZero() = isEqualTo(0L)
}

/// Wraps a `Long` for assertions.
fun assertThat(actual: Long): LongAssert = LongAssert(actual)

/// Assertions for `UInt` values.
class UIntAssert(private val actual: UInt) : Assert<UInt> {
    /// Asserts that the value equals `expected`.
    override fun isEqualTo(expected: UInt) {
        if (actual != expected) failExpected(stringOf(expected), stringOf(actual))
    }
    /// Asserts that the value does not equal `other`.
    override fun isNotEqualTo(other: UInt) {
        if (actual == other) failExpected("a value other than " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is greater than `other`.
    fun isGreaterThan(other: UInt) {
        if (actual <= other)
            failExpected("a value greater than " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is at least `other`.
    fun isGreaterThanOrEqualTo(other: UInt) {
        if (actual < other) failExpected("a value >= " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is less than `other`.
    fun isLessThan(other: UInt) {
        if (actual >= other) failExpected("a value less than " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is at most `other`.
    fun isLessThanOrEqualTo(other: UInt) {
        if (actual > other) failExpected("a value <= " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the numeric value is zero.
    fun isZero() = isEqualTo(0u)
}

/// Wraps a `UInt` for assertions.
fun assertThat(actual: UInt): UIntAssert = UIntAssert(actual)

/// Assertions for `ULong` values.
class ULongAssert(private val actual: ULong) : Assert<ULong> {
    /// Asserts that the value equals `expected`.
    override fun isEqualTo(expected: ULong) {
        if (actual != expected) failExpected(stringOf(expected), stringOf(actual))
    }
    /// Asserts that the value does not equal `other`.
    override fun isNotEqualTo(other: ULong) {
        if (actual == other) failExpected("a value other than " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is greater than `other`.
    fun isGreaterThan(other: ULong) {
        if (actual <= other)
            failExpected("a value greater than " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is at least `other`.
    fun isGreaterThanOrEqualTo(other: ULong) {
        if (actual < other) failExpected("a value >= " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is less than `other`.
    fun isLessThan(other: ULong) {
        if (actual >= other) failExpected("a value less than " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is at most `other`.
    fun isLessThanOrEqualTo(other: ULong) {
        if (actual > other) failExpected("a value <= " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the numeric value is zero.
    fun isZero() = isEqualTo(0uL)
}

/// Wraps a `ULong` for assertions.
fun assertThat(actual: ULong): ULongAssert = ULongAssert(actual)

// `isEqualTo` is exact (`==`).
/// Assertions for `Double` values.
class DoubleAssert(private val actual: Double) : Assert<Double> {
    /// Asserts that the value equals `expected`.
    override fun isEqualTo(expected: Double) {
        if (actual != expected) failExpected(stringOf(expected), stringOf(actual))
    }
    /// Asserts that the value does not equal `other`.
    override fun isNotEqualTo(other: Double) {
        if (actual == other) failExpected("a value other than " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is greater than `other`.
    fun isGreaterThan(other: Double) {
        if (!(actual > other))
            failExpected("a value greater than " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is at least `other`.
    fun isGreaterThanOrEqualTo(other: Double) {
        if (!(actual >= other)) failExpected("a value >= " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is less than `other`.
    fun isLessThan(other: Double) {
        if (!(actual < other))
            failExpected("a value less than " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is at most `other`.
    fun isLessThanOrEqualTo(other: Double) {
        if (!(actual <= other)) failExpected("a value <= " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is within `tolerance` of `expected`.
    fun isCloseTo(expected: Double, tolerance: Double) {
        if (tolerance < 0.0 || tolerance != tolerance)
            failExpected("non-negative tolerance", stringOf(tolerance))
        val diff = actual - expected
        val absDiff = if (diff < 0.0) -diff else diff
        if (!(absDiff <= tolerance))
            failExpected(stringOf(expected) + " +/- " + stringOf(tolerance), stringOf(actual))
    }
    /// Asserts that the Double is NaN.
    fun isNaN() {
        if (actual == actual) failExpected("NaN", stringOf(actual))
    }
    /// Asserts that the Double is an infinity.
    fun isInfinite() {
        if (actual != actual || actual - actual == 0.0) failExpected("Infinity", stringOf(actual))
    }
    /// Asserts that the Double is finite.
    fun isFinite() {
        if (actual != actual || actual - actual != 0.0)
            failExpected("a finite Double", stringOf(actual))
    }
    /// Asserts that the Double has the exact 64-bit pattern of `expected`.
    fun isEqualBits(expected: Double) {
        val gotBits = doubleToBits(actual)
        val wantBits = doubleToBits(expected)
        if (gotBits != wantBits)
            failExpected(
                stringOf(expected) + " (bits " + stringOf(wantBits) + ")",
                stringOf(actual) + " (bits " + stringOf(gotBits) + ")"
            )
    }
}

/// Wraps a `Double` for assertions.
fun assertThat(actual: Double): DoubleAssert = DoubleAssert(actual)

/// Assertions for `Boolean` values.
class BooleanAssert(private val actual: Boolean) : Assert<Boolean> {
    /// Asserts that the value equals `expected`.
    override fun isEqualTo(expected: Boolean) {
        if (actual != expected) failExpected(stringOf(expected), stringOf(actual))
    }
    /// Asserts that the value does not equal `other`.
    override fun isNotEqualTo(other: Boolean) {
        if (actual == other) failExpected("a value other than " + stringOf(other), stringOf(actual))
    }
    /// Asserts that the value is true.
    fun isTrue() {
        isEqualTo(true)
    }
    /// Asserts that the value is false.
    fun isFalse() {
        isEqualTo(false)
    }
}

/// Wraps a `Boolean` for assertions.
fun assertThat(actual: Boolean): BooleanAssert = BooleanAssert(actual)

/// Assertions for `Char` values.
class CharAssert(private val actual: Char) : Assert<Char> {
    /// Asserts that the value equals `expected`.
    override fun isEqualTo(expected: Char) {
        if (actual != expected)
            failExpected("'" + stringOf(expected) + "'", "'" + stringOf(actual) + "'")
    }
    /// Asserts that the value does not equal `other`.
    override fun isNotEqualTo(other: Char) {
        if (actual == other)
            failExpected(
                "a value other than '" + stringOf(other) + "'", "'" + stringOf(actual) + "'"
            )
    }
}

/// Wraps a `Char` for assertions.
fun assertThat(actual: Char): CharAssert = CharAssert(actual)

/// Assertions for nullable Strings.
class StringAssert(private val actual: String?) : Assert<String?> {
    /// Asserts that the value equals `expected`.
    override fun isEqualTo(expected: String?) {
        if (actual != expected) failExpected(quoted(expected), quoted(actual))
    }
    /// Asserts that the value does not equal `other`.
    override fun isNotEqualTo(other: String?) {
        if (actual == other) failExpected("a value other than " + quoted(other), quoted(actual))
    }
    /// Asserts that the string is null.
    fun isNull() {
        if (actual != null) failExpected("null", quoted(actual))
    }
    /// Asserts that the string is not null.
    fun isNotNull() {
        if (actual == null) failExpected("a non-null string", "null")
    }
    /// Asserts that the collection or string is empty.
    fun isEmpty() {
        val s = actual
        if (s == null || !s.isEmpty()) failExpected(quoted(""), quoted(actual))
    }
    /// Asserts that the collection or string is not empty.
    fun isNotEmpty() {
        val s = actual
        if (s == null || s.isEmpty()) failExpected("a non-empty string", quoted(actual))
    }
    /// Asserts that the string has `expected` bytes.
    fun hasLength(expected: Int) {
        val s = actual
        if (s == null) failExpected("string of length " + stringOf(expected), "null")
        else if (s.length != expected)
            failExpected(
                "string of length " + stringOf(expected),
                "length " + stringOf(s.length) + " (" + quoted(s) + ")"
            )
    }
    /// Asserts that the string, collection or array contains the expected part or element.
    fun contains(part: String) {
        val s = actual
        if (s == null || !s.contains(part))
            failExpected("a string containing " + quoted(part), quoted(actual))
    }
    /// Asserts that the string starts with `prefix`.
    fun startsWith(prefix: String) {
        val s = actual
        if (s == null || !s.startsWith(prefix))
            failExpected("a string starting with " + quoted(prefix), quoted(actual))
    }
    /// Asserts that the string ends with `suffix`.
    fun endsWith(suffix: String) {
        val s = actual
        if (s == null || !s.endsWith(suffix))
            failExpected("a string ending with " + quoted(suffix), quoted(actual))
    }
}

/// Wraps a nullable String for assertions.
fun assertThat(actual: String?): StringAssert = StringAssert(actual)

/// Assertions for Lists.
class ListAssert<T>(private val actual: List<T>) : Assert<List<T>> {
    /// Asserts that the value equals `expected`.
    override fun isEqualTo(expected: List<T>) {
        if (actual.size() != expected.size()) {
            failExpected(
                "list of size " + stringOf(expected.size()), "size " + stringOf(actual.size())
            )
        }
        for (i in 0 until actual.size()) {
            if (actual.get(i) != expected.get(i))
                fail("list elements differ at index " + stringOf(i))
        }
    }
    /// Asserts that the value does not equal `other`.
    override fun isNotEqualTo(other: List<T>) {
        if (actual == other) fail("expected lists not to be equal")
    }
    /// Asserts that the collection or array has `expected` elements.
    fun hasSize(expected: Int) {
        if (actual.size() != expected)
            failExpected("size " + stringOf(expected), "size " + stringOf(actual.size()))
    }
    /// Asserts that the collection or string is empty.
    fun isEmpty() {
        if (!actual.isEmpty()) failExpected("empty list", "list of size " + stringOf(actual.size()))
    }
    /// Asserts that the collection or string is not empty.
    fun isNotEmpty() {
        if (actual.isEmpty()) failExpected("non-empty list", "empty list")
    }
    /// Asserts that the string, collection or array contains the expected part or element.
    fun contains(element: T) {
        if (!actual.contains(element)) fail("expected list to contain element")
    }
    /// Asserts that the collection or array does not contain the element.
    fun doesNotContain(element: T) {
        if (actual.contains(element)) fail("expected list not to contain element")
    }
}

/// Wraps a List for assertions.
fun <T> assertThat(actual: List<T>): ListAssert<T> = ListAssert<T>(actual)

/// Assertions for arrays.
class ArrayAssert<T>(private val actual: ReadOnlyArray<T>) : Assert<ReadOnlyArray<T>> {
    /// Asserts that the value equals `expected`.
    override fun isEqualTo(expected: ReadOnlyArray<T>) {
        if (actual.size != expected.size) {
            failExpected(
                "array of size " + stringOf(expected.size), "size " + stringOf(actual.size)
            )
        }
        for (i in 0 until actual.size) {
            if (actual[i] != expected[i]) fail("array elements differ at index " + stringOf(i))
        }
    }
    /// Asserts that the value does not equal `other`.
    override fun isNotEqualTo(other: ReadOnlyArray<T>) {
        if (actual.size != other.size) return
        for (i in 0 until actual.size) {
            if (actual[i] != other[i]) return
        }
        fail("expected arrays not to be equal")
    }
    /// Asserts that the collection or array has `expected` elements.
    fun hasSize(expected: Int) {
        if (actual.size != expected)
            failExpected("size " + stringOf(expected), "size " + stringOf(actual.size))
    }
    /// Asserts that the collection or string is empty.
    fun isEmpty() {
        if (actual.size != 0) failExpected("empty array", "array of size " + stringOf(actual.size))
    }
    /// Asserts that the collection or string is not empty.
    fun isNotEmpty() {
        if (actual.size == 0) failExpected("non-empty array", "empty array")
    }
    /// Asserts that the string, collection or array contains the expected part or element.
    fun contains(element: T) {
        for (i in 0 until actual.size) {
            if (actual[i] == element) return
        }
        fail("expected array to contain element")
    }
    /// Asserts that the collection or array does not contain the element.
    fun doesNotContain(element: T) {
        for (i in 0 until actual.size) {
            if (actual[i] == element) fail("expected array not to contain element")
        }
    }
}

/// Wraps an array for assertions.
fun <T> assertThat(actual: ReadOnlyArray<T>): ArrayAssert<T> = ArrayAssert<T>(actual)

// A `Result`: `assertThat(resultOf { try f() }).hasValue(1)`. `isOk` and `isError`
// hand back the value or the error so the test can look at it.
/// Assertions for Results.
class ResultAssert<T, error E>(private val actual: Result<T, E>) : Assert<Result<T, E>> {
    /// Asserts that the value equals `expected`.
    override fun isEqualTo(expected: Result<T, E>) {
        if (actual != expected) fail("expected equal results")
    }
    /// Asserts that the value does not equal `other`.
    override fun isNotEqualTo(other: Result<T, E>) {
        if (actual == other) fail("expected different results")
    }
    /// Asserts that the Result is a success and returns its value.
    fun isOk(): T = try actual.unwrap() catch {
        else -> fail("expected a successful result but it failed")
    }
    /// Asserts that the Result is a failure and returns its error.
    fun isError(): E = actual.errorOrNull() ?: fail("expected a failed result but it succeeded")
    /// Asserts that the Result is a success holding `expected`.
    fun hasValue(expected: T) {
        if (isOk() != expected) fail("expected the result to hold a different value")
    }
    /// Asserts that the Result is a failure holding `expected`.
    fun hasError(expected: E) {
        if (isError() != expected) fail("expected the result to fail with a different error")
    }
}

/// Wraps a Result for assertions.
fun <T, error E> assertThat(actual: Result<T, E>): ResultAssert<T, E> = ResultAssert<T, E>(actual)

// Runs `body`, which must throw, and returns what it threw.
/// Runs `body`, which must throw an Exception, and returns it.
fun assertThrows(body: () -> Unit): Exception {
    try {
        body()
    } catch (e: Exception) {
        return e
    }
    fail("expected an exception, but none was thrown")
}

@Native("kit.rt.captureStdoutStart")
private external fun rtCaptureStdoutStart()

@Native("kit.rt.captureStdoutTake")
private external fun rtCaptureStdoutTake(): String

/// Runs `body` and returns everything it wrote to stdout (including via `print`/`println`).
fun captureOutput(body: () -> Unit): String {
    rtCaptureStdoutStart()
    var thrown: Exception? = null
    try {
        body()
    } catch (e: Exception) {
        thrown = e
    }
    val out = rtCaptureStdoutTake()
    if (thrown != null) throw thrown!!
    return out
}
