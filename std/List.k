// Lists: List, MutableList, ArrayList.

interface List<T> {
    fun size(): Int
    fun isEmpty(): Boolean
    fun get(index: Int): T
    fun contains(element: T): Boolean
    fun indexOf(element: T): Int

    // Lists are equal if they hold equal elements in the same order. A list
    // class overrides hashCode() to match.
    operator fun equals(other: List<T>): Boolean {
        if (size() != other.size()) return false
        for (i in 0 until size()) {
            if (get(i) != other.get(i)) return false
        }
        return true
    }

    fun hashCode(): ULong

    fun forEach(action: (T) -> Unit) {
        for (i in 0 until size()) action(get(i))
    }

    fun <R> map(transform: (T) -> R): ArrayList<R> {
        val out = ArrayList<R>()
        for (i in 0 until size()) out.add(transform(get(i)))
        return out
    }

    fun filter(predicate: (T) -> Boolean): ArrayList<T> {
        val out = ArrayList<T>()
        for (i in 0 until size()) {
            val item = get(i)
            if (predicate(item)) out.add(item)
        }
        return out
    }

    fun any(predicate: (T) -> Boolean): Boolean = indexOfFirst(predicate) >= 0

    fun all(predicate: (T) -> Boolean): Boolean {
        for (i in 0 until size()) {
            if (!predicate(get(i))) return false
        }
        return true
    }

    fun none(predicate: (T) -> Boolean): Boolean = !any(predicate)

    fun <R> fold(initial: R, combine: (R, T) -> R): R {
        var acc = initial
        for (i in 0 until size()) acc = combine(acc, get(i))
        return acc
    }

    fun indexOfFirst(predicate: (T) -> Boolean): Int {
        for (i in 0 until size()) {
            if (predicate(get(i))) return i
        }
        return -1
    }
}

interface MutableList<T> : List<T> {
    fun add(element: T): Boolean
    fun set(index: Int, element: T): T
    fun removeAt(index: Int): T
    fun clear()
}

class ArrayList<T> : MutableList<T> {
    private var data: Array<T> = allocArray<T>(8)
    private var count: Int = 0

    override fun size(): Int = count
    override fun isEmpty(): Boolean = count == 0

    private fun grow() {
        val nextCap = data.size * 2
        val next = allocArray<T>(nextCap)
        for (i in 0 until count) next[i] = data[i]
        data = next
    }

    override fun get(index: Int): T {
        if (index < 0 || index >= count) indexOutOfBounds(index, count)
        return data[index]
    }

    override fun set(index: Int, element: T): T {
        if (index < 0 || index >= count) indexOutOfBounds(index, count)
        val old = data[index]
        data[index] = element
        return old
    }

    override fun add(element: T): Boolean {
        if (count == data.size) grow()
        data[count] = element
        count++
        return true
    }

    fun addAt(index: Int, element: T) {
        if (index < 0 || index > count) indexOutOfBounds(index, count)
        if (count == data.size) grow()
        var i = count
        while (i > index) {
            data[i] = data[i - 1]
            i--
        }
        data[index] = element
        count++
    }

    override fun removeAt(index: Int): T {
        if (index < 0 || index >= count) indexOutOfBounds(index, count)
        val old = data[index]
        for (i in index until count - 1) {
            data[i] = data[i + 1]
        }
        count--
        data[count] = defaultValue<T>()
        return old
    }

    fun pop(): T = removeAt(count - 1)

    fun last(): T = get(count - 1)

    override fun clear() {
        for (i in 0 until count) data[i] = defaultValue<T>()
        count = 0
    }

    override fun indexOf(element: T): Int {
        for (i in 0 until count) {
            if (data[i] == element) return i
        }
        return -1
    }

    override fun contains(element: T): Boolean = indexOf(element) >= 0

    override fun hashCode(): ULong {
        var h = 1uL
        for (i in 0 until count) h = h * 31uL + hashOf(data[i])
        return h
    }

    fun addAll(other: List<T>) {
        for (i in 0 until other.size()) add(other.get(i))
    }

    fun toArray(): Array<T> {
        val out = allocArray<T>(count)
        for (i in 0 until count) out[i] = data[i]
        return out
    }

    override fun forEach(action: (T) -> Unit) {
        for (i in 0 until count) action(data[i])
    }

    override fun <R> map(transform: (T) -> R): ArrayList<R> {
        val out = ArrayList<R>()
        for (i in 0 until count) out.add(transform(data[i]))
        return out
    }

    override fun filter(predicate: (T) -> Boolean): ArrayList<T> {
        val out = ArrayList<T>()
        for (i in 0 until count) {
            val item = data[i]
            if (predicate(item)) out.add(item)
        }
        return out
    }

    override fun any(predicate: (T) -> Boolean): Boolean {
        for (i in 0 until count) {
            if (predicate(data[i])) return true
        }
        return false
    }

    override fun all(predicate: (T) -> Boolean): Boolean {
        for (i in 0 until count) {
            if (!predicate(data[i])) return false
        }
        return true
    }

    override fun <R> fold(initial: R, combine: (R, T) -> R): R {
        var acc = initial
        for (i in 0 until count) acc = combine(acc, data[i])
        return acc
    }

    override fun indexOfFirst(predicate: (T) -> Boolean): Int {
        for (i in 0 until count) {
            if (predicate(data[i])) return i
        }
        return -1
    }
}

fun <T> arrayListOf(): ArrayList<T> = ArrayList<T>()
fun <T> mutableListOf(): MutableList<T> = ArrayList<T>()
