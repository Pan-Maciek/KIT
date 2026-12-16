package kit.collection

import kit.core.*

/// A mutable frequency table from elements to their occurrence counts.
///
/// Missing elements have count 0: `counter[item]` reads 0 without inserting the
/// item, and `item in counter` is false. Elements use `==` and `hashCode()`.
/// Iteration order is unspecified (currently hash-slot order). Counts are
/// always non-negative.
class Counter<T> {
    private val counts = HashMap<T, Int>()
    private var totalCount = 0

    /// Adds one occurrence of `item`.
    fun add(item: T) {
        add(item, 1)
    }

    /// Adds `amount` occurrences of `item`. Fails with IllegalArgumentException
    /// when `amount` is negative. Adding 0 does nothing.
    fun add(item: T, amount: Int) {
        require(amount >= 0, "counter increment must be non-negative")
        if (amount == 0) return
        counts[item] = counts.getOrDefault(item, 0) + amount
        totalCount += amount
    }

    /// Adds each occurrence of every element in `items`.
    fun addAll(items: List<T>) {
        for (i in 0 until items.size()) add(items[i])
    }

    /// Adds every count from `other` to this counter.
    fun addAll(other: Counter<T>) {
        val snapshot = other.entries()
        for (i in 0 until snapshot.size()) add(snapshot[i].key, snapshot[i].value)
    }

    /// The occurrence count of `item`, or 0 when it is absent.
    operator fun get(item: T): Int = counts.getOrDefault(item, 0)

    /// Sets the occurrence count of `item` to `value` and updates `total()`.
    /// A value of 0 removes the element. Fails with IllegalArgumentException
    /// when `value` is negative.
    operator fun set(item: T, value: Int) {
        require(value >= 0, "counter value must be non-negative")
        val old = counts.getOrDefault(item, 0)
        if (value == 0) {
            if (old != 0) {
                counts.remove(item)
                totalCount -= old
            }
        } else {
            counts[item] = value
            totalCount += value - old
        }
    }

    /// Whether `item` occurs at least once.
    operator fun contains(item: T): Boolean = counts.containsKey(item)

    /// The number of distinct elements.
    fun size(): Int = counts.size()

    /// Whether no elements are counted.
    fun isEmpty(): Boolean = counts.isEmpty()

    /// Whether at least one element is counted.
    fun isNotEmpty(): Boolean = !isEmpty()

    /// The sum of all occurrence counts.
    fun total(): Int = totalCount

    /// Removes `item` entirely and returns its previous count, or 0 when absent.
    fun remove(item: T): Int {
        val old = counts.remove(item)
        if (old == null) return 0
        totalCount -= old
        return old
    }

    /// Removes every element and resets `total()` to 0.
    fun clear() {
        counts.clear()
        totalCount = 0
    }

    /// A snapshot of the distinct elements in hash-slot order.
    fun keys(): List<T> = counts.keys()

    /// A snapshot of the `(element, count)` entries in hash-slot order.
    fun entries(): List<MapEntry<T, Int>> = counts.entries()

    /// The `k` entries with the largest counts, ordered from largest to
    /// smallest. Ties are arbitrary. Returns at most `size()` entries; a
    /// non-positive `k` returns an empty list. Runs in O(n log k) time.
    fun topK(k: Int): List<MapEntry<T, Int>> = selectK(k, true)

    /// The `k` entries with the smallest counts, ordered from smallest to
    /// largest. Ties are arbitrary. Returns at most `size()` entries; a
    /// non-positive `k` returns an empty list. Runs in O(n log k) time.
    fun bottomK(k: Int): List<MapEntry<T, Int>> = selectK(k, false)

    /// Counters are equal when they have the same elements with the same counts.
    operator fun equals(other: Counter<T>): Boolean {
        if (size() != other.size()) return false
        val mine = counts.entries()
        for (i in 0 until mine.size()) {
            val entry = mine[i]
            if (!other.contains(entry.key) || other[entry.key] != entry.value) return false
        }
        return true
    }

    /// The hash code matching `equals`, independent of iteration order.
    override fun hashCode(): ULong {
        var h = 0uL
        val mine = counts.entries()
        for (i in 0 until mine.size()) {
            h += hashOf(mine[i].key) xor hashOf(mine[i].value)
        }
        return h
    }

    // Heap root is the worst kept entry: the smallest count for topK, the
    // largest count for bottomK. A new entry replaces it when it is better.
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
