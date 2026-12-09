// A singly linked list: build n nodes, churn through garbage lists, reverse
// in place, then walk it. The same program as linked_list.kir.
//   kit run examples/linked_list.k 100000
// prints the first value, the length and the sum; returns the sum.

class Node(val value: Int, var next: Node?)

// Builds n-1 -> n-2 -> ... -> 0 by prepending 0, 1, ..., n-1.
fun build(n: Int): Node? {
    var head: Node? = null
    for (i in 0 until n) head = Node(i, head)
    return head
}

fun reverse(list: Node?): Node? {
    var prev: Node? = null
    var cur = list
    while (cur != null) {
        val next = cur.next
        cur.next = prev
        prev = cur
        cur = next
    }
    return prev
}

fun length(list: Node?): Int {
    var n = 0
    var cur = list
    while (cur != null) {
        n++
        cur = cur.next
    }
    return n
}

fun sum(list: Node?): Long {
    var total = 0L
    var cur = list
    while (cur != null) {
        total += cur.value.toLong()
        cur = cur.next
    }
    return total
}

fun main(n: Int): Long {
    var list = build(n)
    // 10 short-lived lists: the long list must survive the collections they cause.
    for (i in 1..10) build(n)
    list = reverse(list)
    println(list?.value ?: -1)
    println(length(list))
    val total = sum(list)
    println(total)
    return total
}
