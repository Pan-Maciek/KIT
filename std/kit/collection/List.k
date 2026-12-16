package kit.collection

import kit.core.*

// Lists: List, MutableList, ArrayList.

/// A read-only ordered collection of elements.
trait List<T> {
    /// The number of elements.
    fun size(): Int

    /// Whether the list has no elements.
    fun isEmpty(): Boolean = size() == 0

    /// Whether there is at least one element.
    fun isNotEmpty(): Boolean = !isEmpty()

    /// The element at `index`. Fails with IndexOutOfBoundsException when `index` is out of range.
    operator fun get(index: Int): T

    /// Whether some element equals `element`.
    operator fun contains(element: T): Boolean = indexOf(element) >= 0

    /// The index of the first element equal to `element`, or -1.
    fun indexOf(element: T): Int {
        for (i in 0 until size()) {
            if (get(i) == element) return i
        }
        return -1
    }

    /// Lists are equal if they hold equal elements in the same order. A list
    /// class overrides `hashCode()` to match.
    operator fun equals(other: List<T>): Boolean {
        if (size() != other.size()) return false
        for (i in 0 until size()) {
            if (this[i] != other[i]) return false
        }
        return true
    }

    /// The hash code matching `equals`: a list class overrides it.
    override fun hashCode(): ULong

    // The higher-order methods fail with whatever their function argument fails
    // with (`error E`), stopping at the first error. With a function that cannot
    // fail, E is `{}` and `E!T` is just `T`. An override declares E as well.

    /// Calls `action` on each element in order.
    fun <error E = {}> forEach(action: (T) -> E!Unit): E!Unit {
        for (i in 0 until size()) try action(get(i))
    }

    /// Builds a new list from the results of `transform` on each element in order.
    fun <R, error E = {}> map(transform: (T) -> E!R): E!List<R> {
        val out = ArrayList<R>.withCapacity(size())
        for (i in 0 until size()) out.add(try transform(get(i)))
        return out
    }

    /// Builds a new list of the elements for which `predicate` is true, in order.
    fun <error E = {}> filter(predicate: (T) -> E!Boolean): E!List<T> {
        val out = ArrayList<T>()
        for (i in 0 until size()) {
            val item = get(i)
            if (try predicate(item)) out.add(item)
        }
        return out
    }

    /// Whether `predicate` is true for at least one element.
    fun <error E = {}> any(predicate: (T) -> E!Boolean): E!Boolean =
        try indexOfFirst(predicate) >= 0

    /// Whether `predicate` is true for every element (true for an empty list).
    fun <error E = {}> all(predicate: (T) -> E!Boolean): E!Boolean {
        for (i in 0 until size()) {
            if (!try predicate(get(i))) return false
        }
        return true
    }

    /// Whether `predicate` is false for every element.
    fun <error E = {}> none(predicate: (T) -> E!Boolean): E!Boolean = !try any(predicate)

    /// Folds the elements from left to right, starting with `initial`.
    fun <R, error E = {}> fold(initial: R, combine: (R, T) -> E!R): E!R {
        var acc = initial
        for (i in 0 until size()) acc = try combine(acc, get(i))
        return acc
    }

    /// The index of the first element for which `predicate` is true, or -1.
    fun <error E = {}> indexOfFirst(predicate: (T) -> E!Boolean): E!Int {
        for (i in 0 until size()) {
            if (try predicate(get(i))) return i
        }
        return -1
    }

    /// A new mutable copy of the elements.
    fun toArray(): Array<T> {
        val out = allocArray<T>(size())
        for (i in 0 until size()) out[i] = get(i)
        return out
    }

    /// The element at `index`, or null for a negative or out-of-range index.
    fun getOrNull(index: Int): T? = if (index in 0..<size()) get(index) else null

    /// The first element. Fails when the list is empty.
    fun first(): T = get(0)

    /// The first element, or null when the list is empty.
    fun firstOrNull(): T? = getOrNull(0)

    /// The last element, or null when the list is empty.
    fun lastOrNull(): T? = getOrNull(size() - 1)

    /// The last element. Fails when the list is empty.
    fun last(): T = get(size() - 1)
}

/// A list that can be changed.
trait MutableList<T> : List<T> {
    /// Appends `element` and returns true.
    fun add(element: T): Boolean

    /// Replaces the element at `index` and returns the old element.
    operator fun set(index: Int, element: T): T

    /// Removes and returns the element at `index`.
    fun removeAt(index: Int): T

    /// Removes all elements.
    fun clear()

    /// Appends every element of `elements` in order; true if any was added.
    fun addAll(elements: List<T>): Boolean {
        var changed = false
        for (i in 0 until elements.size()) {
            if (add(elements[i])) changed = true
        }
        return changed
    }

    /// Removes the first element equal to `element`; true if one was removed.
    fun remove(element: T): Boolean {
        val i = indexOf(element)
        if (i < 0) return false
        removeAt(i)
        return true
    }

    /// Removes and returns the last element. Fails when the list is empty.
    fun pop(): T = removeAt(size() - 1)
}

/// A resizable array-backed `MutableList`.
class ArrayList<T> : MutableList<T> {
    private var data: Array<T>
    private var count: Int = 0

    /// Creates an empty list with room for eight elements.
    constructor fun new(): ArrayList<T> = ArrayList { data = allocArray<T>(8) }

    /// Creates an empty list with room for `capacity` elements. The capacity must be nonnegative.
    constructor fun withCapacity(capacity: Int): ArrayList<T> {
        require(capacity >= 0, "negative list capacity")
        return ArrayList { data = allocArray<T>(capacity) }
    }

    /// The number of elements.
    override fun size(): Int = count

    /// Whether the list has no elements.
    override fun isEmpty(): Boolean = count == 0

    private fun grow() {
        val nextCap = grownCapacity(data.size, count, 1)
        val next = allocArray<T>(nextCap)
        for (i in 0 until count) next[i] = data[i]
        data = next
    }

    /// The element at `index`. Fails with IndexOutOfBoundsException when out of range.
    override fun get(index: Int): T {
        if (index !in 0..<count) indexOutOfBounds(index, count)
        return data[index]
    }

    /// Replaces the element at `index` and returns the old element.
    override fun set(index: Int, element: T): T {
        if (index !in 0..<count) indexOutOfBounds(index, count)
        val old = data[index]
        data[index] = element
        return old
    }

    /// Appends `element`; always returns true.
    override fun add(element: T): Boolean {
        if (count == data.size) grow()
        data[count] = element
        count++
        return true
    }

    /// Inserts `element` at `index`, shifting later elements right.
    fun addAt(index: Int, element: T) {
        if (index !in 0..count) indexOutOfBounds(index, count)
        if (count == data.size) grow()
        var i = count
        while (i > index) {
            data[i] = data[i - 1]
            i--
        }
        data[index] = element
        count++
    }

    /// Removes and returns the element at `index`, shifting later elements left.
    override fun removeAt(index: Int): T {
        if (index !in 0..<count) indexOutOfBounds(index, count)
        val old = data[index]
        for (i in index until count - 1) {
            data[i] = data[i + 1]
        }
        count--
        data[count] = defaultValue<T>()
        return old
    }

    /// Removes and returns the last element. Fails when the list is empty.
    override fun pop(): T = removeAt(count - 1)

    /// The last element. Fails when the list is empty.
    override fun last(): T = get(count - 1)

    /// Removes all elements.
    override fun clear() {
        for (i in 0 until count) data[i] = defaultValue<T>()
        count = 0
    }

    /// The index of the first element equal to `element`, or -1.
    override fun indexOf(element: T): Int {
        for (i in 0 until count) {
            if (data[i] == element) return i
        }
        return -1
    }

    /// Whether some element equals `element`.
    override fun contains(element: T): Boolean = indexOf(element) >= 0

    /// The hash code matching `equals`.
    override fun hashCode(): ULong {
        var h = 1uL
        for (i in 0 until count) h = h * 31uL + hashOf(data[i])
        return h
    }

    /// A new mutable array copy of the elements.
    override fun toArray(): Array<T> {
        val out = allocArray<T>(count)
        for (i in 0 until count) out[i] = data[i]
        return out
    }

    /// Calls `action` on each element in order.
    override fun <error E = {}> forEach(action: (T) -> E!Unit): E!Unit {
        for (i in 0 until count) try action(data[i])
    }

    /// Builds a new list from the results of `transform` on each element in order.
    override fun <R, error E = {}> map(transform: (T) -> E!R): E!List<R> {
        val out = ArrayList<R>.withCapacity(count)
        for (i in 0 until count) out.add(try transform(data[i]))
        return out
    }

    /// Builds a new list of the elements for which `predicate` is true, in order.
    override fun <error E = {}> filter(predicate: (T) -> E!Boolean): E!List<T> {
        val out = ArrayList<T>()
        for (i in 0 until count) {
            val item = data[i]
            if (try predicate(item)) out.add(item)
        }
        return out
    }

    /// Whether `predicate` is true for at least one element.
    override fun <error E = {}> any(predicate: (T) -> E!Boolean): E!Boolean {
        for (i in 0 until count) {
            if (try predicate(data[i])) return true
        }
        return false
    }

    /// Whether `predicate` is true for every element (true for an empty list).
    override fun <error E = {}> all(predicate: (T) -> E!Boolean): E!Boolean {
        for (i in 0 until count) {
            if (!try predicate(data[i])) return false
        }
        return true
    }

    /// Folds the elements from left to right, starting with `initial`.
    override fun <R, error E = {}> fold(initial: R, combine: (R, T) -> E!R): E!R {
        var acc = initial
        for (i in 0 until count) acc = try combine(acc, data[i])
        return acc
    }

    /// The index of the first element for which `predicate` is true, or -1.
    override fun <error E = {}> indexOfFirst(predicate: (T) -> E!Boolean): E!Int {
        for (i in 0 until count) {
            if (try predicate(data[i])) return i
        }
        return -1
    }
}

/// An empty `ArrayList`.
fun <T> arrayListOf(): ArrayList<T> = ArrayList<T>()
