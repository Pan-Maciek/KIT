// Like gc_full_stable_old.k, but the stable old generation is wide: `n` small
// arrays held by one list, which the parallel mark spreads over all workers
// (a linked list is a serial pointer chain and cannot be). Whatever full-GC
// time still grows with `n` here is the destinations pass or the serial slide;
// read the "Full phases" lines to tell them apart.
//   KIT_LOG=gc kit run tests/benchmarks/gc_full_stable_wide.k 1000000

import kit.core.*
import kit.collection.*

fun main(n: Int): Int {
    val stable = ArrayList<Array<Int>>()
    for (i in 0..<n) stable.add(Array<Int>(8))

    // Same rotating window as gc_full_stable_old.k, to force full collections.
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
    println(stable.size())
    return total
}
