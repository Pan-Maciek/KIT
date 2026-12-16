// Advent of Code 2026, Day 1: Dusty Shed
// Reads whitespace-separated IDs from stdin and prints the products of the
// three most common and three least common IDs.
//   kit run examples/aoc-2026/day01.k < inputs/day01.txt

import kit.collection.*
import kit.core.*
import kit.io.*
import kit.text.*

fun main() {
    val data = try! readStdinAll()
    val counts = Counter<Int>()

    var value = 0
    var inNumber = false
    for (byte in data) {
        val c = byte.toInt()
        if (isAsciiDigit(c)) {
            value = value * 10 + (c - '0'.code)
            inNumber = true
        } else if (inNumber) {
            counts.add(value)
            value = 0
            inNumber = false
        } else if (c != 32 && c != 10 && c != 13 && c != 9) {
            throw IllegalArgumentException("unexpected character in input")
        }
    }
    if (inNumber) counts.add(value)

    val mostCommonEntries = counts.topK(3)
    val leastCommonEntries = counts.bottomK(3)
    if (mostCommonEntries.size() < 3)
        throw IllegalArgumentException("need at least three distinct IDs")

    val mostCommon =
        mostCommonEntries[0].key.toLong() * mostCommonEntries[1].key.toLong() *
            mostCommonEntries[2].key.toLong()
    val leastCommon =
        leastCommonEntries[0].key.toLong() * leastCommonEntries[1].key.toLong() *
            leastCommonEntries[2].key.toLong()

    println("Part 1: $mostCommon")
    println("Part 2: $leastCommon")
}
