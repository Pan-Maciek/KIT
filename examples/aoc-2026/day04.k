// Advent of Code 2026, Day 4: Perilous Pier (Part 1)
// Reads damaged barcodes from stdin and prints the minimum total number of
// printer instructions needed to reproduce them with a repeated pattern.
//   kit run examples/aoc-2026/day04.k < inputs/day04.txt

import kit.core.*
import kit.io.*

fun minPeriod(data: ReadOnlyArray<UByte>, start: Int, length: Int): Int {
    for (period in 1..length) {
        val assigned = Array<Int>(period)
        var ok = true
        for (i in 0..<length) {
            val c = data[start + i].toInt()
            if (c == '?'.code) continue
            val slot = i % period
            val previous = assigned[slot]
            if (previous != 0 && previous != c) {
                ok = false
                break
            }
            assigned[slot] = c
        }
        if (ok) return period
    }
    return length
}

fun main() {
    val data = try! readStdinAll()
    var total = 0L
    var i = 0
    while (i < data.size) {
        while (i < data.size && (data[i].toInt() == 10 || data[i].toInt() == 13)) i++
        val start = i
        while (i < data.size && data[i].toInt() != 10 && data[i].toInt() != 13) {
            val c = data[i].toInt()
            if (c != '?'.code && c != 'r'.code && c != 'o'.code && c != 'y'.code &&
                c != 'g'.code && c != 'b'.code && c != 'v'.code
            ) {
                throw IllegalArgumentException("unexpected character in input")
            }
            i++
        }
        val length = i - start
        if (length > 0) total += minPeriod(data, start, length).toLong()
    }
    println("Part 1: $total")
}
