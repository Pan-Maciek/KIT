// Advent of Code 2026, Day 2: Fulminating Farmland
// Reads a robot program of waypoint colors from stdin and prints the total
// distance traveled as written (Part 1) and after greedily rearranging it to
// always take the furthest available next instruction (Part 2).
//   kit run examples/aoc-2026/day02.k < inputs/day02.txt

import kit.core.*
import kit.io.*

fun colorIndex(c: Int): Int = when (c) {
    'r'.code -> 0
    'o'.code -> 1
    'y'.code -> 2
    'g'.code -> 3
    'b'.code -> 4
    'v'.code -> 5
    else -> throw IllegalArgumentException("unexpected character in input")
}

fun main() {
    val data = try! readStdinAll()
    val counts = Array<Int>(6)
    var position = 0
    var total = 0L
    var instructions = 0

    for (byte in data) {
        val c = byte.toInt()
        if (c == 32 || c == 10 || c == 13 || c == 9) continue
        val target = colorIndex(c)
        counts[target]++
        instructions++
        var distance = target - position
        if (distance <= 0) distance += 6
        total += distance.toLong()
        position = target
    }

    position = 0
    var bestTotal = 0L
    var remaining = instructions
    while (remaining > 0) {
        var distance = 6
        while (distance >= 1) {
            val target = (position + distance) % 6
            if (counts[target] > 0) {
                counts[target]--
                position = target
                bestTotal += distance.toLong()
                remaining--
                break
            }
            distance--
        }
    }

    println("Part 1: $total")
    println("Part 2: $bestTotal")
}
