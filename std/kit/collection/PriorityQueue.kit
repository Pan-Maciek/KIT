package kit.collection

import kit.core.*

/// A binary min-heap whose order is given by a comparison function.
///
/// `comesBefore(a, b)` is true when `a` should be removed before `b`.
class PriorityQueue<T> {
    private val items = ArrayList<T>()
    private val before: (T, T) -> Boolean

    /// Creates an empty queue ordered by `comesBefore`.
    constructor fun new(comesBefore: (T, T) -> Boolean): PriorityQueue<T> = PriorityQueue {
        before = comesBefore
    }

    /// The number of elements.
    fun size(): Int = items.size()

    /// Whether the queue has no elements.
    fun isEmpty(): Boolean = items.isEmpty()

    /// Whether there is at least one element.
    fun isNotEmpty(): Boolean = !isEmpty()

    private fun swap(a: Int, b: Int) {
        val tmp = items[a]
        items[a] = items[b]
        items[b] = tmp
    }

    private fun siftUp(start: Int) {
        var i = start
        while (i > 0) {
            val parent = (i - 1) / 2
            if (!before(items[i], items[parent])) break
            swap(parent, i)
            i = parent
        }
    }

    private fun siftDown(start: Int) {
        var i = start
        while (true) {
            val left = 2 * i + 1
            if (left >= items.size()) break
            var best = left
            val right = left + 1
            if (right < items.size() && before(items[right], items[left])) best = right
            if (!before(items[best], items[i])) break
            swap(i, best)
            i = best
        }
    }

    /// Adds `item`.
    fun add(item: T) {
        items.add(item)
        siftUp(items.size() - 1)
    }

    /// The first element in order, or null when the queue is empty.
    fun peek(): T? = items.firstOrNull()

    /// Removes and returns the first element in order. Fails when the queue is empty.
    fun remove(): T {
        if (items.isEmpty()) indexOutOfBounds(0, 0)
        val top = items[0]
        val last = items.pop()
        if (items.isNotEmpty()) {
            items[0] = last
            siftDown(0)
        }
        return top
    }

    /// Removes and returns the first element in order, or null when the queue is empty.
    fun removeOrNull(): T? = if (isEmpty()) null else remove()

    /// Removes all elements.
    fun clear() {
        items.clear()
    }
}
