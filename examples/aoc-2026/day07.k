// Advent of Code 2026, Day 7: Lava Flows
// Reads location instructions, prints the coordinates of SHOVEL (Part 1) and
// solves the linear location constraints to find X (Part 2).
//   kit run examples/aoc-2026/day07.k < inputs/day07.txt

import kit.collection.*
import kit.core.*
import kit.io.*

val MOD = 1000000007L

class Loc {
    var id: Int = 0
    var x: Long = 0L
    var y: Long = 0L
    var known: Boolean = false
}

class OffsetRule(val target: Loc, val source: Loc, val dx: Long, val dy: Long)

class MidRule(val target: Loc, val left: Loc, val right: Loc)

class AnchorRule(val loc: Loc, val x: Long, val y: Long)

class OffsetEdge(val to: Int, val dx: Long, val dy: Long)

fun words(line: String): List<String> {
    val out = ArrayList<String>()
    var start = -1
    for (i in 0..<line.length) {
        val c = line.byteAt(i).toInt()
        if (c == 32 || c == 9) {
            if (start >= 0) {
                out.add(line.substring(start, i))
                start = -1
            }
        } else if (start < 0) {
            start = i
        }
    }
    if (start >= 0) out.add(line.substring(start))
    return out
}

fun parseNumber(s: String): Long {
    var i = 0
    var neg = false
    if (s.byteAt(0).toInt() == '+'.code) {
        i = 1
    } else if (s.byteAt(0).toInt() == '-'.code) {
        neg = true
        i = 1
    }
    var value = 0L
    while (i < s.length) {
        value = value * 10L + (s.byteAt(i).toInt() - 48).toLong()
        i++
    }
    return if (neg) -value else value
}

fun parsePair(s: String): Array<Long> {
    val comma = s.indexOf(',')
    val pair = Array<Long>(2)
    pair[0] = parseNumber(s.substring(0, comma))
    pair[1] = parseNumber(s.substring(comma + 1))
    return pair
}

fun locate(map: HashMap<String, Loc>, all: ArrayList<Loc>, name: String): Loc {
    val existing = map.get(name)
    if (existing != null) return existing
    val loc = Loc()
    loc.id = all.size()
    all.add(loc)
    map[name] = loc
    return loc
}

fun normMod(value: Long): Long {
    val r = value % MOD
    return if (r < 0L) r + MOD else r
}

fun mulMod(a: Long, b: Long): Long = (a * b) % MOD

fun powMod(base: Long, exp: Long): Long {
    var b = base
    var e = exp
    var result = 1L
    while (e > 0L) {
        if (e % 2L == 1L) result = mulMod(result, b)
        b = mulMod(b, b)
        e /= 2L
    }
    return result
}

fun invMod(a: Long): Long = powMod(a, MOD - 2L)

fun solveColumn(
    matrix: ArrayList<Array<Long>>, pivotCols: ArrayList<Int>, varCount: Int, rhsCol: Int
): Array<Long> {
    val solution = Array<Long>(varCount)
    var r = pivotCols.size() - 1
    while (r >= 0) {
        val col = pivotCols[r]
        val row = matrix[r]
        var value = row[rhsCol]
        for (c in col + 1..<varCount) {
            if (row[c] != 0L && solution[c] != 0L) {
                value = normMod(value - mulMod(row[c], solution[c]))
            }
        }
        solution[col] = mulMod(value, invMod(row[col]))
        r--
    }
    return solution
}

fun toSigned(value: Long): Long = if (value > MOD / 2L) value - MOD else value

fun main() {
    val text = try! readStdinText()
    val lines = text.lines().filter { it.isNotEmpty() }
    val locations = HashMap<String, Loc>()
    val allLocs = ArrayList<Loc>()
    val anchors = ArrayList<AnchorRule>()
    val offsets = ArrayList<OffsetRule>()
    val middles = ArrayList<MidRule>()

    for (line in lines) {
        val w = words(line)
        val target = locate(locations, allLocs, w[0])
        if (w[2] == "at") {
            val pair = parsePair(w[3])
            target.x = pair[0]
            target.y = pair[1]
            target.known = true
            anchors.add(AnchorRule(target, pair[0], pair[1]))
        } else if (w[2] == "between") {
            middles.add(
                MidRule(
                    target, locate(locations, allLocs, w[3]), locate(locations, allLocs, w[5])
                )
            )
        } else {
            val pair = parsePair(w[2])
            offsets.add(
                OffsetRule(
                    target, locate(locations, allLocs, w[4]), pair[0], pair[1]
                )
            )
        }
    }

    var changed = true
    while (changed) {
        changed = false
        for (i in 0..<offsets.size()) {
            val rule = offsets[i]
            if (rule.source.known && !rule.target.known) {
                rule.target.x = rule.source.x + rule.dx
                rule.target.y = rule.source.y + rule.dy
                rule.target.known = true
                changed = true
            } else if (rule.target.known && !rule.source.known) {
                rule.source.x = rule.target.x - rule.dx
                rule.source.y = rule.target.y - rule.dy
                rule.source.known = true
                changed = true
            }
        }
        for (i in 0..<middles.size()) {
            val rule = middles[i]
            if (rule.left.known && rule.right.known && !rule.target.known) {
                rule.target.x = (rule.left.x + rule.right.x) / 2L
                rule.target.y = (rule.left.y + rule.right.y) / 2L
                rule.target.known = true
                changed = true
            } else if (rule.target.known && rule.left.known && !rule.right.known) {
                rule.right.x = 2L * rule.target.x - rule.left.x
                rule.right.y = 2L * rule.target.y - rule.left.y
                rule.right.known = true
                changed = true
            } else if (rule.target.known && rule.right.known && !rule.left.known) {
                rule.left.x = 2L * rule.target.x - rule.right.x
                rule.left.y = 2L * rule.target.y - rule.right.y
                rule.left.known = true
                changed = true
            }
        }
    }

    val shovel = locate(locations, allLocs, "SHOVEL")
    require(shovel.known, "SHOVEL location is unknown")
    println("Part 1: ${shovel.x},${shovel.y}")

    val xLoc = locations.get("X")
    if (xLoc == null) return

    val locCount = allLocs.size()
    val adj = ArrayList<ArrayList<OffsetEdge>>()
    for (i in 0..<locCount) adj.add(ArrayList<OffsetEdge>())
    for (i in 0..<offsets.size()) {
        val rule = offsets[i]
        adj[rule.source.id].add(OffsetEdge(rule.target.id, rule.dx, rule.dy))
        adj[rule.target.id].add(OffsetEdge(rule.source.id, -rule.dx, -rule.dy))
    }

    val component = Array<Int>(locCount)
    val relX = Array<Long>(locCount)
    val relY = Array<Long>(locCount)
    for (i in 0..<locCount) component[i] = -1
    var componentCount = 0
    for (start in 0..<locCount) {
        if (component[start] >= 0) continue
        val id = componentCount
        componentCount++
        component[start] = id
        relX[start] = 0L
        relY[start] = 0L
        val queue = ArrayList<Int>()
        queue.add(start)
        var head = 0
        while (head < queue.size()) {
            val u = queue[head]
            head++
            val edges = adj[u]
            for (j in 0..<edges.size()) {
                val edge = edges[j]
                if (component[edge.to] < 0) {
                    component[edge.to] = id
                    relX[edge.to] = relX[u] + edge.dx
                    relY[edge.to] = relY[u] + edge.dy
                    queue.add(edge.to)
                }
            }
        }
    }

    val compAdj = ArrayList<ArrayList<Int>>()
    for (i in 0..<componentCount) compAdj.add(ArrayList<Int>())
    for (i in 0..<middles.size()) {
        val rule = middles[i]
        val a = component[rule.target.id]
        val b = component[rule.left.id]
        val c = component[rule.right.id]
        if (a != b) {
            compAdj[a].add(b)
            compAdj[b].add(a)
        }
        if (a != c) {
            compAdj[a].add(c)
            compAdj[c].add(a)
        }
        if (b != c) {
            compAdj[b].add(c)
            compAdj[c].add(b)
        }
    }

    val xComp = component[xLoc.id]
    val local = Array<Int>(componentCount)
    for (i in 0..<componentCount) local[i] = -1
    val compQueue = ArrayList<Int>()
    local[xComp] = 0
    compQueue.add(xComp)
    var varCount = 1
    var qHead = 0
    while (qHead < compQueue.size()) {
        val u = compQueue[qHead]
        qHead++
        val neighbors = compAdj[u]
        for (i in 0..<neighbors.size()) {
            val v = neighbors[i]
            if (local[v] < 0) {
                local[v] = varCount
                varCount++
                compQueue.add(v)
            }
        }
    }

    val matrix = ArrayList<Array<Long>>()
    for (i in 0..<anchors.size()) {
        val rule = anchors[i]
        if (local[component[rule.loc.id]] < 0) continue
        val row = Array<Long>(varCount + 2)
        row[local[component[rule.loc.id]]] = 1L
        row[varCount] = normMod(rule.x - relX[rule.loc.id])
        row[varCount + 1] = normMod(rule.y - relY[rule.loc.id])
        matrix.add(row)
    }
    for (i in 0..<middles.size()) {
        val rule = middles[i]
        val ct = local[component[rule.target.id]]
        if (ct < 0) continue
        val cl = local[component[rule.left.id]]
        val cr = local[component[rule.right.id]]
        val row = Array<Long>(varCount + 2)
        row[ct] = normMod(row[ct] + 2L)
        row[cl] = normMod(row[cl] - 1L)
        row[cr] = normMod(row[cr] - 1L)
        row[varCount] =
            normMod(relX[rule.left.id] + relX[rule.right.id] - 2L * relX[rule.target.id])
        row[varCount + 1] =
            normMod(relY[rule.left.id] + relY[rule.right.id] - 2L * relY[rule.target.id])
        matrix.add(row)
    }

    val rowCount = matrix.size()
    val colCount = varCount + 2
    val pivotCols = ArrayList<Int>()
    var pivotRow = 0
    for (col in 0..<varCount) {
        var selected = -1
        for (r in pivotRow..<rowCount) {
            if (matrix[r][col] != 0L) {
                selected = r
                break
            }
        }
        if (selected < 0) continue
        if (selected != pivotRow) {
            val tmp = matrix[pivotRow]
            matrix[pivotRow] = matrix[selected]
            matrix[selected] = tmp
        }
        val pivotRowData = matrix[pivotRow]
        val pivotInv = invMod(pivotRowData[col])
        for (r in pivotRow + 1..<rowCount) {
            val rowData = matrix[r]
            val factor = rowData[col]
            if (factor == 0L) continue
            val scale = mulMod(factor, pivotInv)
            for (c in col..<colCount) {
                rowData[c] = normMod(rowData[c] - mulMod(scale, pivotRowData[c]))
            }
        }
        pivotCols.add(col)
        pivotRow++
        if (pivotRow == rowCount) break
    }

    val solX = solveColumn(matrix, pivotCols, varCount, varCount)
    val solY = solveColumn(matrix, pivotCols, varCount, varCount + 1)
    val xBase = local[xComp]
    val answerX = toSigned(solX[xBase]) + relX[xLoc.id]
    val answerY = toSigned(solY[xBase]) + relY[xLoc.id]
    println("Part 2: $answerX,$answerY")
}
