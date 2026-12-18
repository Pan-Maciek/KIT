package kit.console

import kit.collection.*
import kit.core.*

// "Did you mean" support: edit distance over Unicode code points and a closest-candidate picker.

// The Unicode code points of `s`, decoded from its UTF-8 bytes. Stray continuation bytes count as one
// code point each, so the function is total (a String is valid UTF-8, this is only defensive).
private fun codePoints(s: String): Array<Int> {
    val n = s.length
    var count = 0
    var i = 0
    while (i < n) {
        if (s.byteAt(i).toInt() and 192 != 128) count += 1
        i += 1
    }
    val out = Array<Int>(count)
    var k = 0
    i = 0
    while (i < n) {
        val b = s.byteAt(i).toInt()
        if (b and 192 == 128) {
            i += 1
            continue
        }
        var cp = b
        var extra = 0
        if (b >= 240) {
            cp = b and 7
            extra = 3
        } else if (b >= 224) {
            cp = b and 15
            extra = 2
        } else if (b >= 192) {
            cp = b and 31
            extra = 1
        }
        i += 1
        while (extra > 0 && i < n) {
            cp = cp shl 6 or (s.byteAt(i).toInt() and 63)
            i += 1
            extra -= 1
        }
        out[k] = cp
        k += 1
    }
    return out
}

/// The edit distance between `a` and `b`: the minimum number of single-character insertions,
/// deletions, substitutions and adjacent transpositions turning one into the other (the
/// "optimal string alignment" form of Damerau-Levenshtein, so `"jsno"` is 1 from `"json"`).
///
/// Strings are compared by Unicode code point (decoded from UTF-8), not by byte, and
/// case-sensitively. `editDistance("", s)` is the code point count of `s`.
fun editDistance(a: String, b: String): Int {
    val x = codePoints(a)
    val y = codePoints(b)
    val n = x.size
    val m = y.size
    if (n == 0) return m
    if (m == 0) return n
    val w = m + 1
    val d = Array<Int>((n + 1) * w)
    for (j in 0..m) d[j] = j
    for (i in 1..n) {
        d[i * w] = i
        for (j in 1..m) {
            val cost = if (x[i - 1] == y[j - 1]) 0 else 1
            var best = d[(i - 1) * w + j] + 1
            val ins = d[i * w + j - 1] + 1
            if (ins < best) best = ins
            val sub = d[(i - 1) * w + j - 1] + cost
            if (sub < best) best = sub
            if (i > 1 && j > 1 && x[i - 1] == y[j - 2] && x[i - 2] == y[j - 1]) {
                val tr = d[(i - 2) * w + j - 2] + 1
                if (tr < best) best = tr
            }
            d[i * w + j] = best
        }
    }
    return d[n * w + m]
}

/// The candidate closest to `input`, or null when none is close enough.
///
/// A candidate qualifies when `editDistance(input, candidate) <= max(1, n / 3)`, where `n` is the
/// code point count of `input` (so 1 edit for inputs up to 5 characters, 2 for 6 to 8, ...). An empty
/// `input` never matches. The smallest distance wins; ties go to the earliest candidate. An exact
/// match (distance 0) is returned like any other candidate.
fun suggest(input: String, candidates: ArrayList<String>): String? {
    if (input.isEmpty()) return null
    val n = codePoints(input).size
    var limit = n / 3
    if (limit < 1) limit = 1
    var best: String? = null
    var bestDistance = limit + 1
    for (c in candidates) {
        val d = editDistance(input, c)
        if (d < bestDistance) {
            bestDistance = d
            best = c
        }
    }
    return best
}
