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

// Keep the winning start and its score together. Ties favor the first start.
type Record = (start: Int, count: Int)

fun longest(limit: Int): Record? {
    var best: Record? = null
    for (i in 1 until limit) {
        val count = steps(i)
        if (count > (best?.count ?: -1)) best = (start = i, count = count)
    }
    return best
}

fun main(limit: Int): Int = longest(limit)?.start ?: 0
