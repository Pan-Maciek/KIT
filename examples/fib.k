// Fibonacci, recursively and by fast doubling.
//   kit run examples/fib.k 20                 -> 6765
//   kit run examples/fib.k --entry fibLong 90 -> 2880067194370816120

fun fib(n: Int): Int = if (n < 2) n else fib(n - 1) + fib(n - 2)

// Carry adjacent Fibonacci numbers together so each call halves the input.
type Neighbors = (current: Long, next: Long)

fun neighbors(n: Int): Neighbors {
    if (n == 0) return (0L, 1L)
    val (a, b) = neighbors(n / 2)
    val even = a * (2 * b - a)
    val odd = a * a + b * b
    return if (n % 2 == 0) (even, odd) else (odd, even + odd)
}

fun fibLong(n: Int): Long = neighbors(n).current

fun main(n: Int): Int {
    // Both versions must agree.
    if (fibLong(n) != fib(n).toLong()) return -1
    return fib(n)
}
