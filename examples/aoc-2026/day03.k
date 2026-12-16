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
    val data = try! readStdinAll()

    var width = 0
    var height = 0
    var lineWidth = 0
    for (byte in data) {
        val c = byte.toInt()
        if (c == 10 || c == 13) {
            if (lineWidth > 0) {
                if (width == 0) width = lineWidth
                else require(lineWidth == width, "inconsistent row width")
                height++
                lineWidth = 0
            }
        } else if (c == '#'.code || c == '.'.code) {
            lineWidth++
        } else {
            throw IllegalArgumentException("unexpected character in input")
        }
    }
    if (lineWidth > 0) {
        if (width == 0) width = lineWidth
        else require(lineWidth == width, "inconsistent row width")
        height++
    }
    require(width > 0 && height > 0, "empty map")

    val trees = Grid<Boolean>(width, height, false)
    var row = 0
    var col = 0
    for (byte in data) {
        val c = byte.toInt()
        if (c == 10 || c == 13) {
            if (col > 0) {
                row++
                col = 0
            }
        } else {
            if (c == '#'.code) trees[row, col] = true
            col++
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
