// Attaching comments and blank lines to what the formatter writes (docs/design/tooling.md §3.2). The formatter
// builds its document in source order and asks for the comments before each position it reaches, so every comment
// is given out exactly once. A comment no construct asks for comes out at the next position that does.

import kit.collection.*
import kit.core.*

class CommentCursor(private val source: SourceText, trivia: ArrayList<Trivia>) {
    private val comments: ArrayList<Trivia> = ArrayList<Trivia>()
    // The numbers (1-based) of the blank lines.
    private val blankLines: HashSet<Int> = HashSet<Int>()
    // For where brackets open and close.
    private val tokens: ArrayList<Token> = lexSource(source, Diagnostics())
    // The first comment not yet given out.
    private var next: Int = 0

    init {
        for (t in trivia) {
            if (t.kind == TriviaKind.BlankLine) blankLines.add(source.lineCol(t.span.start).line)
            else comments.add(t)
        }
    }

    // --- Queries ---

    fun hasBefore(offset: Int): Boolean = next < comments.size() && comments[next].span.start < offset

    // Whether there are comments among the elements of a list whose last one starts at `lastStart` and which the
    // closing bracket `close` ends.
    fun withinList(lastStart: Int, close: Int): Boolean =
        hasBefore(lastStart) || (next < comments.size() && lastBefore(lastStart, close))

    // Whether the next comment is directly in the list with an element at `element`, with only comments between
    // it and the list's `close`.
    private fun lastBefore(element: Int, close: Int): Boolean =
        nextCodeByte(comments[next].span.end()) == close && directlyInList(element, comments[next].span.start)

    // The first token at or after `offset`.
    private fun tokenAt(offset: Int): Int {
        var low = 0
        var high = tokens.size()
        while (low < high) {
            val mid = (low + high) / 2
            if (tokens[mid].loc.start < offset) low = mid + 1
            else high = mid
        }
        return low
    }

    // Whether `to` is still inside the list with an element at `element`, and not inside brackets within it.
    private fun directlyInList(element: Int, to: Int): Boolean {
        val first = tokenAt(element)
        var i = first
        // From the list's bracket, past any parentheses around the element that the parser dropped.
        while (i > 0 && (tokens[i - 1].kind == Tk.LParen || tokens[i - 1].kind == Tk.LBracket)) i--
        val around = first - i
        val floor = if (around > 0) 0 else -1
        var depth = 0
        while (i < tokens.size() && tokens[i].loc.start < to) {
            val kind = tokens[i].kind
            if (kind == Tk.LParen || kind == Tk.LBracket || kind == Tk.LBrace || kind == Tk.TemplateExprStart) {
                depth++
            } else if (kind == Tk.RParen || kind == Tk.RBracket || kind == Tk.RBrace || kind == Tk.TemplateExprEnd) {
                depth--
                if (depth <= floor) return false
            }
            i++
        }
        return depth <= around
    }

    // A blank line right above the line of `offset`.
    fun blankBefore(offset: Int): Boolean = blankLines.contains(source.lineCol(offset).line - 1)

    // The first byte at or after `offset` that is neither whitespace nor part of a comment, or 0 at the end.
    fun nextCodeByte(offset: Int): Int {
        val at = codeOffset(offset)
        return if (at < source.bytes.size) source.bytes[at].toInt() else 0
    }

    private fun codeOffset(offset: Int): Int {
        var at = offset
        var i = next
        while (at < source.bytes.size) {
            while (i < comments.size() && comments[i].span.end() <= at) i++
            if (i < comments.size() && comments[i].span.start <= at) {
                at = comments[i].span.end()
                continue
            }
            val b = source.bytes[at].toInt()
            if (b != ' '.code && b != '\t'.code && b != '\r'.code && b != '\n'.code && b != 12) return at
            at++
        }
        return at
    }

    // Whether only whitespace and comments come before comment `index` on its line.
    private fun startsLine(index: Int): Boolean {
        var at = comments[index].span.start
        var i = index - 1
        while (true) {
            while (at > 0) {
                val b = source.bytes[at - 1].toInt()
                if (b != ' '.code && b != '\t'.code && b != '\r'.code && b != 12) break
                at--
            }
            if (at == 0 || source.bytes[at - 1].toInt() == '\n'.code) return true
            if (i < 0 || comments[i].span.end() != at) return false
            at = comments[i].span.start
            i--
        }
    }

    // Whether only whitespace and comments come after comment `index` on its line.
    private fun finishesLine(index: Int): Boolean {
        if (isLineComment(comments[index])) return true
        var at = comments[index].span.end()
        var i = index + 1
        while (at < source.bytes.size) {
            if (i < comments.size() && comments[i].span.start == at) {
                if (isLineComment(comments[i])) return true
                at = comments[i].span.end()
                i++
                continue
            }
            val b = source.bytes[at].toInt()
            if (b == '\n'.code) return true
            if (b != ' '.code && b != '\t'.code && b != '\r'.code && b != 12) return false
            at++
        }
        return true
    }

    // --- The text of a comment ---

    private fun isLineComment(t: Trivia): Boolean = source.bytes[t.span.start + 1].toInt() == '/'.code

    // The comment as written, without trailing whitespace on any of its lines.
    private fun commentText(t: Trivia): String {
        val sb = StringBuilder()
        var from = t.span.start
        val end = t.span.end()
        while (true) {
            var stop = from
            while (stop < end && source.bytes[stop].toInt() != '\n'.code) stop++
            var last = stop
            while (last > from) {
                val b = source.bytes[last - 1].toInt()
                if (b != ' '.code && b != '\t'.code && b != '\r'.code) break
                last--
            }
            for (i in from until last) sb.appendByte(source.bytes[i])
            if (stop >= end) break
            sb.append("\n")
            from = stop + 1
        }
        return sb.toString()
    }

    private fun commentDoc(t: Trivia): Doc {
        val text = commentText(t)
        return if (text.indexOf('\n') >= 0) DocRaw(text) else DocText(text)
    }

    private fun suffixDoc(t: Trivia): Doc = DocLineSuffix(DocText("  " + commentText(t)), true)

    // A `//` comment from where the line may not end: it goes to wherever the line does.
    private fun movedDoc(t: Trivia): Doc = DocLineSuffix(DocText("  " + commentText(t)), false)

    // --- Giving comments out ---

    // Past every comment that starts before `offset`: they are part of text copied from the source.
    fun skipCommentsUntil(offset: Int) {
        while (hasBefore(offset)) next++
    }

    // Every comment before `offset`, to be written each on its own line.
    fun takeBefore(offset: Int): ArrayList<Doc> {
        val taken = ArrayList<Doc>()
        while (hasBefore(offset)) {
            taken.add(commentDoc(comments[next]))
            next++
        }
        return taken
    }

    // The comments before `offset` that a blank line separates from what is there: they stay where they are when
    // that moves (the head of a file above its first import).
    fun detachedBefore(offset: Int, out: DocList) {
        val line = source.lineCol(offset).line
        var until = next
        var i = next
        while (i < comments.size() && comments[i].span.start < offset) {
            val endLine = source.lineCol(comments[i].span.end()).line
            val nextLine = if (i + 1 < comments.size() && comments[i + 1].span.start < offset)
                source.lineCol(comments[i + 1].span.start).line else line
            for (l in endLine + 1 until nextLine) {
                if (blankLines.contains(l)) until = i + 1
            }
            i++
        }
        while (next < until) {
            val t = comments[next]
            next++
            if (!out.isEmpty()) breakTo(t.span.start, out, false)
            out.add(commentDoc(t))
        }
    }

    // The comments before `offset` inside a construct that continues on a new line there (before the `.` of a
    // call chain or an accessor): each either ends the current line or starts its own.
    fun ownLinesBefore(offset: Int, out: DocList) {
        trailing(offset, out)
        while (hasBefore(offset)) {
            out.hardLine()
            out.add(commentDoc(comments[next]))
            next++
        }
    }

    // The comments after an element of a list that stand before its `,` on the same line.
    fun beforeSeparator(out: DocList) {
        while (next < comments.size() && !startsLine(next) && nextCodeByte(comments[next].span.end()) == ','.code) {
            val t = comments[next]
            if (isLineComment(t)) {
                out.add(suffixDoc(t))
            } else {
                out.text(" ")
                out.add(commentDoc(t))
            }
            next++
        }
    }

    // Whether the next comment is inside the first `()` at or after `offset`.
    fun insideEmptyParens(offset: Int): Boolean {
        if (next >= comments.size()) return false
        var i = tokenAt(offset)
        while (i + 1 < tokens.size() && !(tokens[i].kind == Tk.LParen && tokens[i + 1].kind == Tk.RParen)) i++
        if (i + 1 >= tokens.size()) return false
        val at = comments[next].span.start
        return at > tokens[i].loc.start && at < tokens[i + 1].loc.start
    }

    // `open`, the comments alone between it and `close` (see `insideEmptyParens`), and `close`.
    fun bracketedComments(open: String, close: String, out: DocList) {
        val end = codeOffset(comments[next].span.end())
        var lines = false
        var i = next
        while (i < comments.size() && comments[i].span.start < end) {
            if (startsLine(i) || isLineComment(comments[i])) lines = true
            i++
        }
        out.text(open)
        val inner = DocList()
        for (j in next until i) {
            if (lines) inner.hardLine()
            else if (!inner.isEmpty()) inner.text(" ")
            inner.add(commentDoc(comments[j]))
        }
        next = i
        out.add(DocIndent(inner.toDoc()))
        if (lines) out.hardLine()
        out.text(close)
    }

    // The comments after the last element of a list that the closing bracket `close` follows. `element` is where
    // one of its elements starts.
    fun beforeClose(element: Int, close: Int, out: DocList) {
        while (next < comments.size() && lastBefore(element, close)) {
            val t = comments[next]
            if (startsLine(next)) {
                out.hardLine()
                out.add(commentDoc(t))
            } else if (isLineComment(t)) {
                out.add(suffixDoc(t))
            } else {
                out.text(" ")
                out.add(commentDoc(t))
            }
            next++
        }
    }

    // The comments before `offset` that end the current line: asked for where a line break may follow, ahead
    // of that break.
    fun lineEnd(offset: Int, out: DocList) {
        while (hasBefore(offset) && !startsLine(next) && finishesLine(next)) {
            out.add(suffixDoc(comments[next]))
            next++
        }
    }

    // The comments before `offset` that follow code on their line, to go at the end of the current line.
    fun trailing(offset: Int, out: DocList) {
        while (hasBefore(offset) && !startsLine(next)) {
            out.add(suffixDoc(comments[next]))
            next++
        }
    }

    // The comments after `endOffset` on the same line.
    fun trailingCommentOnSameLine(endOffset: Int, out: DocList) {
        val line = source.lineCol(endOffset).line
        while (next < comments.size() && comments[next].span.start >= endOffset &&
            source.lineCol(comments[next].span.start).line == line) {
            out.add(suffixDoc(comments[next]))
            next++
        }
    }

    // Starts an item of a list of lines (a declaration, member, statement or branch) that begins at `offset`: the
    // comments before it, each on its own line, then the line break to it. `out` is the list; `blank` asks for a
    // blank line first. One blank line is kept wherever the source has any.
    fun leadingCommentsBefore(offset: Int, out: DocList, blank: Boolean) {
        if (!out.isEmpty()) trailing(offset, out)
        var wantBlank = blank
        var inline = false
        while (hasBefore(offset)) {
            val t = comments[next]
            next++
            if (!out.isEmpty()) {
                if (inline) out.text(" ")
                else breakTo(t.span.start, out, wantBlank)
            }
            wantBlank = false
            out.add(commentDoc(t))
            // A block comment on the line of what follows stays there.
            val following = if (hasBefore(offset)) comments[next].span.start else offset
            inline = !isLineComment(t) && following < source.bytes.size &&
                source.lineCol(t.span.end()).line == source.lineCol(following).line
        }
        if (out.isEmpty()) return
        if (inline) out.text(" ")
        else breakTo(offset, out, wantBlank)
    }

    private fun breakTo(offset: Int, out: DocList, blank: Boolean) {
        out.hardLine()
        if (blank || (offset < source.bytes.size && blankBefore(offset))) out.hardLine()
    }

    // The comments left before the closing brace (or the end of the file) at `offset`.
    fun dangling(offset: Int, out: DocList) {
        if (!out.isEmpty()) trailing(offset, out)
        while (hasBefore(offset)) {
            val t = comments[next]
            next++
            if (!out.isEmpty()) breakTo(t.span.start, out, false)
            out.add(commentDoc(t))
        }
    }

    // The comments before an expression at `offset` that is in the middle of a construct where a line break is
    // allowed: after an operator, `(`, `,` or `=`.
    fun inlineBefore(offset: Int, out: DocList) {
        while (hasBefore(offset)) {
            val t = comments[next]
            val ownLine = startsLine(next)
            next++
            if (!isLineComment(t)) {
                out.add(commentDoc(t))
                out.text(" ")
            } else if (ownLine) {
                out.add(commentDoc(t))
                out.hardLine()
            } else {
                out.add(movedDoc(t))
            }
        }
    }

    // The same where a line break would change the parse (after `return`, `throw`, an infix name): a `//` comment
    // goes to the end of the line.
    fun safeBefore(offset: Int, out: DocList) {
        while (hasBefore(offset)) {
            val t = comments[next]
            next++
            if (isLineComment(t)) {
                out.add(movedDoc(t))
            } else {
                out.add(commentDoc(t))
                out.text(" ")
            }
        }
    }
}
