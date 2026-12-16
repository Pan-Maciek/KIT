// Euclid's algorithm, iterative (Int) and recursive (Long).
//   kit run tests/data/programs/gcd.k   -> 6

fun gcd(a: Int, b: Int): Int {
    var x = a
    var y = b
    while (y != 0) {
        val t = x % y
        x = y
        y = t
    }
    return x
}

fun gcdLong(a: Long, b: Long): Long = if (b == 0L) a else gcdLong(b, a % b)

fun lcm(a: Long, b: Long): Long = a / gcdLong(a, b) * b

fun main(): Int {
    val g = gcd(462, 1071)                              // 21
    val l = lcm(4_000_000_000L, 6_000_000_000L)         // 12_000_000_000
    return when {
        g != 21 -> -1
        l != 12_000_000_000L -> -2
        else -> gcd(48, 18)                             // 6
    }
}
