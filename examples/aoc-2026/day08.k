// Advent of Code 2026, Day 8: Word Pass
// Reads the seed and password position parameters, prints the generated
// password (Part 1), then finds the password at the much larger offset (Part 2)
// by tracing indices back through the extension steps.
//   kit run examples/aoc-2026/day08.k < inputs/day08.txt

import kit.core.*
import kit.io.*

fun lengthAfter(seedLength: Long, step: Long): Long = seedLength + step * (step + 1L) / 2L

fun stepFor(seedLength: Long, index: Long): Long {
    var high = 1L
    while (lengthAfter(seedLength, high) <= index) high *= 2L
    var low = 1L
    while (low < high) {
        val mid = (low + high) / 2L
        if (lengthAfter(seedLength, mid) > index) high = mid
        else low = mid + 1L
    }
    return low
}

fun charAt(seed: String, index: Long): UByte {
    var idx = index
    val seedLength = seed.length.toLong()
    while (idx >= seedLength) {
        val step = stepFor(seedLength, idx)
        val before = seedLength + (step - 1L) * step / 2L
        val tailOffset = idx - before
        idx = 2L * step - 2L - tailOffset
    }
    return seed.byteAt(idx.toInt())
}

fun passwordAt(seed: String, start: Long, length: Int): String {
    val sb = StringBuilder()
    for (i in 0..<length) sb.appendByte(charAt(seed, start - 1L + i.toLong()))
    return sb.toString()
}

fun afterColon(line: String): String {
    val colon = line.indexOf(':')
    var i = colon + 1
    while (i < line.length && line.byteAt(i).toInt() == 32) i++
    return line.substring(i)
}

fun main() {
    val text = try! readStdinText()
    val lines = text.lines().filter { it.isNotEmpty() }
    val seed = afterColon(lines[0])
    val passStart = try! parseInt(afterColon(lines[1]))
    val passLength = try! parseInt(afterColon(lines[2]))

    val needed = passStart + passLength - 1
    var s = seed
    var step = 1
    while (s.length < needed) {
        val from = step - 1
        val to = from + step
        val sb = StringBuilder()
        var i = to - 1
        while (i >= from) {
            sb.appendByte(s.byteAt(i))
            i--
        }
        s = s + sb.toString()
        step++
    }

    val password = s.substring(passStart - 1, passStart - 1 + passLength)
    val hugeStart = passStart.toLong() + 100000000000000L
    val secondPassword = passwordAt(seed, hugeStart, passLength)
    println("Part 1: $password")
    println("Part 2: $secondPassword")
}
