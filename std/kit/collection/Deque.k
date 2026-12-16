package kit.collection

import kit.core.*

// Deques: Deque, MutableDeque, ArrayDeque.

/// A read-only double-ended queue of elements.
trait Deque<T> {
    /// The number of elements.
    fun size(): Int

    /// Whether the deque has no elements.
    fun isEmpty(): Boolean = size() == 0

    /// Whether there is at least one element.
    fun isNotEmpty(): Boolean = !isEmpty()

    /// The first element. Fails when the deque is empty.
    fun first(): T

    /// The first element, or null when the deque is empty.
    fun firstOrNull(): T? = if (isEmpty()) null else first()

    /// The last element. Fails when the deque is empty.
    fun last(): T

    /// The last element, or null when the deque is empty.
    fun lastOrNull(): T? = if (isEmpty()) null else last()
}

/// A deque that can be changed at either end.
trait MutableDeque<T> : Deque<T> {
    /// Adds `element` at the back. Same as `addLast`.
    fun add(element: T) {
        addLast(element)
    }

    /// Adds `element` at the front.
    fun addFirst(element: T)

    /// Adds `element` at the back.
    fun addLast(element: T)

    /// Removes and returns the first element. Fails when the deque is empty.
    fun removeFirst(): T

    /// Removes and returns the last element. Fails when the deque is empty.
    fun removeLast(): T

    /// Removes and returns the first element, or null when the deque is empty.
    fun removeFirstOrNull(): T? = if (isEmpty()) null else removeFirst()

    /// Removes and returns the last element, or null when the deque is empty.
    fun removeLastOrNull(): T? = if (isEmpty()) null else removeLast()

    /// Removes all elements.
    fun clear()
}

/// A resizable circular-array implementation of `MutableDeque`.
class ArrayDeque<T> : MutableDeque<T> {
    private var data: Array<T>
    private var head: Int = 0
    private var count: Int = 0

    /// Creates an empty deque with room for eight elements.
    constructor fun new(): ArrayDeque<T> = ArrayDeque { data = allocArray<T>(8) }

    /// Creates an empty deque with room for `capacity` elements. The capacity must be nonnegative.
    constructor fun withCapacity(capacity: Int): ArrayDeque<T> {
        require(capacity >= 0, "negative deque capacity")
        return ArrayDeque { data = allocArray<T>(capacity) }
    }

    /// The number of elements.
    override fun size(): Int = count

    /// Whether the deque has no elements.
    override fun isEmpty(): Boolean = count == 0

    private fun slot(offset: Int): Int {
        val index = head + offset
        return if (index >= data.size) index - data.size else index
    }

    private fun grow() {
        val nextCap = grownCapacity(data.size, count, 1)
        val next = allocArray<T>(nextCap)
        for (i in 0 until count) next[i] = data[slot(i)]
        data = next
        head = 0
    }

    /// Adds `element` at the front.
    override fun addFirst(element: T) {
        if (count == data.size) grow()
        if (head == 0) head = data.size - 1 else head--
        data[head] = element
        count++
    }

    /// Adds `element` at the back.
    override fun addLast(element: T) {
        if (count == data.size) grow()
        data[slot(count)] = element
        count++
    }

    /// The first element. Fails when the deque is empty.
    override fun first(): T {
        if (count == 0) indexOutOfBounds(0, 0)
        return data[head]
    }

    /// The last element. Fails when the deque is empty.
    override fun last(): T {
        if (count == 0) indexOutOfBounds(0, 0)
        return data[slot(count - 1)]
    }

    /// Removes and returns the first element. Fails when the deque is empty.
    override fun removeFirst(): T {
        if (count == 0) indexOutOfBounds(0, 0)
        val old = data[head]
        data[head] = defaultValue<T>()
        if (head + 1 == data.size) head = 0 else head++
        count--
        return old
    }

    /// Removes and returns the last element. Fails when the deque is empty.
    override fun removeLast(): T {
        if (count == 0) indexOutOfBounds(0, 0)
        val index = slot(count - 1)
        val old = data[index]
        data[index] = defaultValue<T>()
        count--
        return old
    }

    /// Removes all elements.
    override fun clear() {
        for (i in 0 until count) data[slot(i)] = defaultValue<T>()
        head = 0
        count = 0
    }
}
