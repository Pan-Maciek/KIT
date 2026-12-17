import kit.core.*
import kit.io.*
import kit.native.*

@C("native_add")
external fun add(a: Int, b: Int): Int

@C("native_xor")
external fun xorBits(a: UInt, b: UInt): UInt

@C("native_add_u64")
external fun addWide(a: ULong, b: ULong): ULong

@C("native_identity")
external fun identity(a: Long): Long

@C("native_noop")
external fun noop()

@C("native_mix")
external fun mix(a: Int, b: Double, c: Long, d: Double): Double

@C("native_many")
external fun many(
    a: Int, b: Int, c: Int, d: Int, e: Int, f: Int,
    g: Double, h: Double, i: Double, j: Double, k: Double, l: Double, m: Double, n: Double,
    o: Long, p: Double, q: Int
): Double

fun exercise(x: Int): Int {
    noop()
    if (add(-40, x) != -38) return 1
    if (xorBits(4294967295u, 1u) != 4294967294u) return 2
    if (addWide(18446744073709551615uL, 3uL) != 2uL) return 3
    if (identity(-5000000000L) != -5000000000L) return 4
    if (mix(-1, 0.5, 7L, 2.5) != 16.0) return 5
    val result = many(1, x, 3, 4, 5, 6, 7.0, 8.0, 9.0, 10.0, 11.0, 12.0, 13.0, 14.0, -15L, 16.5, 17)
    if (result != -4.5) return 6
    // Exercise std's bundled bindings in both JIT and precompiled callers.
    val nanBits = 9221120237041090560L + x.toLong()
    if (doubleToBits(bitsToDouble(nanBits)) != nanBits) return 7
    if (doubleToBits(-0.0) != (1L shl 63)) return 8
    if (popcount(-1) != 32 || leadingZeros(0) != 32 || trailingZeros(x) != 1) return 9
    if (popcount(-1L) != 64 || leadingZeros(x.toLong()) != 62 || trailingZeros(0L) != 64) return 10
    return 0
}

fun main() {
    val buffer = NativeBuffer.allocate(2L)
    buffer[1L] = 255.toUByte()
    if (buffer[0L].toInt() != 0 || buffer[1L].toInt() != 255) exitProcess(11)
    buffer.close()
    if (!buffer.isClosed) exitProcess(12)
    for (i in 0 until 500) {
        val status = exercise(2)
        if (status != 0) exitProcess(status)
    }
    println("passed")
    exitProcess(0)
}
