// Advent of Code 2026, Day 1: Dusty Shed
// Reads whitespace-separated IDs from stdin and prints the products of the
// three most common and three least common IDs.
//   kit run examples/aoc-2026/day01.k < inputs/day01.txt

import kit.collection.*
import kit.core.*
import kit.io.*
import kit.text.*

class Counter<T> {
    private val counts = HashMap<T, Int>()
    private var totalCount = 0

    fun add(item: T) {
        counts[item] = counts.getOrDefault(item, 0) + 1
        totalCount++
    }

    fun add(item: T, amount: Int) {
        require(amount >= 0, "counter increment must be non-negative")
        if (amount == 0) return
        counts[item] = counts.getOrDefault(item, 0) + amount
        totalCount += amount
    }

    operator fun get(item: T): Int = counts.getOrDefault(item, 0)
    fun size(): Int = counts.size()
    fun isEmpty(): Boolean = counts.isEmpty()
    fun total(): Int = totalCount
    fun entries(): List<MapEntry<T, Int>> = counts.entries()
}

struct IdCount(val id: Int, val count: Int)

fun comesBefore(a: IdCount, b: IdCount): Boolean =
    if (a.count != b.count) a.count < b.count else a.id < b.id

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

    val items = ArrayList<IdCount>.withCapacity(counts.size())
    for (entry in counts.entries()) items.add(IdCount(entry.key, entry.value))
    if (items.size() < 3) throw IllegalArgumentException("need at least three distinct IDs")

    for (i in 1 until items.size()) {
        val current = items[i]
        var j = i - 1
        while (j >= 0 && comesBefore(current, items[j])) {
            items[j + 1] = items[j]
            j--
        }
        items[j + 1] = current
    }

    val n = items.size()
    val mostCommon = items[n - 1].id.toLong() * items[n - 2].id.toLong() * items[n - 3].id.toLong()
    val leastCommon = items[0].id.toLong() * items[1].id.toLong() * items[2].id.toLong()

    println("Part 1: $mostCommon")
    println("Part 2: $leastCommon")
}
