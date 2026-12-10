// Standard generic collections: List, MutableList, ArrayList, Map, MutableMap, HashMap.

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
        if (index < 0 || index >= count) return data[data.size]
        return data[index]
    }

    override fun set(index: Int, element: T): T {
        if (index < 0 || index >= count) return data[data.size]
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
        if (index < 0 || index > count) {
            val boom = data[data.size]
        }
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
        if (index < 0 || index >= count) return data[data.size]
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

interface Map<K, V> {
    fun size(): Int
    fun isEmpty(): Boolean
    fun containsKey(key: K): Boolean
    fun get(key: K): V?
    fun getOrDefault(key: K, defaultValue: V): V
    fun keys(): List<K>
    fun values(): List<V>
}

interface MutableMap<K, V> : Map<K, V> {
    fun put(key: K, value: V): V?
    fun set(key: K, value: V)
    fun remove(key: K): V?
    fun clear()
}

class HashMap<K, V> : MutableMap<K, V> {
    // Open addressing with linear probing.
    // states[i]: 0 = empty, 1 = occupied, 2 = tombstone
    private var states: ByteArray = ByteArray(16)
    private var keyArr: Array<K> = allocArray<K>(16)
    private var valArr: Array<V> = allocArray<V>(16)
    private var count: Int = 0
    private var used: Int = 0

    override fun size(): Int = count
    override fun isEmpty(): Boolean = count == 0

    private fun findSlot(key: K): Int {
        val mask = states.size - 1
        var idx = hashOf(key) and mask
        while (true) {
            val st = states[idx].toInt()
            if (st == 0) return -1
            if (st == 1 && keyArr[idx] == key) return idx
            idx = (idx + 1) and mask
        }
    }

    private fun rehash(newCap: Int) {
        val oldStates = states
        val oldKeys = keyArr
        val oldVals = valArr
        states = ByteArray(newCap)
        keyArr = allocArray<K>(newCap)
        valArr = allocArray<V>(newCap)
        count = 0
        used = 0
        for (i in 0 until oldStates.size) {
            if (oldStates[i].toInt() == 1) {
                put(oldKeys[i], oldVals[i])
            }
        }
    }

    override fun containsKey(key: K): Boolean = findSlot(key) >= 0

    override fun get(key: K): V? {
        val slot = findSlot(key)
        if (slot < 0) return null
        return valArr[slot]
    }

    override fun getOrDefault(key: K, defaultValue: V): V {
        val slot = findSlot(key)
        if (slot < 0) return defaultValue
        return valArr[slot]
    }

    override fun put(key: K, value: V): V? {
        if ((used + 1) * 4 >= states.size * 3) {
            val nextCap = if (count * 2 >= states.size) states.size * 2 else states.size
            rehash(nextCap)
        }
        val mask = states.size - 1
        var idx = hashOf(key) and mask
        var firstTombstone = -1
        while (true) {
            val st = states[idx].toInt()
            if (st == 0) {
                val target = if (firstTombstone >= 0) firstTombstone else idx
                if (firstTombstone < 0) used++
                states[target] = 1.toByte()
                keyArr[target] = key
                valArr[target] = value
                count++
                return null
            }
            if (st == 1 && keyArr[idx] == key) {
                val old = valArr[idx]
                valArr[idx] = value
                return old
            }
            if (st == 2 && firstTombstone < 0) {
                firstTombstone = idx
            }
            idx = (idx + 1) and mask
        }
    }

    override fun set(key: K, value: V) {
        put(key, value)
    }

    override fun remove(key: K): V? {
        val slot = findSlot(key)
        if (slot < 0) return null
        val old = valArr[slot]
        states[slot] = 2.toByte()
        keyArr[slot] = defaultValue<K>()
        valArr[slot] = defaultValue<V>()
        count--
        return old
    }

    override fun clear() {
        for (i in 0 until states.size) {
            if (states[i].toInt() == 1) {
                keyArr[i] = defaultValue<K>()
                valArr[i] = defaultValue<V>()
            }
            states[i] = 0.toByte()
        }
        count = 0
        used = 0
    }

    override fun keys(): List<K> {
        val out = ArrayList<K>()
        for (i in 0 until states.size) {
            if (states[i].toInt() == 1) out.add(keyArr[i])
        }
        return out
    }

    override fun values(): List<V> {
        val out = ArrayList<V>()
        for (i in 0 until states.size) {
            if (states[i].toInt() == 1) out.add(valArr[i])
        }
        return out
    }
}

class Pair<A, B>(val first: A, val second: B)

fun <T> arrayListOf(): ArrayList<T> = ArrayList<T>()
fun <T> mutableListOf(): MutableList<T> = ArrayList<T>()
fun <K, V> hashMapOf(): HashMap<K, V> = HashMap<K, V>()
fun <K, V> mutableMapOf(): MutableMap<K, V> = HashMap<K, V>()
