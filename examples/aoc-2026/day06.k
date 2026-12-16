// Advent of Code 2026, Day 6: Obscured Airfield
// Reads wire connections between lights, prints the ID of the light in the
// middle of the square grid (Part 1), and orients the grid to find the
// coordinates of light 2026 (Part 2).
//   kit run examples/aoc-2026/day06.k < inputs/day06.txt

import kit.collection.*
import kit.core.*
import kit.io.*

fun parseIds(line: String): List<Int> {
    val ids = ArrayList<Int>()
    var value = 0
    var inNumber = false
    for (i in 0..<line.length) {
        val c = line.byteAt(i).toInt()
        if (c in 48..57) {
            value = value * 10 + (c - 48)
            inNumber = true
        } else if (inNumber) {
            ids.add(value)
            value = 0
            inNumber = false
        }
    }
    if (inNumber) ids.add(value)
    return ids
}

fun bfs(adj: ArrayList<ArrayList<Int>>, start: Int, maxId: Int): Array<Int> {
    val dist = Array<Int>(maxId + 1)
    for (i in 0..maxId) dist[i] = -1
    val queue = ArrayList<Int>()
    dist[start] = 0
    queue.add(start)
    var head = 0
    while (head < queue.size()) {
        val u = queue[head]
        head++
        val neighbors = adj[u]
        for (i in 0..<neighbors.size()) {
            val v = neighbors[i]
            if (dist[v] < 0) {
                dist[v] = dist[u] + 1
                queue.add(v)
            }
        }
    }
    return dist
}

fun transformX(kind: Int, r: Int, c: Int): Int = when (kind) {
    0, 1 -> r
    2, 3 -> -r
    4, 5 -> c
    else -> -c
}

fun transformY(kind: Int, r: Int, c: Int): Int = when (kind) {
    0, 2 -> c
    1, 3 -> -c
    4, 6 -> r
    else -> -r
}

fun main() {
    val text = try! readStdinText()
    val lines = text.lines().filter { it.isNotEmpty() }
    val froms = ArrayList<Int>()
    val tos = ArrayList<Int>()
    var maxId = 0
    for (line in lines) {
        val ids = parseIds(line)
        require(ids.size() >= 2, "bad connection line")
        val a = ids[0]
        if (a > maxId) maxId = a
        for (k in 1..<ids.size()) {
            val b = ids[k]
            if (b > maxId) maxId = b
            froms.add(a)
            tos.add(b)
        }
    }

    val adj = ArrayList<ArrayList<Int>>()
    for (i in 0..maxId) adj.add(ArrayList<Int>())
    for (i in 0..<froms.size()) {
        val a = froms[i]
        val b = tos[i]
        adj[a].add(b)
        adj[b].add(a)
    }

    var nodeCount = 0
    val corners = ArrayList<Int>()
    for (id in 1..maxId) {
        val degree = adj[id].size()
        if (degree > 0) nodeCount++
        if (degree == 2) corners.add(id)
    }
    var side = 1
    while ((side + 1) * (side + 1) <= nodeCount) side++
    require(side * side == nodeCount, "not a square grid")

    val cornerA = corners[0]
    val distA = bfs(adj, cornerA, maxId)
    var cornerB = corners[1]
    for (i in 1..<corners.size()) {
        if (distA[corners[i]] == side - 1) {
            cornerB = corners[i]
            break
        }
    }
    val distB = bfs(adj, cornerB, maxId)

    var middle = 0
    for (id in 1..maxId) {
        if (distA[id] == side - 1 && distB[id] == side - 1) middle = id
    }
    println("Part 1: $middle")

    var has2026 = false
    for (id in 1..maxId) {
        if (id == 2026 && adj[id].size() > 0) has2026 = true
    }
    if (!has2026) return

    val row = Array<Int>(maxId + 1)
    val col = Array<Int>(maxId + 1)
    for (id in 1..maxId) {
        if (distA[id] >= 0) {
            row[id] = (distA[id] + distB[id] - (side - 1)) / 2
            col[id] = (distA[id] - distB[id] + (side - 1)) / 2
        }
    }

    // Target coordinates supplied by Part 2 for light IDs 1, 2, and 3.
    val targetX = arrayOf(0, 47, 29, 56)
    val targetY = arrayOf(0, 30, 59, 35)
    var chosen = -1
    var tx = 0
    var ty = 0
    for (kind in 0..<8) {
        val cx = targetX[1] - transformX(kind, row[1], col[1])
        val cy = targetY[1] - transformY(kind, row[1], col[1])
        var ok = true
        for (id in 2..3) {
            if (targetX[id] - transformX(kind, row[id], col[id]) != cx) ok = false
            if (targetY[id] - transformY(kind, row[id], col[id]) != cy) ok = false
        }
        if (ok) {
            chosen = kind
            tx = cx
            ty = cy
            break
        }
    }
    require(chosen >= 0, "cannot align lights 1, 2, and 3")

    val x = tx + transformX(chosen, row[2026], col[2026])
    val y = ty + transformY(chosen, row[2026], col[2026])
    println("Part 2: $x,$y")
}
