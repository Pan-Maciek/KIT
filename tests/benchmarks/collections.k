import kit.collection.*

fun sum(values: ArrayList<Int>, rounds: Int): Int {
    var total = 0
    var i = 0
    while (i < rounds) {
        total += values[i and 255]
        i++
    }
    return total
}

fun main(rounds: Int): Int {
    val values = ArrayList<Int>()
    for (i in 0 until 256) values.add(i)
    return sum(values, rounds)
}
