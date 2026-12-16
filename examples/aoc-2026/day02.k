// Advent of Code 2026, Day 2: Fulminating Farmland
// Reads a robot program of waypoint colors from stdin and prints the total
// distance traveled as written (Part 1) and after greedily rearranging it to
// always take the furthest available next instruction (Part 2).
//   kit run examples/aoc-2026/day02.k < inputs/day02.txt

import kit.collection.*
import kit.core.*
import kit.io.*

// Waypoint colors in cycle order: red, orange, yellow, green, blue, violet.
fun colorIndex(c: Int): Int = when (c) {
    'r'.code -> 0
    'o'.code -> 1
    'y'.code -> 2
    'g'.code -> 3
    'b'.code -> 4
    'v'.code -> 5
    else -> throw IllegalArgumentException("unexpected character in input")
}

fun forwardDistance(from: Int, to: Int): Int {
    val distance = (to - from + 6) % 6
    return if (distance == 0) 6 else distance
}

fun main() {
    val text = try! readStdinText()
    val lines = text.lines().filter { it.isNotEmpty() }
    val program = joinToString(lines, "")
    val counts = Array<Int>(6)
    var position = 0
    var total = 0L

    for (i in 0..<program.length) {
        val target = colorIndex(program.byteAt(i).toInt())
        counts[target]++
        total += forwardDistance(position, target).toLong()
        position = target
    }

    // The greedy rearrangement always uses all instructions of one color in a
    // block, consuming colors in this order: r, v, b, g, y, o.
    val greedyOrder = arrayOf(0, 5, 4, 3, 2, 1)
    position = 0
    var bestTotal = 0L
    for (color in greedyOrder) {
        val count = counts[color]
        if (count == 0) continue
        bestTotal += forwardDistance(position, color).toLong()
        bestTotal += (count - 1).toLong() * 6L
        position = color
    }

    println("Part 1: $total")
    println("Part 2: $bestTotal")
}
