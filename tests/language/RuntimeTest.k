// Core runtime behaviour (arithmetic, conversions, faults, runtime natives),
// ported from tests/vm/vm.cpp.

package language.runtime

import kit.core.*
import kit.test.*

private fun fib(n: Int): Int = if (n < 2) n else fib(n - 1) + fib(n - 2)

@Test
fun fibRecursive() {
    assertThat(fib(0)).isEqualTo(0)
    assertThat(fib(1)).isEqualTo(1)
    assertThat(fib(10)).isEqualTo(55)
    assertThat(fib(20)).isEqualTo(6765)
    assertThat(fib(25)).isEqualTo(75025)
}

private fun sumTo(n: Int): Int {
    var total = 0
    var i = 0
    while (i <= n) {
        total += i
        i += 1
    }
    return total
}

@Test
fun sumToLoop() {
    assertThat(sumTo(100)).isEqualTo(5050)
    assertThat(sumTo(0)).isEqualTo(0)
    assertThat(sumTo(-5)).isEqualTo(0)
}

private fun fact(start: Long): Long {
    var n = start
    var acc = 1L
    while (n > 1L) {
        acc *= n
        n -= 1L
    }
    return acc
}

private fun sumSquares(n: Long): Long {
    var i = 0L
    var s = 0L
    while (i < n) {
        s += i * i
        i += 1L
    }
    return s
}

@Test
fun longLoops() {
    assertThat(fact(20L)).isEqualTo(2432902008176640000L)
    assertThat(sumSquares(100000L)).isEqualTo(333328333350000L)
}

private fun calc(x: Double): Double {
    var a = x * 4.0
    a -= 0.5
    a /= 2.0
    a += a % 1.0
    return -a
}

private fun lessOrEqual(x: Double, y: Double): Boolean = x < y || x == y

private fun divZero(x: Double): Double = x / 0.0

@Test
fun doubleArithmetic() {
    assertThat(calc(1.5)).isEqualTo(-3.5)
    assertThat(lessOrEqual(1.0, 2.0)).isTrue()
    assertThat(lessOrEqual(2.0, 2.0)).isTrue()
    assertThat(lessOrEqual(3.0, 2.0)).isFalse()
    val nan = 0.0 / 0.0
    assertThat(lessOrEqual(nan, nan)).isFalse()
    val inf = divZero(1.0)
    assertThat(inf > 1.0e308).isTrue()
}

private fun d2i(x: Double): Int = x.toInt()
private fun d2l(x: Double): Long = x.toLong()
private fun i2l(x: Int): Long = x.toLong()
private fun l2i(x: Long): Int = x.toInt()
private fun i2d(x: Int): Double = x.toDouble()
private fun l2d(x: Long): Double = x.toDouble()

@Test
fun conversions() {
    val intMax = 2147483647
    val intMin = -2147483647 - 1
    assertThat(d2i(3.9)).isEqualTo(3)
    assertThat(d2i(-3.9)).isEqualTo(-3)
    assertThat(d2i(0.0 / 0.0)).isEqualTo(0)
    assertThat(d2i(1.0e20)).isEqualTo(intMax)
    assertThat(d2i(-1.0e20)).isEqualTo(intMin)
    assertThat(d2l(1.0e30)).isEqualTo(9223372036854775807L)
    assertThat(d2l(-12345678901.5)).isEqualTo(-12345678901L)
    assertThat(i2l(-1)).isEqualTo(-1L)
    assertThat(l2i(4294967297L)).isEqualTo(1)
    assertThat(l2i(-1L)).isEqualTo(-1)
    assertThat(i2d(-7)).isEqualTo(-7.0)
    assertThat(l2d(1L shl 53)).isEqualTo(9007199254740992.0)
}

private fun add(a: Int, b: Int): Int = a + b
private fun quot(a: Int, b: Int): Int = a / b
private fun remainder(a: Int, b: Int): Int = a % b
private fun sar(a: Int, b: Int): Int = a shr b
private fun shiftRight(a: Int, b: Int): Int = a ushr b
private fun shiftLeft(a: Int, b: Int): Int = a shl b

@Test
fun integerSemantics() {
    val min = -2147483647 - 1
    val max = 2147483647
    assertThat(add(max, 1)).isEqualTo(min)          // wrapping add
    assertThat(quot(-7, 2)).isEqualTo(-3)           // truncating division
    assertThat(remainder(-7, 2)).isEqualTo(-1)      // sign of the dividend
    assertThat(quot(min, -1)).isEqualTo(min)        // overflow wraps (JVM semantics)
    assertThat(remainder(min, -1)).isEqualTo(0)
    assertThat(sar(-16, 2)).isEqualTo(-4)           // arithmetic shift
    assertThat(shiftRight(-16, 28)).isEqualTo(15)   // logical shift
    assertThat(shiftLeft(1, 33)).isEqualTo(2)       // shift amount masked to 5 bits

    val e = assertThrows { quot(1, 0) }
    assertThat(e.message.contains("division by zero")).isTrue()
    assertThat(e.stackTrace.contains(".quot (")).isTrue()
    // Execution continues normally after a caught fault.
    assertThat(add(2, 3)).isEqualTo(5)
}

private fun nothingToDo(x: Int) {}

private fun voidCallsAndBools(): Boolean {
    val x = 3
    nothingToDo(x)
    var b = false
    val t = !b
    b = t xor true
    b = b == false
    val r: Any? = null
    return b && r === r
}

@Test
fun voidCallsAndBooleans() {
    assertThat(voidCallsAndBools()).isTrue()
}

private fun makeArray(n: Int): Array<Int> = Array<Int>(n)

@Test
fun negativeArrayLength() {
    val e = assertThrows { makeArray(-4) }
    assertThat(e.message).isEqualTo("negative array length -4")
    assertThat(e.stackTrace.contains(".makeArray (")).isTrue()
}

// ---- runtime natives -------------------------------------------------------

@Native("kit.rt.selfExePath")
private external fun rtSelfExePath(): Array<UByte>

@Native("kit.rt.fileSize")
private external fun rtFileSize(path: ReadOnlyArray<UByte>, len: Int): Long

@Native("kit.rt.readFileRange")
private external fun rtReadFileRange(path: ReadOnlyArray<UByte>, len: Int, off: Long, n: Int): Array<UByte>?

@Native("kit.rt.writeFileAtomic")
private external fun rtWriteFileAtomic(
    path: ReadOnlyArray<UByte>, len: Int, data: ReadOnlyArray<UByte>, dataLen: Int, mode: Int
): Array<UByte>?

@Native("kit.rt.getEnv")
private external fun rtGetEnv(name: ReadOnlyArray<UByte>, len: Int): Array<UByte>?

private fun text(bytes: Array<UByte>): String {
    var s = ""
    for (b in bytes) s = s + b.toInt().toChar().toString()
    return s
}

@Test
fun runtimeFileAndEnvNatives() {
    val exe = rtSelfExePath()
    assertTrue(exe.size > 0, "exe path")

    // A fixed name: concurrent runs replace it atomically with the same bytes.
    val path = "/tmp/kit_language_runtime_test.tmp".toByteArray()
    val data = "hello world!".toByteArray()
    assertTrue(rtWriteFileAtomic(path, path.size, data, 12, 420) == null, "write")  // 0644
    assertThat(rtFileSize(path, path.size)).isEqualTo(12L)
    assertThat(text(rtReadFileRange(path, path.size, 6L, 5)!!)).isEqualTo("world")
    assertTrue(rtReadFileRange(path, path.size, 6L, 100) == null, "read past end")
    assertTrue(rtReadFileRange(path, path.size, -1L, 1) == null, "negative offset")

    val missing = "/tmp/kit_nonexistent_dir_phase0/file.txt".toByteArray()
    assertThat(rtFileSize(missing, missing.size)).isEqualTo(-1L)
    val error = rtWriteFileAtomic(missing, missing.size, data, 12, 420)
    assertTrue(error != null, "write error")
    assertTrue(error!!.size > 0, "error text")

    val name = "KIT_TEST_ENV_VAR_PHASE0".toByteArray()
    assertTrue(rtGetEnv(name, 23) == null, "unset variable")
}
