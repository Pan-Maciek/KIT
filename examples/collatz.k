// Finds the start value below `limit` with the longest Collatz sequence.
//   kit run examples/collatz.k 10000   -> 6171 (261 steps)

// Number of steps until n reaches 1. Values can exceed Int, so use Long.
fun steps(start: Int): Int {
    var n = start.toLong()
    var count = 0
    while (n != 1L) {
        n = if (n % 2 == 0L) n / 2 else 3 * n + 1
        count++
    }
    return count
}

fun main(limit: Int): Int {
    var best = 1
    var bestSteps = 0
    for (i in 1 until limit) {
        val s = steps(i)
        if (s > bestSteps) {
            best = i
            bestSteps = s
        }
    }
    return best
}
