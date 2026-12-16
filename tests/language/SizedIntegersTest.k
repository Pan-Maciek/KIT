// Ported from tests/compiler/unsigned.cpp, sized_int_storage.cpp and double_bits.cpp:
// unsigned arithmetic, sized integer storage and double bit patterns.

package language.sized_integers

import kit.collection.*
import kit.core.*
import kit.test.*

@Test
fun unsignedArithmetic() {
    assertThat(captureOutput {
        val max = 4294967295u
        val big = 18446744073709551615uL
        println("${max + 1u} ${max / 2u} ${max > 1u} ${max shr 28} ${max.inv()}")
        println("$big ${big % 10u} ${big shr 60}")
        println("${(-1).toUInt()} ${(-1).toULong()} ${max.toLong()} ${max.toInt()} ${3.9e9.toUInt()}")
        println("${200.toUByte().toByte()} ${40000.toShort()} ${(-1).toShort().toUShort()} ${big.toUByte()}")
    }).isEqualTo(
        "0 2147483647 true 15 0\n" +
        "18446744073709551615 5 15\n" +
        "4294967295 18446744073709551615 4294967295 -1 3900000000\n" +
        "-56 -25536 65535 255\n"
    )
}

class Box(var a: UByte, var b: Short, var d: UInt, var c: Byte)
class Cell<T>(var v: T)

@Test
fun sizedIntStorage() {
    assertThat(captureOutput {
        val x = Box(255u, -32768, 4294967295u, -128)
        x.d += 2u
        println("${x.a} ${x.b} ${x.d} ${x.c}")
        val a = arrayOf<Short>(-1, 2)
        println("${a[0]} ${a[0] < a[1]} ${Cell(200.toUByte()).v}")
        val m = HashMap<UInt, String>()
        m[4294967295u] = "max"
        println(m[4294967295u])
        for (i in 4294967290u..4294967295u step 4u) println(i)
        for (i in 5u downTo 0u step 2u) println(i)
    }).isEqualTo(
        "255 -32768 1 -128\n" +
        "-1 true 200\n" +
        "max\n" +
        "4294967290\n" +
        "4294967294\n" +
        "5\n" +
        "3\n" +
        "1\n"
    )
}

@Test
fun doubleBits() {
    assertThat(captureOutput {
        println("${doubleToBits(1.0)} ${doubleToBits(0.0)} ${doubleToBits(2.5)}")
        println("${doubleToBits(-0.0)} ${doubleToBits(0.1)} ${doubleToBits(-2.0)}")
    }).isEqualTo(
        "4607182418800017408 0 4612811918334230528\n" +
        "-9223372036854775808 4591870180066957722 -4611686018427387904\n"
    )
}
