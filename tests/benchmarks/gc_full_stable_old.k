// Full-GC cost with a large, stable old generation: the sliding compaction
// walks every live object even when nothing moves, on one thread.
//   KIT_LOG=gc kit run tests/benchmarks/gc_full_stable_old.k 1000000
// `n` long-lived nodes are built first and never change. A rotating window of
// medium arrays then survives long enough to be promoted and die in the old
// generation, which forces periodic full collections. Compare the
// "Pause Full" times as `n` grows: they should not scale with the stable part.

import kit.core.*
import kit.collection.*

class Node(val next: Node?, val value: Int)

fun main(n: Int): Int {
    var stable: Node? = null
    for (i in 0..<n) stable = Node(stable, i)

    // ~32 MB of arrays, each replaced after 32768 allocations: far longer than
    // an object survives in the young generation.
    val slots = 32768
    val window = ArrayList<Array<Int>>()
    for (i in 0..<slots) window.add(Array<Int>(256))
    var total = 0
    for (round in 0..<600000) {
        val fresh = Array<Int>(256)
        fresh[round and 255] = round
        window[round % slots] = fresh
        total += fresh[round and 255]
    }
    var count = 0
    var p = stable
    while (p != null) {
        count++
        p = p.next
    }
    println(count)
    return total
}
