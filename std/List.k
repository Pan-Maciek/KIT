// Lists: List, MutableList, ArrayList.

trait List<T> {
    fun size(): Int
    fun isEmpty(): Boolean
    operator fun get(index: Int): T
    operator fun contains(element: T): Boolean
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

    override fun hashCode(): ULong

    // The higher-order methods fail with whatever their function argument fails
    // with (`error E`), stopping at the first error. With a function that cannot
    // fail, E is `{}` and `E!T` is just `T`. An override declares E as well.
    fun <error E = {}> forEach(action: (T) -> E!Unit): E!Unit {
        for (i in 0 until size()) try action(get(i))
    }

    fun <R, error E = {}> map(transform: (T) -> E!R): E!ArrayList<R> {
        val out = ArrayList<R>()
        for (i in 0 until size()) out.add(try transform(get(i)))
        return out
    }

    fun <error E = {}> filter(predicate: (T) -> E!Boolean): E!ArrayList<T> {
        val out = ArrayList<T>()
        for (i in 0 until size()) {
            val item = get(i)
            if (try predicate(item)) out.add(item)
        }
        return out
    }

    fun <error E = {}> any(predicate: (T) -> E!Boolean): E!Boolean = (try indexOfFirst(predicate)) >= 0

    fun <error E = {}> all(predicate: (T) -> E!Boolean): E!Boolean {
        for (i in 0 until size()) {
            if (!(try predicate(get(i)))) return false
        }
        return true
    }

    fun <error E = {}> none(predicate: (T) -> E!Boolean): E!Boolean = !(try any(predicate))

    fun <R, error E = {}> fold(initial: R, combine: (R, T) -> E!R): E!R {
        var acc = initial
        for (i in 0 until size()) acc = try combine(acc, get(i))
        return acc
    }

    fun <error E = {}> indexOfFirst(predicate: (T) -> E!Boolean): E!Int {
        for (i in 0 until size()) {
            if (try predicate(get(i))) return i
        }
        return -1
    }
}

trait MutableList<T> : List<T> {
    fun add(element: T): Boolean
    operator fun set(index: Int, element: T): T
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
        if (index !in 0..<count) indexOutOfBounds(index, count)
        return data[index]
    }

    override fun set(index: Int, element: T): T {
        if (index !in 0..<count) indexOutOfBounds(index, count)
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

    override fun <error E = {}> forEach(action: (T) -> E!Unit): E!Unit {
        for (i in 0 until count) try action(data[i])
    }

    override fun <R, error E = {}> map(transform: (T) -> E!R): E!ArrayList<R> {
        val out = ArrayList<R>()
        for (i in 0 until count) out.add(try transform(data[i]))
        return out
    }

    override fun <error E = {}> filter(predicate: (T) -> E!Boolean): E!ArrayList<T> {
        val out = ArrayList<T>()
        for (i in 0 until count) {
            val item = data[i]
            if (try predicate(item)) out.add(item)
        }
        return out
    }

    override fun <error E = {}> any(predicate: (T) -> E!Boolean): E!Boolean {
        for (i in 0 until count) {
            if (try predicate(data[i])) return true
        }
        return false
    }

    override fun <error E = {}> all(predicate: (T) -> E!Boolean): E!Boolean {
        for (i in 0 until count) {
            if (!(try predicate(data[i]))) return false
        }
        return true
    }

    override fun <R, error E = {}> fold(initial: R, combine: (R, T) -> E!R): E!R {
        var acc = initial
        for (i in 0 until count) acc = try combine(acc, data[i])
        return acc
    }

    override fun <error E = {}> indexOfFirst(predicate: (T) -> E!Boolean): E!Int {
        for (i in 0 until count) {
            if (try predicate(data[i])) return i
        }
        return -1
    }
}

fun <T> arrayListOf(): ArrayList<T> = ArrayList<T>()
fun <T> mutableListOf(): MutableList<T> = ArrayList<T>()
