package kit.collection

// Sets: Set, MutableSet, HashSet.

/// A read-only set of unique elements.
///
/// Iteration order is unspecified unless a concrete implementation says
/// otherwise. Elements use `==` and `hashCode()`.
trait Set<T> {
    /// The number of elements.
    fun size(): Int

    /// Whether the set has no elements.
    fun isEmpty(): Boolean = size() == 0

    /// Whether there is at least one element.
    fun isNotEmpty(): Boolean = !isEmpty()

    /// Whether `element` is in the set.
    operator fun contains(element: T): Boolean

    /// The elements as a list in the set's iteration order.
    fun toList(): List<T>

    // The higher-order methods fail with whatever their function argument fails
    // with (`error E`), stopping at the first error.

    /// Calls `action` on each element.
    fun <error E = {}> forEach(action: (T) -> E!Unit): E!Unit {
        val mine = toList()
        for (i in 0 until mine.size()) try action(mine[i])
    }

    /// Whether `predicate` is true for at least one element.
    fun <error E = {}> any(predicate: (T) -> E!Boolean): E!Boolean {
        val mine = toList()
        for (i in 0 until mine.size()) {
            if (try predicate(mine[i])) return true
        }
        return false
    }

    /// Whether `predicate` is true for every element (true for an empty set).
    fun <error E = {}> all(predicate: (T) -> E!Boolean): E!Boolean {
        val mine = toList()
        for (i in 0 until mine.size()) {
            if (!try predicate(mine[i])) return false
        }
        return true
    }

    /// Whether `predicate` is false for every element.
    fun <error E = {}> none(predicate: (T) -> E!Boolean): E!Boolean = !try any(predicate)

    /// Sets are equal if they hold the same elements. A set class overrides
    /// `hashCode()` to match.
    operator fun equals(other: Set<T>): Boolean {
        if (size() != other.size()) return false
        val mine = toList()
        for (i in 0 until mine.size()) {
            if (mine[i] !in other) return false
        }
        return true
    }

    /// The hash code matching `equals`, independent of iteration order.
    override fun hashCode(): ULong
}

/// A set that can be changed.
trait MutableSet<T> : Set<T> {
    /// Adds `element`; false if it was already present.
    fun add(element: T): Boolean

    /// Removes `element`; false if it was not present.
    fun remove(element: T): Boolean

    /// Removes all elements.
    fun clear()
}

/// A `MutableSet` using open addressing with linear probing.
///
/// Iteration order is unspecified (currently hash-slot order).
class HashSet<T> : MutableSet<T> {
    // Open addressing with linear probing, as in HashMap.
    // states[i]: 0 = empty, 1 = occupied, 2 = tombstone
    private var states: Array<Byte> = Array<Byte>(16)
    private var elems: Array<T> = allocArray<T>(16)
    private var count: Int = 0
    private var used: Int = 0

    /// The number of elements.
    override fun size(): Int = count

    /// Whether the set has no elements.
    override fun isEmpty(): Boolean = count == 0

    private fun findSlot(element: T): Int {
        val mask = states.size - 1
        var idx = hashOf(element).toInt() and mask
        while (true) {
            val st = states[idx].toInt()
            if (st == 0) return -1
            if (st == 1 && elems[idx] == element) return idx
            idx = idx + 1 and mask
        }
    }

    private fun rehash(newCap: Int) {
        val oldStates = states
        val oldElems = elems
        states = Array<Byte>(newCap)
        elems = allocArray<T>(newCap)
        count = 0
        used = 0
        for (i in 0 until oldStates.size) {
            if (oldStates[i].toInt() == 1) add(oldElems[i])
        }
    }

    /// Whether `element` is in the set.
    override fun contains(element: T): Boolean = findSlot(element) >= 0

    /// Adds `element`; false if it was already present.
    override fun add(element: T): Boolean {
        if (findSlot(element) >= 0) return false
        if ((used + 1) * 4 >= states.size * 3) {
            rehash(if (count * 2 >= states.size) states.size * 2 else states.size)
        }
        val mask = states.size - 1
        var idx = hashOf(element).toInt() and mask
        while (states[idx].toInt() == 1) idx = idx + 1 and mask
        if (states[idx].toInt() == 0) used++
        states[idx] = 1.toByte()
        elems[idx] = element
        count++
        return true
    }

    /// Removes `element`; false if it was not present.
    override fun remove(element: T): Boolean {
        val slot = findSlot(element)
        if (slot < 0) return false
        states[slot] = 2.toByte()
        elems[slot] = defaultValue<T>()
        count--
        return true
    }

    /// Removes all elements.
    override fun clear() {
        for (i in 0 until states.size) {
            if (states[i].toInt() == 1) elems[i] = defaultValue<T>()
            states[i] = 0.toByte()
        }
        count = 0
        used = 0
    }

    /// The hash code matching `equals`, independent of iteration order.
    override fun hashCode(): ULong {
        var h = 0uL
        for (i in 0 until states.size) {
            if (states[i].toInt() == 1) h += hashOf(elems[i])
        }
        return h
    }

    /// The elements in hash-slot order.
    override fun toList(): List<T> {
        val out = ArrayList<T>.withCapacity(count)
        for (i in 0 until states.size) {
            if (states[i].toInt() == 1) out.add(elems[i])
        }
        return out
    }
}

/// An empty `HashSet`.
fun <T> hashSetOf(): HashSet<T> = HashSet<T>()
