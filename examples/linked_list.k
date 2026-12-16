// A singly linked list: build n nodes, churn through garbage lists, reverse
// in place, then walk it.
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

// The accumulator type is independent of the node payload.
fun <T> fold(list: Node?, initial: T, combine: (T, Int) -> T): T {
    var result = initial
    var cur = list
    while (cur != null) {
        result = combine(result, cur.value)
        cur = cur.next
    }
    return result
}

fun main(n: Int): Long {
    var list = build(n)
    // 10 short-lived lists: the long list must survive the collections they cause.
    for (i in 1..10) build(n)
    list = reverse(list)
    println(list?.value ?: -1)
    println(fold(list, 0) { count, _ -> count + 1 })
    val total = fold(list, 0L) { acc, value -> acc + value.toLong() }
    println(total)
    return total
}
