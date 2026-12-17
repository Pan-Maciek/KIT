// Unified diffs for `kit fmt --diff` and `--check --diff`: line based, with up to
// three lines of context around each change and nearby changes merged into one hunk.

import kit.collection.*
import kit.core.*

private val diffContext = 3

// The largest LCS table (in cells) built for the middle of a diff; larger
// middles are reported as one replacement.
private val diffMaxCells = 2000000L

private enum class DiffKind(val marker: Char) {
    Keep(' '), Delete('-'), Insert('+')
}

// A step of the edit script: keeps a line, deletes `a` (its index in the old lines),
// or inserts `b` (its index in the new lines).
private class DiffOp(val kind: DiffKind, val a: Int, val b: Int)

// The lines of `text`, each with its '\n' when it has one. Only the last line of a
// text without a final newline lacks it, so equal tokens are equal lines.
private fun diffLines(text: String): ArrayList<String> {
    val lines = ArrayList<String>()
    var start = 0
    for (i in 0 until text.length) {
        if (text.byteAt(i).toInt() == 10) {
            lines.add(text.substring(start, i + 1))
            start = i + 1
        }
    }
    if (start < text.length) lines.add(text.substring(start, text.length))
    return lines
}

// Fills `ops` with the LCS edit script for a[p until p+am] against b[p until p+bn].
private fun diffLcs(
    a: ArrayList<String>,
    b: ArrayList<String>,
    p: Int,
    am: Int,
    bn: Int,
    ops: ArrayList<DiffOp>
) {
    val w = bn + 1
    // lcs[i * w + j]: the length of the longest common subsequence of the lines from i and from j on.
    val lcs = Array<Int>((am + 1) * w)
    var i = am - 1
    while (i >= 0) {
        var j = bn - 1
        while (j >= 0) {
            if (a[p + i] == b[p + j]) {
                lcs[i * w + j] = lcs[(i + 1) * w + j + 1] + 1
            } else {
                val down = lcs[(i + 1) * w + j]
                val right = lcs[i * w + j + 1]
                lcs[i * w + j] = if (down >= right) down else right
            }
            j--
        }
        i--
    }
    // Walk from the start, keeping equal lines and otherwise taking the cheaper side.
    i = 0
    var at = 0
    while (i < am || at < bn) {
        if (i < am && at < bn && a[p + i] == b[p + at]) {
            ops.add(DiffOp(DiffKind.Keep, p + i, p + at))
            i++
            at++
        } else if (at >= bn || (i < am && lcs[(i + 1) * w + at] >= lcs[i * w + at + 1])) {
            ops.add(DiffOp(DiffKind.Delete, p + i, -1))
            i++
        } else {
            ops.add(DiffOp(DiffKind.Insert, -1, p + at))
            at++
        }
    }
}

// The edit script turning `a` into `b`: the common prefix and suffix are kept,
// and the middle is diffed exactly when its table is small enough.
private fun diffScript(a: ArrayList<String>, b: ArrayList<String>): ArrayList<DiffOp> {
    val m = a.size()
    val n = b.size()
    val ops = ArrayList<DiffOp>()
    var p = 0
    while (p < m && p < n && a[p] == b[p]) p++
    var s = 0
    while (s < m - p && s < n - p && a[m - 1 - s] == b[n - 1 - s]) s++
    for (i in 0 until p) ops.add(DiffOp(DiffKind.Keep, i, i))
    val am = m - p - s
    val bn = n - p - s
    if (am == 0 || bn == 0 || am.toLong() * bn.toLong() > diffMaxCells) {
        for (i in 0 until am) ops.add(DiffOp(DiffKind.Delete, p + i, -1))
        for (j in 0 until bn) ops.add(DiffOp(DiffKind.Insert, -1, p + j))
    } else {
        diffLcs(a, b, p, am, bn, ops)
    }
    for (k in 0 until s) ops.add(DiffOp(DiffKind.Keep, m - s + k, n - s + k))
    return ops
}

// One line of a hunk: its marker, then the line itself (and the note if it has no final newline).
private fun appendDiffLine(sb: StringBuilder, marker: Char, line: String) {
    sb.append(marker)
    sb.append(line)
    if (!line.endsWith("\n")) sb.append("\n\\ No newline at end of file\n")
}

// The unified diff from `original` to `formatted` (as `path` in both headers), or
// "" if they are equal.
fun unifiedDiff(path: String, original: String, formatted: String): String {
    if (original == formatted) return ""
    val a = diffLines(original)
    val b = diffLines(formatted)
    val ops = diffScript(a, b)
    val total = ops.size()

    // Hunks as [start, end) ranges of ops: a change with its context, where two
    // changes whose gap is at most 2 * diffContext equal lines share a hunk.
    val starts = ArrayList<Int>()
    val ends = ArrayList<Int>()
    var first = -1
    var last = -1
    for (k in 0 until total) {
        if (ops[k].kind == DiffKind.Keep) continue
        if (first < 0) {
            first = k
        } else if (k - last > 2 * diffContext + 1) {
            starts.add(if (first - diffContext < 0) 0 else first - diffContext)
            ends.add(if (last + diffContext + 1 > total) total else last + diffContext + 1)
            first = k
        }
        last = k
    }
    if (first >= 0) {
        starts.add(if (first - diffContext < 0) 0 else first - diffContext)
        ends.add(if (last + diffContext + 1 > total) total else last + diffContext + 1)
    }

    val sb = StringBuilder()
    sb.append("--- a/$path\n+++ b/$path\n")
    // The old and new line numbers (0-based count) before op `q`.
    var q = 0
    var oldBefore = 0
    var newBefore = 0
    for (h in 0 until starts.size()) {
        val s = starts[h]
        val e = ends[h]
        while (q < s) {
            val kind = ops[q].kind
            if (kind != DiffKind.Insert) oldBefore++
            if (kind != DiffKind.Delete) newBefore++
            q++
        }
        var oldCount = 0
        var newCount = 0
        for (r in s until e) {
            val kind = ops[r].kind
            if (kind != DiffKind.Insert) oldCount++
            if (kind != DiffKind.Delete) newCount++
        }
        // As in GNU diff, an empty range is named by the line before it.
        val oldStart = if (oldCount == 0) oldBefore else oldBefore + 1
        val newStart = if (newCount == 0) newBefore else newBefore + 1
        sb.append("@@ -")
        sb.append(stringOf(oldStart))
        sb.append(",")
        sb.append(stringOf(oldCount))
        sb.append(" +")
        sb.append(stringOf(newStart))
        sb.append(",")
        sb.append(stringOf(newCount))
        sb.append(" @@\n")
        for (r in s until e) {
            val op = ops[r]
            appendDiffLine(sb, op.kind.marker, if (op.kind == DiffKind.Insert) b[op.b] else a[op.a])
        }
        oldBefore += oldCount
        newBefore += newCount
        q = e
    }
    return sb.toString()
}
