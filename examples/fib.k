// Fibonacci, recursively and iteratively.
//   kit run examples/fib.k 20                 -> 6765
//   kit run examples/fib.k --entry fibLong 90 -> 2880067194370816120

fun fib(n: Int): Int = if (n < 2) n else fib(n - 1) + fib(n - 2)

fun fibLong(n: Int): Long {
    var a = 0L
    var b = 1L
    for (i in 0 until n) {
        val t = a + b
        a = b
        b = t
    }
    return a
}

fun main(n: Int): Int {
    // Both versions must agree.
    if (fibLong(n) != fib(n).toLong()) return -1
    return fib(n)
}
