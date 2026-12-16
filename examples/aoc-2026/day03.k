// Advent of Code 2026, Day 3: Foggy Forest
// Reads a grid of trees (#) and ground (.) from stdin and counts grid-aligned
// squares (Part 1) and squares at any rotation (Part 2) whose four corners are
// all trees.
// Both counts come from one sweep over bounding boxes and edge splits.
//   kit run examples/aoc-2026/day03.k < inputs/day03.txt

import kit.collection.*
import kit.core.*
import kit.io.*

fun main() {
    val text = try! readStdinText()
    val lines = text.lines().filter { it.isNotEmpty() }
    require(lines.isNotEmpty(), "empty map")
    val width = lines[0].length
    val height = lines.size()
    require(width > 0, "empty map")

    val trees = Grid<Boolean>(width, height, false)
    for (row in 0..<height) {
        val line = lines[row]
        require(line.length == width, "inconsistent row width")
        for (col in 0..<width) {
            val c = line.byteAt(col).toInt()
            if (c == '#'.code) {
                trees[row, col] = true
            } else if (c != '.'.code) {
                throw IllegalArgumentException("unexpected character in input")
            }
        }
    }

    // Every square, rotated or not, has a unique bounding box of side `side`.
    // With a = side - b, its corners in that box are
    // (0, b), (b, side), (a, 0), and (side, a).
    var aligned = 0L
    var total = 0L
    val maxSide = if (width < height) width else height
    for (side in 1..<maxSide) {
        val rowLimit = height - side
        val colLimit = width - side
        for (b in 0..<side) {
            val a = side - b
            for (top in 0..<rowLimit) {
                for (left in 0..<colLimit) {
                    if (!trees[top, left + b]) continue
                    if (!trees[top + b, left + side]) continue
                    if (!trees[top + a, left]) continue
                    if (!trees[top + side, left + a]) continue
                    total++
                    if (b == 0) aligned++
                }
            }
        }
    }

    println("Part 1: $aligned")
    println("Part 2: $total")
}
