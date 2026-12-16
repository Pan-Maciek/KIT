// Counts the primes up to `limit` by trial division.
//   kit run examples/primes.k 10000   -> 1229

fun isPrime(n: Int): Boolean {
    if (n < 2) return false
    if (n % 2 == 0) return n == 2
    var d = 3
    while (d <= n / d) {
        if (n % d == 0) return false
        d += 2
    }
    return true
}

// Stream primes to a caller without allocating an array of results.
fun forEachPrime(limit: Int, visit: (Int) -> Unit) {
    for (n in 2..limit) if (isPrime(n)) visit(n)
}

fun main(limit: Int): Int {
    var count = 0
    forEachPrime(limit) { count++ }
    return count
}
