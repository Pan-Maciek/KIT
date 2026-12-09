// Counts the primes up to `limit` by trial division.
//   kit run examples/primes.k 10000   -> 1229

fun isPrime(n: Int): Boolean {
    if (n < 2) return false
    if (n % 2 == 0) return n == 2
    var d = 3
    while (d * d <= n) {
        if (n % d == 0) return false
        d += 2
    }
    return true
}

fun main(limit: Int): Int {
    var count = 0
    for (n in 2..limit) {
        if (!isPrime(n)) continue
        count++
    }
    return count
}
