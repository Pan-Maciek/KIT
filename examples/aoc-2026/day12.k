// Advent of Code 2026, Day 12: Unfathomable Workshop (Part 1)
// Parses room recursive templates and mundane maps, computes each room type's
// four-port distance matrix through nine expansion levels, and prints the
// left-to-right distance through room T.
//   kit run examples/aoc-2026/day12.k < inputs/day12.txt

import kit.collection.*
import kit.core.*
import kit.io.*

val INF12 = 4000000000000000000L

class HeapNode12(val dist: Long, val node: Int)

class MinHeap12 {
    val items = ArrayList<HeapNode12>()

    fun size(): Int = items.size()

    fun push(node: HeapNode12) {
        items.add(node)
        var i = items.size() - 1
        while (i > 0) {
            val parent = (i - 1) / 2
            if (items[parent].dist <= items[i].dist) break
            val tmp = items[parent]
            items[parent] = items[i]
            items[i] = tmp
            i = parent
        }
    }

    fun pop(): HeapNode12 {
        val top = items[0]
        val last = items.pop()
        if (items.size() > 0) {
            items[0] = last
            var i = 0
            while (true) {
                val left = 2 * i + 1
                if (left >= items.size()) break
                var best = left
                val right = left + 1
                if (right < items.size() && items[right].dist < items[left].dist) best = right
                if (items[i].dist <= items[best].dist) break
                val tmp = items[i]
                items[i] = items[best]
                items[best] = tmp
                i = best
            }
        }
        return top
    }
}

fun baseMatrix(mun: List<String>, K: Int): Array<Long> {
    val out = Array<Long>(16)
    val mid = K / 2
    val pr = arrayOf(0, mid, K - 1, mid)
    val pc = arrayOf(mid, K - 1, mid, 0)
    val dr = arrayOf(-1, 0, 1, 0)
    val dc = arrayOf(0, 1, 0, -1)
    for (si in 0..<4) {
        val dist = Array<Int>(K * K)
        for (i in 0..<dist.size) dist[i] = -1
        val src = pr[si] * K + pc[si]
        dist[src] = 0
        val q = ArrayList<Int>()
        q.add(src)
        var head = 0
        while (head < q.size()) {
            val cur = q[head]
            head++
            val r = cur / K
            val c = cur % K
            for (d in 0..<4) {
                val nr = r + dr[d]
                val nc = c + dc[d]
                if (nr < 0 || nr >= K || nc < 0 || nc >= K) continue
                if (mun[nr].byteAt(nc).toInt() == '#'.code) continue
                val nidx = nr * K + nc
                if (dist[nidx] < 0) {
                    dist[nidx] = dist[cur] + 1
                    q.add(nidx)
                }
            }
        }
        for (j in 0..<4) {
            val d = dist[pr[j] * K + pc[j]]
            out[si * 4 + j] = if (d < 0) -1L else d.toLong()
        }
    }
    return out
}

fun expandedMatrix(
    templates: Array<Int>, room: Int, prev: Array<Long>, K: Int
): Array<Long> {
    val out = Array<Long>(16)
    val nodeCount = K * K * 4
    val mid = K / 2
    val parentNodes = Array<Int>(4)
    parentNodes[0] = (0 * K + mid) * 4 + 0
    parentNodes[1] = (mid * K + (K - 1)) * 4 + 1
    parentNodes[2] = ((K - 1) * K + mid) * 4 + 2
    parentNodes[3] = (mid * K + 0) * 4 + 3
    val templateBase = room * K * K

    for (si in 0..<4) {
        val dist = Array<Long>(nodeCount)
        for (i in 0..<nodeCount) dist[i] = INF12
        val source = parentNodes[si]
        dist[source] = 0L
        val heap = MinHeap12()
        heap.push(HeapNode12(0L, source))
        while (heap.size() > 0) {
            val item = heap.pop()
            val u = item.node
            if (item.dist != dist[u]) continue
            val port = u % 4
            val cell = u / 4
            val r = cell / K
            val c = cell % K
            val child = templates[templateBase + cell]
            val matBase = child * 16 + port * 4
            for (q in 0..<4) {
                if (q == port) continue
                val w = prev[matBase + q]
                if (w < 0L) continue
                val v = cell * 4 + q
                val candidate = item.dist + w
                if (candidate < dist[v]) {
                    dist[v] = candidate
                    heap.push(HeapNode12(candidate, v))
                }
            }
            var nextNode = -1
            if (port == 1 && c + 1 < K) nextNode = (cell + 1) * 4 + 3
            else if (port == 3 && c > 0) nextNode = (cell - 1) * 4 + 1
            else if (port == 2 && r + 1 < K) nextNode = (cell + K) * 4 + 0
            else if (port == 0 && r > 0) nextNode = (cell - K) * 4 + 2
            if (nextNode >= 0) {
                val candidate = item.dist + 1L
                if (candidate < dist[nextNode]) {
                    dist[nextNode] = candidate
                    heap.push(HeapNode12(candidate, nextNode))
                }
            }
        }
        for (j in 0..<4) {
            val d = dist[parentNodes[j]]
            out[si * 4 + j] = if (d == INF12) -1L else d
        }
    }
    return out
}

fun main() {
    val text = try! readStdinText()
    val allLines = text.lines()
    val blocks = ArrayList<ArrayList<String>>()
    var current = ArrayList<String>()
    for (line in allLines) {
        if (line.isEmpty()) {
            if (current.isNotEmpty()) {
                blocks.add(current)
                current = ArrayList<String>()
            }
        } else {
            current.add(line)
        }
    }
    if (current.isNotEmpty()) blocks.add(current)

    val roomCount = blocks.size() / 3
    val K = blocks[1].size()
    val idByChar = Array<Int>(128)
    for (i in 0..<128) idByChar[i] = -1
    for (rid in 0..<roomCount) {
        val header = blocks[rid * 3][0]
        val code = header.byteAt(6).toInt()
        idByChar[code] = rid
    }
    val templates = Array<Int>(roomCount * K * K)
    for (rid in 0..<roomCount) {
        val rec = blocks[rid * 3 + 1]
        for (r in 0..<K) {
            val line = rec[r]
            require(line.length == K, "bad template row")
            for (c in 0..<K) {
                val code = line.byteAt(c).toInt()
                require(code >= 0 && code < 128 && idByChar[code] >= 0, "unknown room")
                templates[rid * K * K + r * K + c] = idByChar[code]
            }
        }
    }

    var prev = Array<Long>(roomCount * 16)
    for (rid in 0..<roomCount) {
        val matrix = baseMatrix(blocks[rid * 3 + 2], K)
        for (i in 0..<16) prev[rid * 16 + i] = matrix[i]
    }
    for (level in 1..9) {
        val next = Array<Long>(roomCount * 16)
        for (rid in 0..<roomCount) {
            val matrix = expandedMatrix(templates, rid, prev, K)
            for (i in 0..<16) next[rid * 16 + i] = matrix[i]
        }
        prev = next
    }

    val t = idByChar['T'.code]
    val answer = prev[t * 16 + 3 * 4 + 1]
    println("Part 1: $answer")
}
