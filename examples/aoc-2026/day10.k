// Advent of Code 2026, Day 10: Icy Expanse (Part 1)
// Reads robot/shelter regions separated by blank lines and prints the product
// of the minimum total movement instructions for each region.
//   kit run examples/aoc-2026/day10.k < inputs/day10.txt

import kit.collection.*
import kit.core.*
import kit.io.*

fun popcount(mask: Int): Int {
    var x = mask
    var count = 0
    while (x != 0) {
        count++
        x = x and (x - 1)
    }
    return count
}

fun solveRegion(lines: List<String>): Int {
    val height = lines.size()
    val width = lines[0].length
    val robots = ArrayList<Int>()
    val shelters = ArrayList<Int>()
    for (r in 0..<height) {
        val line = lines[r]
        for (c in 0..<width) {
            val ch = line.byteAt(c).toInt()
            if (ch == '@'.code) robots.add(r * width + c)
            else if (ch == 'S'.code) shelters.add(r * width + c)
        }
    }
    val n = robots.size()
    require(n == shelters.size(), "robot/shelter count mismatch")
    val inf = 1000000000
    val cost = Array<Int>(n * n)
    val dr = arrayOf(-1, 0, 1, 0)
    val dc = arrayOf(0, 1, 0, -1)

    for (i in 0..<n) {
        val dist = Array<Int>(width * height)
        for (k in 0..<dist.size) dist[k] = -1
        val queue = ArrayList<Int>()
        dist[robots[i]] = 0
        queue.add(robots[i])
        var head = 0
        while (head < queue.size()) {
            val cur = queue[head]
            head++
            val r = cur / width
            val c = cur % width
            for (d in 0..<4) {
                val nr = r + dr[d]
                val nc = c + dc[d]
                if (nr < 0 || nr >= height || nc < 0 || nc >= width) continue
                val idx = nr * width + nc
                if (dist[idx] >= 0) continue
                if (lines[nr].byteAt(nc).toInt() == '#'.code) continue
                dist[idx] = dist[cur] + 1
                queue.add(idx)
            }
        }
        for (j in 0..<n) {
            val d = dist[shelters[j]]
            cost[i * n + j] = if (d < 0) inf else d
        }
    }

    val states = 1 shl n
    val dp = Array<Int>(states)
    for (i in 0..<states) dp[i] = inf
    dp[0] = 0
    for (mask in 0..<states) {
        val base = dp[mask]
        if (base >= inf) continue
        val robot = popcount(mask)
        if (robot >= n) continue
        for (j in 0..<n) {
            val bit = 1 shl j
            if ((mask and bit) != 0) continue
            val c = cost[robot * n + j]
            if (c >= inf) continue
            val next = mask or bit
            val value = base + c
            if (value < dp[next]) dp[next] = value
        }
    }
    return dp[states - 1]
}

class Component(
    val size: Int, val start: Int, val goal: Int, val trans: Array<Int>, val dist: Array<Int>
) {
    var shift: Int = 0
    var mask: Long = 0L
}

class HeapNode(val state: Long, val g: Int, val f: Int)

class MinHeap {
    val items = ArrayList<HeapNode>()

    fun size(): Int = items.size()

    fun push(node: HeapNode) {
        items.add(node)
        var i = items.size() - 1
        while (i > 0) {
            val parent = (i - 1) / 2
            if (items[parent].f <= items[i].f) break
            val tmp = items[parent]
            items[parent] = items[i]
            items[i] = tmp
            i = parent
        }
    }

    fun pop(): HeapNode {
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
                if (right < items.size() && items[right].f < items[left].f) best = right
                if (items[i].f <= items[best].f) break
                val tmp = items[i]
                items[i] = items[best]
                items[best] = tmp
                i = best
            }
        }
        return top
    }
}

fun solveBroadcast(lines: List<String>): Int {
    val height = lines.size()
    val width = lines[0].length
    val total = height * width
    val visited = Array<Boolean>(total)
    val local = Array<Int>(total)
    val dr = arrayOf(-1, 0, 1, 0)
    val dc = arrayOf(0, 1, 0, -1)
    val components = ArrayList<Component>()

    for (sr in 0..<height) {
        for (sc in 0..<width) {
            if (lines[sr].byteAt(sc).toInt() == '#'.code) continue
            val startCell = sr * width + sc
            if (visited[startCell]) continue
            visited[startCell] = true
            local[startCell] = 0
            val cells = ArrayList<Int>()
            cells.add(startCell)
            var head = 0
            var robot = -1
            var shelter = -1
            while (head < cells.size()) {
                val cur = cells[head]
                val r = cur / width
                val c = cur % width
                val ch = lines[r].byteAt(c).toInt()
                if (ch == '@'.code) robot = head
                else if (ch == 'S'.code) shelter = head
                for (d in 0..<4) {
                    val nr = r + dr[d]
                    val nc = c + dc[d]
                    if (nr < 0 || nr >= height || nc < 0 || nc >= width) continue
                    val nidx = nr * width + nc
                    if (visited[nidx]) continue
                    if (lines[nr].byteAt(nc).toInt() == '#'.code) continue
                    visited[nidx] = true
                    local[nidx] = cells.size()
                    cells.add(nidx)
                }
                head++
            }
            val size = cells.size()
            val trans = Array<Int>(size * 4)
            for (i in 0..<size) {
                val cur = cells[i]
                val r = cur / width
                val c = cur % width
                for (a in 0..<4) {
                    val nr = r + dr[a]
                    val nc = c + dc[a]
                    var dest = i
                    if (nr >= 0 && nr < height && nc >= 0 && nc < width &&
                        lines[nr].byteAt(nc).toInt() != '#'.code
                    ) {
                        dest = local[nr * width + nc]
                    }
                    trans[a * size + i] = dest
                }
            }
            val dist = Array<Int>(size)
            for (i in 0..<size) dist[i] = -1
            dist[shelter] = 0
            val q = ArrayList<Int>()
            q.add(shelter)
            var qHead = 0
            while (qHead < q.size()) {
                val u = q[qHead]
                qHead++
                val cur = cells[u]
                val r = cur / width
                val c = cur % width
                for (d in 0..<4) {
                    val nr = r + dr[d]
                    val nc = c + dc[d]
                    if (nr < 0 || nr >= height || nc < 0 || nc >= width) continue
                    if (lines[nr].byteAt(nc).toInt() == '#'.code) continue
                    val v = local[nr * width + nc]
                    if (dist[v] < 0) {
                        dist[v] = dist[u] + 1
                        q.add(v)
                    }
                }
            }
            components.add(Component(size, robot, shelter, trans, dist))
        }
    }

    var totalBits = 0
    for (i in 0..<components.size()) {
        val comp = components[i]
        var bits = 1
        while ((1 shl bits) < comp.size) bits++
        comp.shift = totalBits
        comp.mask = (1L shl bits) - 1L
        totalBits += bits
    }
    require(totalBits <= 64, "product state too large")

    var startState = 0L
    var goalState = 0L
    var initialH = 0
    for (i in 0..<components.size()) {
        val comp = components[i]
        startState = startState or (comp.start.toLong() shl comp.shift)
        goalState = goalState or (comp.goal.toLong() shl comp.shift)
        val d = comp.dist[comp.start]
        if (d > initialH) initialH = d
    }

    val best = HashMap<Long, Int>()
    best[startState] = 0
    val heap = MinHeap()
    heap.push(HeapNode(startState, 0, initialH))
    while (heap.size() > 0) {
        val node = heap.pop()
        val previous = best.get(node.state)
        if (previous == null || previous != node.g) continue
        if (node.state == goalState) return node.g
        for (a in 0..<4) {
            var nextState = 0L
            var h = 0
            for (i in 0..<components.size()) {
                val comp = components[i]
                val pos = ((node.state shr comp.shift) and comp.mask).toInt()
                val nextPos = comp.trans[a * comp.size + pos]
                nextState = nextState or (nextPos.toLong() shl comp.shift)
                val d = comp.dist[nextPos]
                if (d > h) h = d
            }
            val nextG = node.g + 1
            val old = best.get(nextState)
            if (old == null || nextG < old) {
                best[nextState] = nextG
                heap.push(HeapNode(nextState, nextG, nextG + h))
            }
        }
    }
    throw IllegalStateException("no broadcast solution")
}

fun main() {
    val text = try! readStdinText()
    val allLines = text.lines()
    val regions = ArrayList<ArrayList<String>>()
    var current = ArrayList<String>()
    for (line in allLines) {
        if (line.isEmpty()) {
            if (current.isNotEmpty()) {
                regions.add(current)
                current = ArrayList<String>()
            }
        } else {
            current.add(line)
        }
    }
    if (current.isNotEmpty()) regions.add(current)

    var product = 1L
    var broadcastProduct = 1L
    for (i in 0..<regions.size()) {
        val value = solveRegion(regions[i])
        product *= value.toLong()
        broadcastProduct *= solveBroadcast(regions[i]).toLong()
    }
    println("Part 1: $product")
    println("Part 2: $broadcastProduct")
}
