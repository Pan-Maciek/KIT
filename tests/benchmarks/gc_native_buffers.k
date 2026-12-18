// GC cost of live native buffers: every collection walks the heap's native
// allocation table, so young pauses should not grow with the buffer count.
//   KIT_LOG=gc kit run tests/benchmarks/gc_native_buffers.k 0        baseline
//   KIT_LOG=gc kit run tests/benchmarks/gc_native_buffers.k 200000   many live buffers
// `n` buffers stay live while short-lived objects force many young collections.
// Compare the "Pause Young" times between the two runs.

import kit.core.*
import kit.collection.*
import kit.native.*

class Node(val next: Node?, val value: Int)

fun churn(rounds: Int): Int {
    var total = 0
    for (i in 0..<rounds) {
        var head: Node? = null
        for (j in 0..<64) head = Node(head, j)
        total += head!!.value
    }
    return total
}

fun main(n: Int): Int {
    val buffers = ArrayList<NativeBuffer>()
    for (i in 0..<n) buffers.add(NativeBuffer.allocate(16L))
    val total = churn(400000)
    println(buffers.size())
    return total
}
