// Self-tests for std-test/Assert.k assertions.

import kit.collection.*
import kit.core.*
import kit.test.*

class Item(val id: Int) {
    operator fun equals(other: Item): Boolean = id == other.id
    override fun hashCode(): ULong = id.toULong()
}

@Test
fun sizedIntegerAssertions() {
    val b: Byte = (-5).toByte()
    assertThat(b).isEqualTo((-5).toByte())
    assertThat(b).isNotEqualTo(5.toByte())
    assertThat(b).isLessThan(0.toByte())
    assertThat(b).isLessThanOrEqualTo((-5).toByte())
    assertThat(b).isGreaterThan((-6).toByte())
    assertThat(b).isGreaterThanOrEqualTo((-5).toByte())
    assertThat(0.toByte()).isZero()

    val ub: UByte = 200.toUByte()
    assertThat(ub).isEqualTo(200.toUByte())
    assertThat(ub).isGreaterThan(100.toUByte())
    assertThat(ub).isGreaterThanOrEqualTo(200.toUByte())
    assertThat(ub).isLessThan(255.toUByte())
    assertThat(ub).isLessThanOrEqualTo(200.toUByte())
    assertThat(0.toUByte()).isZero()

    val s: Short = (-1234).toShort()
    assertThat(s).isEqualTo((-1234).toShort())
    assertThat(s).isGreaterThan((-2000).toShort())
    assertThat(s).isGreaterThanOrEqualTo((-1234).toShort())
    assertThat(s).isLessThan(0.toShort())
    assertThat(s).isLessThanOrEqualTo((-1234).toShort())
    assertThat(0.toShort()).isZero()

    val us: UShort = 50000.toUShort()
    assertThat(us).isEqualTo(50000.toUShort())
    assertThat(us).isGreaterThan(1000.toUShort())
    assertThat(us).isGreaterThanOrEqualTo(50000.toUShort())
    assertThat(us).isLessThan(65535.toUShort())
    assertThat(us).isLessThanOrEqualTo(50000.toUShort())
    assertThat(0.toUShort()).isZero()
}

@Test
fun integerAndDoubleAssertions() {
    assertThat(10).isGreaterThanOrEqualTo(10)
    assertThat(10).isLessThanOrEqualTo(10)
    assertThat(0).isZero()
    assertThat(10L).isGreaterThanOrEqualTo(10L)
    assertThat(10L).isLessThanOrEqualTo(10L)
    assertThat(0L).isZero()
    assertThat(10u).isGreaterThanOrEqualTo(10u)
    assertThat(10u).isLessThanOrEqualTo(10u)
    assertThat(0u).isZero()
    assertThat(10uL).isGreaterThanOrEqualTo(10uL)
    assertThat(10uL).isLessThanOrEqualTo(10uL)
    assertThat(0uL).isZero()

    assertThat(1.5).isGreaterThanOrEqualTo(1.5)
    assertThat(1.5).isLessThanOrEqualTo(1.5)
    assertThat(0.1 + 0.2).isCloseTo(0.3, 1e-12)
    assertThat(42.0).isFinite()
    val posInf = 1.0 / 0.0
    val negInf = -1.0 / 0.0
    val nanVal = 0.0 / 0.0
    assertThat(posInf).isInfinite()
    assertThat(negInf).isInfinite()
    assertThat(nanVal).isNaN()
    assertThat(-0.0).isEqualBits(-0.0)
}

@Test
fun stringCollectionArrayAndRefAssertions() {
    assertThat("hello").isNotEmpty()
    assertThat("hello").hasLength(5)
    assertTrue(1 + 1 == 2, "math works")
    assertFalse(1 > 2, "ordering works")

    val a = Item(1)
    val b = Item(1)
    assertThat(a).isEqualTo(b)
    assertSame(a, a)
    assertNotSame(a, b)
    val missing: Item? = null
    assertNull(missing)
    assertNotNull(a)

    val xs = ArrayList<Int>()
    assertThat(xs).isEmpty()
    xs.add(10)
    xs.add(20)
    assertThat(xs).isNotEmpty()
    assertThat(xs).hasSize(2)
    assertThat(xs).contains(10)
    assertThat(xs).doesNotContain(30)
    val ys = ArrayList<Int>()
    ys.add(10)
    ys.add(20)
    assertThat(xs).isEqualTo(ys)

    val arr = arrayOf(1, 2, 3)
    assertThat(arr).isNotEmpty()
    assertThat(arr).hasSize(3)
    assertThat(arr).contains(2)
    assertThat(arr).doesNotContain(9)
    assertThat(arr).isEqualTo(arrayOf(1, 2, 3))
    assertThat(arr).isNotEqualTo(arrayOf(1, 2, 4))
    assertThat(Array<Int>(0)).isEmpty()
}

error object Missing
error object Denied
error set LookupError = { Missing, Denied }

private fun lookup(k: Int): LookupError!Int {
    if (k == 1) return Missing
    if (k == 2) return Denied
    return k * 10
}

@Test
fun assertThrowsReturnsTheException() {
    val e = assertThrows { throw IllegalStateException("boom") }
    assertTrue(e is IllegalStateException, "the caught exception keeps its class")
    assertThat(e.message).isEqualTo("boom")
    val index = assertThrows { val a = Array<Int>(1); a[3] = 1 }
    assertTrue(index is IndexOutOfBoundsException, "a runtime fault is an exception")
}

@Test
fun resultAssertions() {
    assertThat(resultOf { try lookup(0) }).isOk()
    assertThat(resultOf { try lookup(3) }).hasValue(30)
    assertThat(assertThat(resultOf { try lookup(4) }).isOk()).isEqualTo(40)
    assertThat(resultOf { try lookup(1) }).isError()
    assertThat(resultOf { try lookup(2) }).hasError(Denied)
    assertThat(resultOf { try lookup(1) }).hasError(Missing)
    assertThat(resultOk<Int>(7)).isOk()
    val none: Result<Int?, {}> = resultOk<Int?>(null)
    assertThat(none).isOk()
    assertThat(resultErr<Int, LookupError>(Denied)).isError()
    assertThat(resultOk<Int>(9).isOk()).isTrue()
}
