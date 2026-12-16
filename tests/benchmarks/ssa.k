// Build with kit build --image-only, then run with KIT_LOG=jit kitrt --image ssa.kimg -- 20000000.
// Deliberate repetition exercises local value numbering and adjacent indices.
class Samples(val data: Array<Int>)

fun sum(samples: Samples, rounds: Int): Int {
    var total = 0
    var i = 0
    while (i < rounds) {
        val j = i and 255
        total += (samples.data[j] + samples.data.size) * (samples.data[j] + samples.data.size)
        i++
    }
    return total
}

fun adjacent(data: Array<Int>, rounds: Int): Int {
    var total = 0
    var remaining = rounds
    while (remaining >= data.size) {
        for (i in 1 until data.size) total += data[i] - data[i - 1]
        remaining -= data.size
    }
    return total
}

fun main(rounds: Int): Int {
    val data = Array<Int>(256)
    for (i in data.indices) data[i] = i
    return sum(Samples(data), rounds) + adjacent(data, rounds)
}
