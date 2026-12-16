// Advent of Code 2026, Day 9: Peaceful Parlor
// Reads a damaged circuit-board grid. Part 1 propagates trace constraints to
// find deducible tiles; Part 2 finds the unique single closed loop covering
// every damaged trace and prints its full print time.
//   kit run examples/aoc-2026/day09.k < inputs/day09.txt

import kit.collection.*
import kit.core.*
import kit.io.*

fun tileMask(c: Int): Int = when (c) {
    '#'.code -> 64
    '.'.code -> 63
    '|'.code -> 1
    '-'.code -> 2
    'F'.code -> 4
    '7'.code -> 8
    'L'.code -> 16
    'J'.code -> 32
    else -> throw IllegalArgumentException("unexpected character in input")
}

fun tracePort(
    startId: Int, startDir: Int, ambIndex: Grid<Int>, domains: Grid<Int>,
    ambR: ArrayList<Int>, ambC: ArrayList<Int>, dr: Array<Int>, dc: Array<Int>,
    sideMask: Array<Int>, width: Int, height: Int
): Int {
    var cr = ambR[startId] + dr[startDir]
    var cc = ambC[startId] + dc[startDir]
    var enter = (startDir + 2) % 4
    while (true) {
        val mask = domains[cr, cc]
        var exitDir = -1
        for (d in 0..<4) {
            if (d != enter && (mask and sideMask[d]) != 0) {
                exitDir = d
                break
            }
        }
        if (exitDir < 0) throw IllegalArgumentException("broken fixed trace")
        val nr = cr + dr[exitDir]
        val nc = cc + dc[exitDir]
        if (nr < 0 || nr >= height || nc < 0 || nc >= width) {
            throw IllegalArgumentException("fixed trace left the board")
        }
        val target = ambIndex[nr, nc]
        if (target >= 0) return target * 4 + (exitDir + 2) % 4
        cr = nr
        cc = nc
        enter = (exitDir + 2) % 4
    }
}

class LoopSearch(
    val n: Int, val neighbor: Array<Int>, val edgeU: ArrayList<Int>,
    val edgeV: ArrayList<Int>, val edgeDU: ArrayList<Int>, val edgeDV: ArrayList<Int>,
    val mandatoryU: ArrayList<Int>, val mandatoryV: ArrayList<Int>,
    val sideMask: Array<Int>, val discMask: Array<Int>
) {
    val bits = arrayOf(1, 2, 4, 8, 16, 32)
    var solution: Array<Int>? = null

    fun propagate(dom: Array<Int>, queue: ArrayList<Int>): Boolean {
        var head = 0
        while (head < queue.size()) {
            val u = queue[head]
            head++
            val support = dom[u]
            for (d in 0..<4) {
                val v = neighbor[u * 4 + d]
                if (v < 0) continue
                var opposite = d + 2
                if (opposite >= 4) opposite -= 4
                val old = dom[v]
                var filtered = 0
                if ((support and sideMask[d]) != 0) {
                    filtered = filtered or (old and sideMask[opposite])
                }
                if ((support and discMask[d]) != 0) {
                    filtered = filtered or (old and discMask[opposite])
                }
                if (filtered != old) {
                    if (filtered == 0) return false
                    dom[v] = filtered
                    queue.add(v)
                }
            }
        }
        return true
    }

    fun root(parent: Array<Int>, start: Int): Int {
        var x = start
        while (parent[x] != x) {
            parent[x] = parent[parent[x]]
            x = parent[x]
        }
        return x
    }

    fun checkCycle(dom: Array<Int>): Int {
        val parent = Array<Int>(n)
        val size = Array<Int>(n)
        for (i in 0..<n) {
            parent[i] = i
            size[i] = 1
        }
        for (i in 0..<mandatoryU.size()) {
            val a = root(parent, mandatoryU[i])
            val b = root(parent, mandatoryV[i])
            if (a != b) {
                if (size[a] < size[b]) {
                    parent[a] = b
                    size[b] += size[a]
                } else {
                    parent[b] = a
                    size[a] += size[b]
                }
            }
        }
        for (i in 0..<edgeU.size()) {
            val u = edgeU[i]
            val v = edgeV[i]
            val du = edgeDU[i]
            val dv = edgeDV[i]
            if ((dom[u] and discMask[du]) == 0 && (dom[v] and discMask[dv]) == 0) {
                val a = root(parent, u)
                val b = root(parent, v)
                if (a == b) {
                    if (size[a] == n) return 1
                    return -1
                }
                if (size[a] < size[b]) {
                    parent[a] = b
                    size[b] += size[a]
                } else {
                    parent[b] = a
                    size[a] += size[b]
                }
            }
        }
        return 0
    }

    fun popcount(mask: Int): Int {
        var x = mask
        var count = 0
        while (x != 0) {
            count++
            x = x and (x - 1)
        }
        return count
    }

    fun search(dom: Array<Int>): Boolean {
        var best = -1
        var bestCount = 99
        for (i in 0..<n) {
            val count = popcount(dom[i])
            if (count > 1 && count < bestCount) {
                best = i
                bestCount = count
                if (count == 2) break
            }
        }
        if (best < 0) {
            if (checkCycle(dom) == 1) {
                solution = dom
                return true
            }
            return false
        }
        val mask = dom[best]
        for (b in 0..<6) {
            val bit = bits[b]
            if ((mask and bit) == 0) continue
            val next = Array<Int>(n) { i -> dom[i] }
            next[best] = bit
            val queue = ArrayList<Int>()
            queue.add(best)
            if (!propagate(next, queue)) continue
            val cycle = checkCycle(next)
            if (cycle < 0) continue
            if (cycle == 1 || search(next)) {
                if (cycle == 1) solution = next
                return true
            }
        }
        return false
    }
}

fun main() {
    val text = try! readStdinText()
    val lines = text.lines().filter { it.isNotEmpty() }
    require(lines.isNotEmpty(), "empty board")
    val height = lines.size()
    val width = lines[0].length
    require(width > 0, "empty board")

    val domains = Grid<Int>(width, height, 63)
    val totalCells = width * height
    val queue = ArrayList<Int>.withCapacity(totalCells)
    val inQueue = Array<Boolean>(totalCells)
    val sideMask = arrayOf(49, 22, 13, 42)
    val disconnectMask = arrayOf(127 xor 49, 127 xor 22, 127 xor 13, 127 xor 42)

    for (r in 0..<height) {
        val line = lines[r]
        require(line.length == width, "inconsistent row width")
        for (c in 0..<width) {
            var mask = tileMask(line.byteAt(c).toInt())
            if (r == 0) mask = mask and disconnectMask[0]
            if (c == width - 1) mask = mask and disconnectMask[1]
            if (r == height - 1) mask = mask and disconnectMask[2]
            if (c == 0) mask = mask and disconnectMask[3]
            require(mask != 0, "contradictory board")
            domains[r, c] = mask
            val idx = r * width + c
            queue.add(idx)
            inQueue[idx] = true
        }
    }

    val dr = arrayOf(-1, 0, 1, 0)
    val dc = arrayOf(0, 1, 0, -1)
    var head = 0
    while (head < queue.size()) {
        val idx = queue[head]
        head++
        inQueue[idx] = false
        val r = idx / width
        val c = idx % width
        val support = domains[r, c]
        for (d in 0..<4) {
            val nr = r + dr[d]
            val nc = c + dc[d]
            if (nr < 0 || nr >= height || nc < 0 || nc >= width) continue
            var opposite = d + 2
            if (opposite >= 4) opposite -= 4
            val old = domains[nr, nc]
            var filtered = 0
            if ((support and sideMask[d]) != 0) {
                filtered = filtered or (old and sideMask[opposite])
            }
            if ((support and disconnectMask[d]) != 0) {
                filtered = filtered or (old and disconnectMask[opposite])
            }
            if (filtered != old) {
                require(filtered != 0, "contradictory board")
                domains[nr, nc] = filtered
                val nidx = nr * width + nc
                if (!inQueue[nidx]) {
                    inQueue[nidx] = true
                    queue.add(nidx)
                }
            }
        }
    }

    val baseTime = arrayOf(2L, 3L, 5L, 7L, 11L, 13L)
    var totalTime = 0L
    for (r in 0..<height) {
        for (c in 0..<width) {
            val mask = domains[r, c]
            for (shape in 0..<6) {
                if (mask == (1 shl shape)) {
                    totalTime += baseTime[shape] * (1L + r.toLong() + 1000L * c.toLong())
                }
            }
        }
    }
    println("Part 1: $totalTime")

    val ambIndex = Grid<Int>(width, height, -1)
    val ambR = ArrayList<Int>()
    val ambC = ArrayList<Int>()
    for (r in 0..<height) {
        for (c in 0..<width) {
            val mask = domains[r, c]
            if ((mask and (mask - 1)) != 0) {
                val id = ambR.size()
                ambIndex[r, c] = id
                ambR.add(r)
                ambC.add(c)
            }
        }
    }
    val n = ambR.size()
    if (n == 0) return

    val neighbor = Array<Int>(n * 4)
    for (i in 0..<n * 4) neighbor[i] = -1
    val portFlag = Array<Boolean>(n * 4)
    for (id in 0..<n) {
        val r = ambR[id]
        val c = ambC[id]
        for (d in 0..<4) {
            val nr = r + dr[d]
            val nc = c + dc[d]
            if (nr < 0 || nr >= height || nc < 0 || nc >= width) continue
            val vid = ambIndex[nr, nc]
            if (vid >= 0) {
                neighbor[id * 4 + d] = vid
            } else {
                val fixedMask = domains[nr, nc]
                var opposite = d + 2
                if (opposite >= 4) opposite -= 4
                if (fixedMask != 64 && (fixedMask and sideMask[opposite]) != 0) {
                    portFlag[id * 4 + d] = true
                }
            }
        }
    }

    val edgeU = ArrayList<Int>()
    val edgeV = ArrayList<Int>()
    val edgeDU = ArrayList<Int>()
    val edgeDV = ArrayList<Int>()
    for (id in 0..<n) {
        for (d in 0..<4) {
            val v = neighbor[id * 4 + d]
            if (v >= 0 && id < v) {
                edgeU.add(id)
                edgeV.add(v)
                edgeDU.add(d)
                var opposite = d + 2
                if (opposite >= 4) opposite -= 4
                edgeDV.add(opposite)
            }
        }
    }

    val visitedPort = Array<Boolean>(n * 4)
    val mandatoryU = ArrayList<Int>()
    val mandatoryV = ArrayList<Int>()
    for (id in 0..<n) {
        for (d in 0..<4) {
            val slot = id * 4 + d
            if (!portFlag[slot] || visitedPort[slot]) continue
            val code = tracePort(
                id, d, ambIndex, domains, ambR, ambC, dr, dc, sideMask, width, height
            )
            val targetId = code / 4
            val targetDir = code % 4
            visitedPort[slot] = true
            visitedPort[targetId * 4 + targetDir] = true
            mandatoryU.add(id)
            mandatoryV.add(targetId)
        }
    }

    val initial = Array<Int>(n) { i -> domains[ambR[i], ambC[i]] }
    val solver = LoopSearch(
        n, neighbor, edgeU, edgeV, edgeDU, edgeDV, mandatoryU, mandatoryV,
        sideMask, disconnectMask
    )
    require(solver.search(initial), "no single-loop repair found")
    val answer = solver.solution!!

    val timeByMask = Array<Long>(65)
    timeByMask[1] = 2L
    timeByMask[2] = 3L
    timeByMask[4] = 5L
    timeByMask[8] = 7L
    timeByMask[16] = 11L
    timeByMask[32] = 13L
    var fullTime = 0L
    for (r in 0..<height) {
        for (c in 0..<width) {
            val mask = if (ambIndex[r, c] >= 0) answer[ambIndex[r, c]] else domains[r, c]
            fullTime += timeByMask[mask] * (1L + r.toLong() + 1000L * c.toLong())
        }
    }
    println("Part 2: $fullTime")
}
