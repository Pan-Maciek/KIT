// Advent of Code 2026, Day 3: Foggy Forest (Part 1)
// Reads a grid of trees (#) and ground (.) from stdin and counts the
// grid-aligned squares whose four corners are all trees.
//   kit run examples/aoc-2026/day03.k < inputs/day03.txt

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

    val trees = Array<Int>(width * height)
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
            if (c == '#'.code) trees[row * width + col] = 1
            col++
        }
    }

    var squares = 0L
    val maxSide = if (width < height) width else height
    for (side in 1..<maxSide) {
        val rowLimit = height - side
        val colLimit = width - side
        for (top in 0..<rowLimit) {
            val topRow = top * width
            val bottomRow = (top + side) * width
            for (left in 0..<colLimit) {
                if (trees[topRow + left] == 0) continue
                if (trees[topRow + left + side] == 0) continue
                if (trees[bottomRow + left] == 0) continue
                if (trees[bottomRow + left + side] == 0) continue
                squares++
            }
        }
    }

    println("Part 1: $squares")
}
