// Advent of Code 2026, Day 10: Icy Expanse (Part 1)
// Reads robot/shelter regions separated by blank lines and prints the product
// of the minimum total movement instructions for each region.
//   kit run examples/aoc-2026/day10.k < inputs/day10.txt

import kit.collection.*
import kit.core.*
import kit.io.*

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
        val queue = ArrayDeque<Int>()
        dist[robots[i]] = 0
        queue.addLast(robots[i])
        while (queue.isNotEmpty()) {
            val cur = queue.removeFirst()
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
                queue.addLast(idx)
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
        val robot = mask.popcount()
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
            val queue = ArrayDeque<Int>()
            queue.addLast(startCell)
            var robot = -1
            var shelter = -1
            while (queue.isNotEmpty()) {
                val cur = queue.removeFirst()
                val id = local[cur]
                val r = cur / width
                val c = cur % width
                val ch = lines[r].byteAt(c).toInt()
                if (ch == '@'.code) robot = id
                else if (ch == 'S'.code) shelter = id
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
                    queue.addLast(nidx)
                }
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
            val q = ArrayDeque<Int>()
            q.addLast(shelter)
            while (q.isNotEmpty()) {
                val u = q.removeFirst()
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
                        q.addLast(v)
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
    val heap = PriorityQueue<HeapNode> { a, b -> a.f < b.f }
    heap.add(HeapNode(startState, 0, initialH))
    while (heap.isNotEmpty()) {
        val node = heap.remove()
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
                heap.add(HeapNode(nextState, nextG, nextG + h))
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
