// Advent of Code 2026, Day 11: Sprawling Warehouse
// Reads the accumulator assembly program, runs it from 2026 for the output
// location ID (Part 1), then works backwards over input intervals to count
// every location ID that produces item 2026 (Part 2).
//   kit run examples/aoc-2026/day11.k < inputs/day11.txt

import kit.collection.*
import kit.core.*
import kit.io.*

fun words(line: String): List<String> {
    val out = ArrayList<String>()
    var start = -1
    for (i in 0..<line.length) {
        val c = line.byteAt(i).toInt()
        if (c == 32 || c == 9) {
            if (start >= 0) {
                out.add(line.substring(start, i))
                start = -1
            }
        } else if (start < 0) {
            start = i
        }
    }
    if (start >= 0) out.add(line.substring(start))
    return out
}

fun addInterval(lows: ArrayList<Long>, highs: ArrayList<Long>, lo: Long, hi: Long) {
    if (lo > hi) return
    val n = lows.size()
    if (n > 0 && lo <= highs[n - 1] + 1L) {
        if (hi > highs[n - 1]) highs[n - 1] = hi
    } else {
        lows.add(lo)
        highs.add(hi)
    }
}

fun maxLong(a: Long, b: Long): Long = if (a > b) a else b

fun minLong(a: Long, b: Long): Long = if (a < b) a else b

fun main() {
    val text = try! readStdinText()
    val lines = text.lines().filter { it.isNotEmpty() }
    var acc = 2026L
    for (line in lines) {
        val w = words(line)
        var run = true
        if (w.size() > 5) {
            val limit = try! parseLong(w[8])
            if (w[7] == "<") run = acc < limit
            else run = acc > limit
        }
        if (!run) continue
        if (w[2] == "acc") {
            val x = try! parseLong(w[4])
            acc += x
        } else {
            val x = try! parseLong(w[2])
            acc = x - acc
        }
    }
    println("Part 1: $acc")

    var lows = ArrayList<Long>()
    var highs = ArrayList<Long>()
    lows.add(2026L)
    highs.add(2026L)
    var lineIndex = lines.size() - 1
    while (lineIndex >= 0) {
        val w = words(lines[lineIndex])
        lineIndex--
        val isAdd = w[2] == "acc"
        val value = try! parseLong(if (isAdd) w[4] else w[2])
        val hasCondition = w.size() > 5
        val n = lows.size()

        if (!hasCondition) {
            val nextLows = ArrayList<Long>()
            val nextHighs = ArrayList<Long>()
            if (isAdd) {
                for (i in 0..<n) {
                    nextLows.add(lows[i] - value)
                    nextHighs.add(highs[i] - value)
                }
            } else {
                var i = n - 1
                while (i >= 0) {
                    nextLows.add(value - highs[i])
                    nextHighs.add(value - lows[i])
                    i--
                }
            }
            lows = nextLows
            highs = nextHighs
            continue
        }

        val less = w[7] == "<"
        val limit = try! parseLong(w[8])
        val uLows = ArrayList<Long>()
        val uHighs = ArrayList<Long>()
        val tLows = ArrayList<Long>()
        val tHighs = ArrayList<Long>()

        if (less) {
            for (i in 0..<n) {
                val lo = maxLong(lows[i], limit)
                if (lo <= highs[i]) {
                    uLows.add(lo)
                    uHighs.add(highs[i])
                }
            }
            if (isAdd) {
                for (i in 0..<n) {
                    val lo = lows[i] - value
                    val hi = minLong(highs[i] - value, limit - 1L)
                    if (lo <= hi) {
                        tLows.add(lo)
                        tHighs.add(hi)
                    }
                }
            } else {
                var i = n - 1
                while (i >= 0) {
                    val lo = value - highs[i]
                    val hi = minLong(value - lows[i], limit - 1L)
                    if (lo <= hi) {
                        tLows.add(lo)
                        tHighs.add(hi)
                    }
                    i--
                }
            }
        } else {
            for (i in 0..<n) {
                val hi = minLong(highs[i], limit)
                if (lows[i] <= hi) {
                    uLows.add(lows[i])
                    uHighs.add(hi)
                }
            }
            if (isAdd) {
                for (i in 0..<n) {
                    val lo = maxLong(lows[i] - value, limit + 1L)
                    val hi = highs[i] - value
                    if (lo <= hi) {
                        tLows.add(lo)
                        tHighs.add(hi)
                    }
                }
            } else {
                var i = n - 1
                while (i >= 0) {
                    val lo = maxLong(value - highs[i], limit + 1L)
                    val hi = value - lows[i]
                    if (lo <= hi) {
                        tLows.add(lo)
                        tHighs.add(hi)
                    }
                    i--
                }
            }
        }

        val nextLows = ArrayList<Long>()
        val nextHighs = ArrayList<Long>()
        var i = 0
        var j = 0
        while (i < uLows.size() || j < tLows.size()) {
            if (j >= tLows.size() || (i < uLows.size() && uLows[i] <= tLows[j])) {
                addInterval(nextLows, nextHighs, uLows[i], uHighs[i])
                i++
            } else {
                addInterval(nextLows, nextHighs, tLows[j], tHighs[j])
                j++
            }
        }
        lows = nextLows
        highs = nextHighs
    }

    var count = 0L
    for (i in 0..<lows.size()) count += highs[i] - lows[i] + 1L
    println("Part 2: $count")
}
