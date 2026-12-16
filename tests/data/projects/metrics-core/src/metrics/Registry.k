package metrics
import kit.collection.*
import kit.core.*

class Counter(val name: String) {
    internal var value: Int = 0
    fun inc() { value += 1 }
    fun get(): Int = value
}

class Registry {
    internal val counters: ArrayList<Counter> = ArrayList<Counter>()

    fun counter(name: String): Counter {
        val c = Counter(name)
        counters.add(c)
        return c
    }

    fun size(): Int = counters.size()
    fun at(i: Int): Counter = counters[i]
}

internal fun describe(c: Counter): String = c.name + " " + stringOf(c.value)
fun line(c: Counter): String = describe(c)
