// Advent of Code 2026, Day 5: Rhythmic Factory
// Reads fancy microwave buttons from stdin and prints the sum of all distinct
// numbers reachable from 0 in at most three button presses (Part 1), and with
// any number of presses under a four-digit screen limit (Part 2).
//   kit run examples/aoc-2026/day05.k < inputs/day05.txt

import kit.collection.*
import kit.core.*
import kit.io.*

sealed trait Button {
    fun apply(value: Long): Long
}

class AppendNumber(val number: Long, val scale: Long) : Button {
    override fun apply(value: Long): Long =
        if (value == 0L) number else value * scale + number
}

class Multiply(val factor: Long) : Button {
    override fun apply(value: Long): Long = value * factor
}

class Divide(val divisor: Long) : Button {
    init {
        require(divisor > 0L, "division by zero button")
    }

    override fun apply(value: Long): Long = value / divisor
}

class ReplaceDigit(val from: Int, val to: Int) : Button {
    init {
        require(from in 0..9 && to in 0..9, "replacement must use digits")
    }

    override fun apply(value: Long): Long {
        if (from == to) return value
        if (value == 0L) return if (from == 0) to.toLong() else 0L
        var v = value
        var result = 0L
        var place = 1L
        while (v > 0L) {
            var digit = (v % 10L).toInt()
            if (digit == from) digit = to
            result += digit.toLong() * place
            place *= 10L
            v /= 10L
        }
        return result
    }
}

class Octal : Button {
    override fun apply(value: Long): Long {
        if (value == 0L) return 0L
        var v = value
        var result = 0L
        var place = 1L
        while (v > 0L) {
            result += (v % 8L) * place
            place *= 10L
            v /= 8L
        }
        return result
    }
}

class Backspace : Button {
    override fun apply(value: Long): Long = if (value < 10L) 0L else value / 10L
}

fun parseButton(label: String): Button {
    if (label == "oct") return Octal()
    if (label == "bksp") return Backspace()
    val first = label.byteAt(0).toInt()
    if (first == '*'.code) return Multiply(try! parseLong(label.substring(1)))
    if (first == '/'.code) return Divide(try! parseLong(label.substring(1)))
    val arrow = label.indexOf("->")
    if (arrow >= 0) {
        val from = try! parseInt(label.substring(0, arrow))
        val to = try! parseInt(label.substring(arrow + 2))
        return ReplaceDigit(from, to)
    }
    var scale = 1L
    for (i in 0..<label.length) scale *= 10L
    return AppendNumber(try! parseLong(label), scale)
}

fun main() {
    val text = try! readStdinText()
    val buttons = ArrayList<Button>()
    var i = 0
    while (i < text.length) {
        while (i < text.length && text.byteAt(i).toInt() != '['.code) i++
        if (i >= text.length) break
        i++
        val start = i
        while (i < text.length && text.byteAt(i).toInt() != ']'.code) i++
        if (i >= text.length) throw IllegalArgumentException("unterminated button")
        buttons.add(parseButton(text.substring(start, i)))
        i++
    }
    require(buttons.isNotEmpty(), "no buttons")

    val seen = HashSet<Long>()
    var frontier = ArrayList<Long>()
    seen.add(0L)
    frontier.add(0L)
    var sum = 0L
    for (step in 0..<3) {
        val next = ArrayList<Long>()
        for (j in 0 until frontier.size()) {
            val value = frontier[j]
            for (k in 0 until buttons.size()) {
                val result = buttons[k].apply(value)
                if (seen.add(result)) {
                    next.add(result)
                    sum += result
                }
            }
        }
        frontier = next
    }

    val reachable = HashSet<Int>()
    val queue = ArrayList<Int>()
    reachable.add(0)
    queue.add(0)
    var sumAll = 0L
    var head = 0
    while (head < queue.size()) {
        val value = queue[head]
        head++
        for (k in 0 until buttons.size()) {
            var result = buttons[k].apply(value.toLong())
            if (result > 9999L) result = value.toLong()
            val next = result.toInt()
            if (reachable.add(next)) {
                queue.add(next)
                sumAll += next.toLong()
            }
        }
    }

    println("Part 1: $sum")
    println("Part 2: $sumAll")
}
