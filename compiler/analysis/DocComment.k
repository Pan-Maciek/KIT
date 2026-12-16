// The parser includes annotations and modifiers in the start of a declaration.
// A blank line, ordinary comment or intervening code breaks the attachment.

import kit.collection.*
import kit.core.*

fun extractDocComment(source: SourceText, trivia: ArrayList<Trivia>?, declStartOffset: Int): String {
    if (trivia == null || declStartOffset !in 0..source.bytes.size) return ""
    var lo = 0
    var hi = trivia.size()
    while (lo < hi) {
        val mid = (lo + hi) / 2
        if (trivia[mid].span.start < declStartOffset) lo = mid + 1 else hi = mid
    }
    var i = lo
    var limit = declStartOffset
    while (i > 0) {
        val t = trivia[i - 1]
        val s = t.span
        if (t.kind != TriviaKind.DocComment || s.fileId != source.fileId || s.end() > limit ||
            !docGap(source, s.end(), limit)) break
        if (source.slice(s).startsWith("/**")) {
            if (i == lo) return cleanBlockDoc(source, s)
            break
        }
        // A trailing /// belongs to the preceding code, not to the next declaration.
        val line = source.lineCol(s.start).line
        if (!docGap(source, source.lineStartOffset(line), s.start)) break
        limit = s.start
        i--
    }
    val sb = StringBuilder()
    for (j in i until lo) {
        val s = trivia[j].span
        var start = s.start + 3
        if (start < s.end() && source.bytes[start].toInt() == 32) start++
        if (j > i) sb.append('\n')
        sb.append(source.textOf(start, s.end()))
    }
    return sb.toString()
}

private fun docGap(source: SourceText, start: Int, end: Int): Boolean {
    var newline = false
    for (i in start until end) {
        val b = source.bytes[i].toInt()
        if (b == 10) {
            if (newline) return false
            newline = true
        } else if (b != 32 && b != 9 && b != 13 && b != 12) return false
    }
    return true
}

private fun cleanBlockDoc(source: SourceText, span: Span): String {
    val end = span.end() - 2
    val sb = StringBuilder()
    var start = span.start + 3
    var breaks = 0
    while (start < end) {
        var next = start
        while (next < end && source.bytes[next].toInt() != 10) next++
        var last = next
        while (last > start && source.bytes[last - 1].toInt() <= 32) last--
        var first = start
        while (first < last && source.bytes[first].toInt() <= 32) first++
        if (start > span.start + 3 && first < last && source.bytes[first].toInt() == '*'.code) {
            first++
            if (first < last && source.bytes[first].toInt() == 32) first++
        }
        if (first < last) {
            for (i in 0 until breaks) sb.append('\n')
            sb.append(source.textOf(first, last))
            breaks = 1
        } else if (breaks > 0) breaks++
        start = next + 1
    }
    return sb.toString()
}
