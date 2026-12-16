// Advent of Code 2026, Day 4: Perilous Pier
// Reads damaged barcodes from stdin. Part 1 sums the minimum printer period
// for each line; Part 2 concatenates all lines into one barcode and finds its
// minimum period.
//   kit run examples/aoc-2026/day04.k < inputs/day04.txt

import kit.collection.*
import kit.core.*
import kit.io.*

fun validByte(c: Int): Boolean =
    c == '?'.code || c == 'r'.code || c == 'o'.code || c == 'y'.code ||
        c == 'g'.code || c == 'b'.code || c == 'v'.code

fun minPeriod(s: String): Int {
    val length = s.length
    if (length == 0) return 0
    for (period in 1..length) {
        val assigned = Array<Int>(period)
        var ok = true
        for (i in 0..<length) {
            val c = s.byteAt(i).toInt()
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
    val text = try! readStdinText()
    val lines = text.lines().filter { it.isNotEmpty() }
    var total = 0L
    for (line in lines) {
        for (i in 0..<line.length) {
            if (!validByte(line.byteAt(i).toInt())) {
                throw IllegalArgumentException("unexpected character in input")
            }
        }
        total += minPeriod(line).toLong()
    }

    val barcode = joinToString(lines, "")
    val jointPeriod = minPeriod(barcode)

    println("Part 1: $total")
    println("Part 2: $jointPeriod")
}
