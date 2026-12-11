// Insertion sort on an Array<Int> of pseudo-random numbers.
//   kit run examples/sort.k 1000
// prints the first and last few elements, whether the array is sorted, and
// a checksum; returns the checksum.

// A linear congruential generator (Numerical Recipes constants), kept in a
// one-element array so it can be advanced from a function.
fun next(state: Array<Long>): Int {
    state[0] = (state[0] * 1664525L + 1013904223L) and 0xFFFFFFFFL
    return (state[0] shr 8).toInt() % 10000
}

fun insertionSort(a: Array<Int>) {
    for (i in 1 until a.size) {
        val key = a[i]
        var j = i - 1
        while (j >= 0 && a[j] > key) {
            a[j + 1] = a[j]
            j--
        }
        a[j + 1] = key
    }
}

fun isSorted(a: Array<Int>): Boolean {
    for (i in 1..a.lastIndex) if (a[i - 1] > a[i]) return false
    return true
}

fun main(n: Int): Long {
    val state = arrayOf<Long>(42L)
    val a = Array<Int>(n)
    for (i in a.indices) a[i] = next(state)
    println(isSorted(a))
    insertionSort(a)
    for (i in 0 until 3) println(a[i])
    for (i in a.size - 3 until a.size) println(a[i])
    println(isSorted(a))
    var checksum = 0L
    for (x in a) checksum = checksum * 31 + x.toLong()
    println(checksum)
    return checksum
}
