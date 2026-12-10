// Lists: List, MutableList, ArrayList.

interface List<T> {
    fun size(): Int
    fun isEmpty(): Boolean
    fun get(index: Int): T
    fun contains(element: T): Boolean
    fun indexOf(element: T): Int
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

    fun addAll(other: List<T>) {
        for (i in 0 until other.size()) add(other.get(i))
    }

    fun toArray(): Array<T> {
        val out = allocArray<T>(count)
        for (i in 0 until count) out[i] = data[i]
        return out
    }
}

fun <T> arrayListOf(): ArrayList<T> = ArrayList<T>()
fun <T> mutableListOf(): MutableList<T> = ArrayList<T>()
