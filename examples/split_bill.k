// kit run examples/split_bill.k 1000 Ada Ben Cy
// Amounts are in cents. Split the remainder in input order without rounding.

import kit.core.*
import kit.io.*

type Share = (name: String, cents: Int)

fun split(total: Int, people: Array<String>, emit: (Share) -> Unit) {
    val size = people.size
    val base = total / size
    val remainder = total % size
    for (i in people.indices) {
        val extra = if (i < remainder) 1 else 0
        emit((name = people[i], cents = base + extra))
    }
}

fun main(args: Array<String>) {
    val total = if (args.size > 0) try? parseInt(args[0]) else null
    if (total == null || total < 0 || args.size < 2) {
        eprintln("usage: split_bill CENTS NAME...")
        exitProcess(1)
        return
    }
    val people = Array<String>(args.size - 1) { args[it + 1] }
    split(total, people) { share ->
        val (name, cents) = share
        val fraction = cents % 100
        val pad = if (fraction < 10) "0" else ""
        println("$name: ${cents / 100}.$pad$fraction")
    }
}
