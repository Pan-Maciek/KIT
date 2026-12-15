// Maps: Map, MutableMap, HashMap.

trait Map<K, V> {
    fun size(): Int
    fun isEmpty(): Boolean
    fun containsKey(key: K): Boolean
    operator fun contains(key: K): Boolean = containsKey(key)
    operator fun get(key: K): V?
    fun getOrDefault(key: K, defaultValue: V): V
    fun keys(): List<K>
    fun values(): List<V>

    // Maps are equal if they map the same keys to equal values. A map class
    // overrides hashCode() to match.
    operator fun equals(other: Map<K, V>): Boolean {
        if (size() != other.size()) return false
        val mine = keys()
        for (i in 0 until mine.size()) {
            val key = mine[i]
            if (key !in other || this[key] != other[key]) return false
        }
        return true
    }

    override fun hashCode(): ULong
}

trait MutableMap<K, V> : Map<K, V> {
    fun put(key: K, value: V): V?
    operator fun set(key: K, value: V)
    fun remove(key: K): V?
    fun clear()
}

class HashMap<K, V> : MutableMap<K, V> {
    // Open addressing with linear probing.
    // states[i]: 0 = empty, 1 = occupied, 2 = tombstone
    private var states: Array<Byte> = Array<Byte>(16)
    private var keyArr: Array<K> = allocArray<K>(16)
    private var valArr: Array<V> = allocArray<V>(16)
    private var count: Int = 0
    private var used: Int = 0

    override fun size(): Int = count
    override fun isEmpty(): Boolean = count == 0

    private fun findSlot(key: K): Int {
        val mask = states.size - 1
        var idx = hashOf(key).toInt() and mask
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
        states = Array<Byte>(newCap)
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
        val slot = findSlot(key)
        if (slot >= 0) {
            val old = valArr[slot]
            valArr[slot] = value
            return old
        }
        if ((used + 1) * 4 >= states.size * 3) {
            rehash(if (count * 2 >= states.size) states.size * 2 else states.size)
        }
        val mask = states.size - 1
        var idx = hashOf(key).toInt() and mask
        while (states[idx].toInt() == 1) idx = (idx + 1) and mask
        if (states[idx].toInt() == 0) used++
        states[idx] = 1.toByte()
        keyArr[idx] = key
        valArr[idx] = value
        count++
        return null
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

    override fun hashCode(): ULong {
        var h = 0uL
        for (i in 0 until states.size) {
            if (states[i].toInt() == 1) h += hashOf(keyArr[i]) xor hashOf(valArr[i])
        }
        return h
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

fun <K, V> hashMapOf(): HashMap<K, V> = HashMap<K, V>()
fun <K, V> mutableMapOf(): MutableMap<K, V> = HashMap<K, V>()
