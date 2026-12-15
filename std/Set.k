// Sets: Set, MutableSet, HashSet.

trait Set<T> {
    fun size(): Int
    fun isEmpty(): Boolean
    operator fun contains(element: T): Boolean
    fun toList(): List<T>

    // Sets are equal if they hold the same elements. A set class overrides
    // hashCode() to match.
    operator fun equals(other: Set<T>): Boolean {
        if (size() != other.size()) return false
        val mine = toList()
        for (i in 0 until mine.size()) {
            if (!other.contains(mine.get(i))) return false
        }
        return true
    }

    override fun hashCode(): ULong
}

trait MutableSet<T> : Set<T> {
    // Adds `element`; false if it was already present.
    fun add(element: T): Boolean
    // Removes `element`; false if it was not present.
    fun remove(element: T): Boolean
    fun clear()
}

class HashSet<T> : MutableSet<T> {
    // Open addressing with linear probing, as in HashMap.
    // states[i]: 0 = empty, 1 = occupied, 2 = tombstone
    private var states: Array<Byte> = Array<Byte>(16)
    private var elems: Array<T> = allocArray<T>(16)
    private var count: Int = 0
    private var used: Int = 0

    override fun size(): Int = count
    override fun isEmpty(): Boolean = count == 0

    private fun findSlot(element: T): Int {
        val mask = states.size - 1
        var idx = hashOf(element).toInt() and mask
        while (true) {
            val st = states[idx].toInt()
            if (st == 0) return -1
            if (st == 1 && elems[idx] == element) return idx
            idx = (idx + 1) and mask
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

    override fun contains(element: T): Boolean = findSlot(element) >= 0

    override fun add(element: T): Boolean {
        if (findSlot(element) >= 0) return false
        if ((used + 1) * 4 >= states.size * 3) {
            rehash(if (count * 2 >= states.size) states.size * 2 else states.size)
        }
        val mask = states.size - 1
        var idx = hashOf(element).toInt() and mask
        while (states[idx].toInt() == 1) idx = (idx + 1) and mask
        if (states[idx].toInt() == 0) used++
        states[idx] = 1.toByte()
        elems[idx] = element
        count++
        return true
    }

    override fun remove(element: T): Boolean {
        val slot = findSlot(element)
        if (slot < 0) return false
        states[slot] = 2.toByte()
        elems[slot] = defaultValue<T>()
        count--
        return true
    }

    override fun clear() {
        for (i in 0 until states.size) {
            if (states[i].toInt() == 1) elems[i] = defaultValue<T>()
            states[i] = 0.toByte()
        }
        count = 0
        used = 0
    }

    override fun hashCode(): ULong {
        var h = 0uL
        for (i in 0 until states.size) {
            if (states[i].toInt() == 1) h += hashOf(elems[i])
        }
        return h
    }

    override fun toList(): List<T> {
        val out = ArrayList<T>()
        for (i in 0 until states.size) {
            if (states[i].toInt() == 1) out.add(elems[i])
        }
        return out
    }
}

fun <T> hashSetOf(): HashSet<T> = HashSet<T>()
fun <T> mutableSetOf(): MutableSet<T> = HashSet<T>()
