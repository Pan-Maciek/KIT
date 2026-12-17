// Split a restaurant bill. Amounts are cents; leftover pennies go first in order.
//   kit run examples/readme.k 1000 Ada Ben Cy

import kit.core.*
import kit.io.*

struct Money(val cents: Int) {
    fun format(): String {
        val frac = cents % 100
        val pad = if (frac < 10) "0" else ""
        return "${cents / 100}.$pad$frac"
    }
}

error object NoGuests

fun split(total: Money, names: Array<String>): NoGuests!Array<Money> {
    if (names.size == 0) return NoGuests
    val base = total.cents / names.size
    val rem = total.cents % names.size
    return Array<Money>(names.size) { i ->
        Money(base + if (i < rem) 1 else 0)
    }
}

fun main(args: Array<String>) {
    val cents = if (args.size > 0) try? parseInt(args[0]) else null
    if (cents == null || cents < 0 || args.size < 2) {
        eprintln("usage: readme CENTS NAME...")
        exitProcess(1)
        return
    }

    val names = Array<String>(args.size - 1) { args[it + 1] }
    val shares = try? split(Money(cents), names)
    if (shares == null) {
        eprintln("need at least one name")
        exitProcess(1)
        return
    }

    for (i in names.indices) println("${names[i]}: ${shares[i].format()}")
}
