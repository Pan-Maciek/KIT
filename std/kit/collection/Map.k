package kit.collection

// Maps: Map, MutableMap, HashMap.

/// One key/value pair of a map, in the map's iteration order.
struct MapEntry<K, V>(val key: K, val value: V)

/// A read-only map from keys to values.
///
/// Iteration order is unspecified unless a concrete implementation says
/// otherwise. Keys use `==` and `hashCode()`.
trait Map<K, V> {
    /// The number of entries.
    fun size(): Int

    /// Whether the map has no entries.
    fun isEmpty(): Boolean = size() == 0

    /// Whether there is at least one element.
    fun isNotEmpty(): Boolean = !isEmpty()

    /// Whether `key` is present, even when its value is null.
    fun containsKey(key: K): Boolean

    /// Whether `key` is present. Same as `containsKey(key)`.
    operator fun contains(key: K): Boolean = containsKey(key)

    /// The value for `key`, or null when the key is absent.
    operator fun get(key: K): V?

    /// The value for `key`, or `defaultValue` when the key is absent.
    fun getOrDefault(key: K, defaultValue: V): V

    /// The keys in the map's iteration order.
    fun keys(): List<K>

    /// The values in the map's iteration order.
    fun values(): List<V>

    /// Every entry in the map's iteration order.
    fun entries(): List<MapEntry<K, V>>

    /// Whether some entry has a value equal to `value`.
    fun containsValue(value: V): Boolean {
        val es = entries()
        for (i in 0 until es.size()) {
            if (es[i].value == value) return true
        }
        return false
    }

    // The higher-order methods fail with whatever their function argument fails
    // with (`error E`), stopping at the first error.

    /// Calls `action` on each key and value.
    fun <error E = {}> forEach(action: (K, V) -> E!Unit): E!Unit {
        val es = entries()
        for (i in 0 until es.size()) {
            val e = es[i]
            try action(e.key, e.value)
        }
    }

    /// Whether `predicate` is true for at least one entry.
    fun <error E = {}> any(predicate: (K, V) -> E!Boolean): E!Boolean {
        val es = entries()
        for (i in 0 until es.size()) {
            val e = es[i]
            if (try predicate(e.key, e.value)) return true
        }
        return false
    }

    /// Whether `predicate` is true for every entry (true for an empty map).
    fun <error E = {}> all(predicate: (K, V) -> E!Boolean): E!Boolean {
        val es = entries()
        for (i in 0 until es.size()) {
            val e = es[i]
            if (!try predicate(e.key, e.value)) return false
        }
        return true
    }

    /// Whether `predicate` is false for every entry.
    fun <error E = {}> none(predicate: (K, V) -> E!Boolean): E!Boolean = !try any(predicate)

    /// Maps are equal if they map the same keys to equal values. A map class
    /// overrides `hashCode()` to match.
    operator fun equals(other: Map<K, V>): Boolean {
        if (size() != other.size()) return false
        val mine = keys()
        for (i in 0 until mine.size()) {
            val key = mine[i]
            if (key !in other || this[key] != other[key]) return false
        }
        return true
    }

    /// The hash code matching `equals`: a map class overrides it.
    override fun hashCode(): ULong
}

/// A map that can be changed.
trait MutableMap<K, V> : Map<K, V> {
    /// Stores `value` under `key` and returns the previous value, or null.
    fun put(key: K, value: V): V?

    /// Stores `value` under `key`. Same as `put`, without the old value.
    operator fun set(key: K, value: V)

    /// The value for `key`, or the result of `defaultValue()` stored under
    /// `key` when it is absent or its value is null.
    fun <error E = {}> getOrPut(key: K, defaultValue: () -> E!V): E!V {
        val existing = get(key)
        if (existing != null) return existing
        val value = try defaultValue()
        put(key, value)
        return value
    }

    /// Removes `key` and returns its previous value, or null.
    fun remove(key: K): V?

    /// Removes all entries.
    fun clear()
}

/// A `MutableMap` using open addressing with linear probing.
///
/// Iteration order is unspecified (currently hash-slot order).
class HashMap<K, V> : MutableMap<K, V> {
    // Open addressing with linear probing.
    // states[i]: 0 = empty, 1 = occupied, 2 = tombstone
    private var states: Array<Byte> = Array<Byte>(16)
    private var keyArr: Array<K> = allocArray<K>(16)
    private var valArr: Array<V> = allocArray<V>(16)
    private var count: Int = 0
    private var used: Int = 0

    /// The number of entries.
    override fun size(): Int = count

    /// Whether the map has no entries.
    override fun isEmpty(): Boolean = count == 0

    private fun findSlot(key: K): Int {
        val mask = states.size - 1
        var idx = hashOf(key).toInt() and mask
        while (true) {
            val st = states[idx].toInt()
            if (st == 0) return -1
            if (st == 1 && keyArr[idx] == key) return idx
            idx = idx + 1 and mask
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

    /// Whether `key` is present, even when its value is null.
    override fun containsKey(key: K): Boolean = findSlot(key) >= 0

    /// The value for `key`, or null when the key is absent.
    override fun get(key: K): V? {
        val slot = findSlot(key)
        if (slot < 0) return null
        return valArr[slot]
    }

    /// The value for `key`, or `defaultValue` when the key is absent.
    override fun getOrDefault(key: K, defaultValue: V): V {
        val slot = findSlot(key)
        if (slot < 0) return defaultValue
        return valArr[slot]
    }

    /// Stores `value` under `key` and returns the previous value, or null.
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
        while (states[idx].toInt() == 1) idx = idx + 1 and mask
        if (states[idx].toInt() == 0) used++
        states[idx] = 1.toByte()
        keyArr[idx] = key
        valArr[idx] = value
        count++
        return null
    }

    /// Stores `value` under `key`. Same as `put`, without the old value.
    override fun set(key: K, value: V) {
        put(key, value)
    }

    /// Removes `key` and returns its previous value, or null.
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

    /// Removes all entries.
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

    /// The hash code matching `equals`, independent of key order.
    override fun hashCode(): ULong {
        var h = 0uL
        for (i in 0 until states.size) {
            if (states[i].toInt() == 1) h += hashOf(keyArr[i]) xor hashOf(valArr[i])
        }
        return h
    }

    /// The keys in hash-slot order.
    override fun keys(): List<K> {
        val out = ArrayList<K>.withCapacity(count)
        for (i in 0 until states.size) {
            if (states[i].toInt() == 1) out.add(keyArr[i])
        }
        return out
    }

    /// The values in hash-slot order.
    override fun values(): List<V> {
        val out = ArrayList<V>.withCapacity(count)
        for (i in 0 until states.size) {
            if (states[i].toInt() == 1) out.add(valArr[i])
        }
        return out
    }

    /// The entries in hash-slot order.
    override fun entries(): List<MapEntry<K, V>> {
        val out = ArrayList<MapEntry<K, V>>.withCapacity(count)
        for (i in 0 until states.size) {
            if (states[i].toInt() == 1) out.add(MapEntry(keyArr[i], valArr[i]))
        }
        return out
    }
}

/// An empty `HashMap`.
fun <K, V> hashMapOf(): HashMap<K, V> = HashMap<K, V>()
