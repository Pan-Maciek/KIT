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

    // The k entries with the largest counts, best first. Ties are arbitrary.
    fun topK(k: Int): List<MapEntry<T, Int>> = selectK(k, true)

    // The k entries with the smallest counts, smallest first. Ties are arbitrary.
    fun bottomK(k: Int): List<MapEntry<T, Int>> = selectK(k, false)

    private fun isWorse(a: MapEntry<T, Int>, b: MapEntry<T, Int>, largest: Boolean): Boolean =
        if (largest) a.value < b.value else a.value > b.value

    private fun isBetter(a: MapEntry<T, Int>, b: MapEntry<T, Int>, largest: Boolean): Boolean =
        if (largest) a.value > b.value else a.value < b.value

    private fun siftDown(heap: MutableList<MapEntry<T, Int>>, start: Int, largest: Boolean) {
        var i = start
        val n = heap.size()
        while (true) {
            val left = 2 * i + 1
            if (left >= n) return
            var worst = left
            val right = left + 1
            if (right < n && isWorse(heap[right], heap[left], largest)) worst = right
            if (!isWorse(heap[worst], heap[i], largest)) return
            val tmp = heap[i]
            heap[i] = heap[worst]
            heap[worst] = tmp
            i = worst
        }
    }

    private fun buildHeap(heap: MutableList<MapEntry<T, Int>>, largest: Boolean) {
        var i = heap.size() / 2 - 1
        while (i >= 0) {
            siftDown(heap, i, largest)
            i--
        }
    }

    private fun reverse(list: MutableList<MapEntry<T, Int>>) {
        var lo = 0
        var hi = list.size() - 1
        while (lo < hi) {
            val tmp = list[lo]
            list[lo] = list[hi]
            list[hi] = tmp
            lo++
            hi--
        }
    }

    private fun selectK(k: Int, largest: Boolean): List<MapEntry<T, Int>> {
        if (k <= 0) return ArrayList<MapEntry<T, Int>>()
        val all = counts.entries()
        val limit = if (k < all.size()) k else all.size()
        val heap = ArrayList<MapEntry<T, Int>>.withCapacity(limit)
        var i = 0
        while (i < limit) {
            heap.add(all[i])
            i++
        }
        buildHeap(heap, largest)
        while (i < all.size()) {
            val entry = all[i]
            if (isBetter(entry, heap[0], largest)) {
                heap[0] = entry
                siftDown(heap, 0, largest)
            }
            i++
        }
        val out = ArrayList<MapEntry<T, Int>>.withCapacity(limit)
        while (heap.isNotEmpty()) {
            out.add(heap[0])
            val last = heap.pop()
            if (heap.isNotEmpty()) {
                heap[0] = last
                siftDown(heap, 0, largest)
            }
        }
        reverse(out)
        return out
    }
}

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
