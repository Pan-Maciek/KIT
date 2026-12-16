// Advent of Code 2026, Day 1: Dusty Shed
// Reads one ID per line from stdin and prints the products of the three most
// common and three least common IDs.
//   kit run examples/aoc-2026/day01.k < inputs/day01.txt

import kit.collection.*
import kit.core.*
import kit.io.*

fun main() {
    val text = try! readStdinText()
    val lines = text.lines().filter { it.isNotEmpty() }
    val counts = Counter<Int>()

    for (line in lines) counts.add(try! parseInt(line))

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
