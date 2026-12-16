// A Wadler-Lindig document and its printer (docs/design/tooling.md §3.2). Neither measuring nor printing
// recurses, so the depth of a document is bounded by memory only.

import kit.collection.*
import kit.core.*

val kFmtIndent: String = "    "
val kFmtIndentWidth: Int = 4
val kFmtLineWidth: Int = 100

sealed trait Doc {
    // Holds a hard break, so the groups around it are printed broken.
    val forced: Boolean
}

class DocEmpty : Doc {
    val forced: Boolean = false
}

// Text without line breaks.
class DocText(val text: String) : Doc {
    val forced: Boolean = false
    val width: Int = fmtTextWidth(text, 0, text.length)
}

// Text written as it is, line breaks included, with no indentation added: multi-line raw strings and comments.
class DocRaw(val text: String) : Doc {
    val forced: Boolean = false
}

// A space when the group is flat, else a line break.
class DocLine : Doc {
    val forced: Boolean = false
}

// Nothing when the group is flat, else a line break.
class DocSoftLine : Doc {
    val forced: Boolean = false
}

// Always a line break.
class DocHardLine : Doc {
    val forced: Boolean = true
}

class DocConcat(val docs: ArrayList<Doc>) : Doc {
    val forced: Boolean = anyForced(docs)
}

// One more level of indentation for the line breaks inside.
class DocIndent(val doc: Doc) : Doc {
    val forced: Boolean = doc.forced
}

// Printed flat if it fits in the rest of the line, else its line breaks are taken.
class DocGroup(val doc: Doc) : Doc {
    val forced: Boolean = doc.forced
}

// What follows a `=`, which it brings the space after: on the same line if it fits there; else on the next one,
// indented, if it fits there; else broken where it starts.
class DocHanging(val doc: Doc) : Doc {
    val forced: Boolean = doc.forced
}

// Written just before the next line break (or at the end): a comment at the end of a line.
// `breaks`: the line must end here, so a `//` comment breaks the groups around it. Without it the comment moves
// past whatever else comes to stand on the line.
class DocLineSuffix(val doc: Doc, breaks: Boolean) : Doc {
    val text: String = docFlatText(doc)
    val forced: Boolean = breaks && isLineCommentText(text)
}

class DocIfBreak(val broken: Doc, val flat: Doc) : Doc {
    val forced: Boolean = flat.forced
}

private fun anyForced(docs: ArrayList<Doc>): Boolean {
    for (d in docs) if (d.forced) return true
    return false
}

// The columns of the bytes [from, to) of `s`: one for each code point.
private fun fmtTextWidth(s: String, from: Int, to: Int): Int {
    var n = 0
    for (i in from until to) if ((s.byteAt(i).toInt() and 0xC0) != 0x80) n++
    return n
}

private fun isLineCommentText(s: String): Boolean {
    var i = 0
    while (i < s.length && s.byteAt(i).toInt() == ' '.code) i++
    return i + 1 < s.length && s.byteAt(i).toInt() == '/'.code && s.byteAt(i + 1).toInt() == '/'.code
}

// The text of `doc` printed flat.
fun docFlatText(doc: Doc): String {
    val sb = StringBuilder()
    val todo = ArrayList<Doc>()
    todo.add(doc)
    while (!todo.isEmpty()) {
        val d = todo.pop()
        when (d) {
            is DocText -> sb.append(d.text)
            is DocRaw -> sb.append(d.text)
            is DocLine -> sb.append(" ")
            is DocConcat -> for (i in d.docs.size() - 1 downTo 0) todo.add(d.docs[i])
            is DocIndent -> todo.add(d.doc)
            is DocGroup -> todo.add(d.doc)
            is DocHanging -> {
                sb.append(" ")
                todo.add(d.doc)
            }
            is DocLineSuffix -> sb.append(d.text)
            is DocIfBreak -> todo.add(d.flat)
            is DocEmpty, is DocSoftLine, is DocHardLine -> {}
        }
    }
    return sb.toString()
}

// --- Building documents ---

fun dText(s: String): Doc = DocText(s)
fun dEmpty(): Doc = DocEmpty()
fun dLine(): Doc = DocLine()
fun dSoftLine(): Doc = DocSoftLine()
fun dHardLine(): Doc = DocHardLine()
fun dIndent(d: Doc): Doc = DocIndent(d)
fun dGroup(d: Doc): Doc = DocGroup(d)
fun dHanging(d: Doc): Doc = DocHanging(d)

// A concatenation being built.
class DocList {
    val docs: ArrayList<Doc> = ArrayList<Doc>()

    fun add(d: Doc) {
        docs.add(d)
    }

    fun text(s: String) {
        docs.add(DocText(s))
    }

    fun line() {
        docs.add(DocLine())
    }

    fun softLine() {
        docs.add(DocSoftLine())
    }

    fun hardLine() {
        docs.add(DocHardLine())
    }

    fun isEmpty(): Boolean = docs.isEmpty()

    fun toDoc(): Doc = if (docs.size() == 1) docs[0] else DocConcat(docs)
}

fun dConcat2(a: Doc, b: Doc): Doc {
    val list = DocList()
    list.add(a)
    list.add(b)
    return list.toDoc()
}

fun dConcat3(a: Doc, b: Doc, c: Doc): Doc {
    val list = DocList()
    list.add(a)
    list.add(b)
    list.add(c)
    return list.toDoc()
}

// --- Printing ---

private class DocCmd(val indent: Int, val flat: Boolean, val doc: Doc)

private class DocPrinter(private val maxWidth: Int) {
    private val todo: ArrayList<DocCmd> = ArrayList<DocCmd>()
    private val out: StringBuilder = StringBuilder()
    // The line being written; it holds line breaks only from raw text.
    private var line: StringBuilder = StringBuilder()
    private var column: Int = 0
    private var lineIndent: Int = 0
    private val suffixes: ArrayList<String> = ArrayList<String>()

    fun run(doc: Doc): String {
        todo.add(DocCmd(0, false, doc))
        while (!todo.isEmpty()) step(todo.pop())
        flushSuffixes(0)
        if (line.length > 0) out.append(trimmed(line.toString()))
        return withFinalNewline(out.toString())
    }

    private fun step(cmd: DocCmd) {
        val d = cmd.doc
        when (d) {
            is DocText -> {
                line.append(d.text)
                column += d.width
            }
            is DocRaw -> raw(d.text)
            is DocConcat -> for (i in d.docs.size() - 1 downTo 0) todo.add(DocCmd(cmd.indent, cmd.flat, d.docs[i]))
            is DocIndent -> todo.add(DocCmd(cmd.indent + kFmtIndentWidth, cmd.flat, d.doc))
            is DocGroup -> {
                val flat = !d.forced && (cmd.flat || fits(d.doc, cmd.indent, column, true))
                todo.add(DocCmd(cmd.indent, flat, d.doc))
            }
            is DocLine ->
                if (cmd.flat) {
                    line.append(" ")
                    column++
                } else {
                    newline(cmd.indent)
                }
            is DocSoftLine -> if (!cmd.flat) newline(cmd.indent)
            is DocHardLine -> newline(cmd.indent)
            is DocHanging -> hanging(cmd, d)
            is DocLineSuffix -> suffixes.add(d.text)
            is DocIfBreak -> todo.add(DocCmd(cmd.indent, cmd.flat, if (cmd.flat) d.flat else d.broken))
            is DocEmpty -> {}
        }
    }

    private fun hanging(cmd: DocCmd, d: DocHanging) {
        val next = cmd.indent + kFmtIndentWidth
        if (!d.forced && (cmd.flat || fits(d.doc, cmd.indent, column + 1, true))) {
            line.append(" ")
            column++
            todo.add(DocCmd(cmd.indent, true, d.doc))
        } else if (!d.forced && fits(d.doc, next, next, true)) {
            newline(next)
            todo.add(DocCmd(next, true, d.doc))
        } else if (fits(d.doc, cmd.indent, column + 1, false)) {
            line.append(" ")
            column++
            todo.add(DocCmd(cmd.indent, false, d.doc))
        } else {
            newline(next)
            todo.add(DocCmd(next, false, d.doc))
        }
    }

    private fun raw(text: String) {
        line.append(text)
        var last = -1
        for (i in 0 until text.length) if (text.byteAt(i).toInt() == 10) last = i
        if (last < 0) column += fmtTextWidth(text, 0, text.length)
        else column = fmtTextWidth(text, last + 1, text.length)
    }

    private fun flushSuffixes(nextIndent: Int) {
        for (i in 0 until suffixes.size()) {
            // A second comment after a `//` one would become part of it: it goes on a line of its own, indented
            // like the deeper of the lines around it.
            if (i > 0 && isLineCommentText(suffixes[i - 1])) {
                breakLine(if (nextIndent > lineIndent) nextIndent else lineIndent)
                line.append(trimmedStart(suffixes[i]))
            } else {
                line.append(suffixes[i])
            }
        }
        suffixes.clear()
    }

    private fun newline(indent: Int) {
        flushSuffixes(indent)
        breakLine(indent)
    }

    private fun breakLine(indent: Int) {
        out.append(trimmed(line.toString()))
        out.append("\n")
        line = StringBuilder()
        for (i in 0 until indent) line.append(" ")
        column = indent
        lineIndent = indent
    }

    // Whether `content`, started in column `from`, and what follows it up to the next line break fit in the
    // line. `flat`: whether the breaks of `content` count as spaces rather than as the end of the line.
    private fun fits(content: Doc, indent: Int, from: Int, flat: Boolean): Boolean {
        var width = maxWidth - from
        val local = ArrayList<DocCmd>()
        local.add(DocCmd(indent, flat, content))
        var rest = todo.size() - 1
        while (width >= 0) {
            if (local.isEmpty()) {
                if (rest < 0) return true
                local.add(todo[rest])
                rest--
            }
            val cmd = local.pop()
            val d = cmd.doc
            when (d) {
                is DocText -> width -= d.width
                is DocRaw -> {
                    var end = 0
                    while (end < d.text.length && d.text.byteAt(end).toInt() != 10) end++
                    width -= fmtTextWidth(d.text, 0, end)
                    if (end < d.text.length) return width >= 0
                }
                is DocConcat -> for (i in d.docs.size() - 1 downTo 0) local.add(DocCmd(cmd.indent, cmd.flat, d.docs[i]))
                is DocIndent -> local.add(DocCmd(cmd.indent, cmd.flat, d.doc))
                is DocGroup -> local.add(DocCmd(cmd.indent, cmd.flat && !d.forced, d.doc))
                is DocHanging -> {
                    if (!cmd.flat) return true
                    width--
                    local.add(DocCmd(cmd.indent, true, d.doc))
                }
                is DocLine -> {
                    if (!cmd.flat) return true
                    width--
                }
                is DocSoftLine -> if (!cmd.flat) return true
                is DocHardLine -> return true
                is DocIfBreak -> local.add(DocCmd(cmd.indent, cmd.flat, if (cmd.flat) d.flat else d.broken))
                is DocLineSuffix -> {}
                is DocEmpty -> {}
            }
        }
        return false
    }
}

// `s` without trailing spaces and tabs.
private fun trimmed(s: String): String {
    var end = s.length
    while (end > 0 && (s.byteAt(end - 1).toInt() == ' '.code || s.byteAt(end - 1).toInt() == '\t'.code)) end--
    return if (end == s.length) s else s.substring(0, end)
}

private fun trimmedStart(s: String): String {
    var start = 0
    while (start < s.length && s.byteAt(start).toInt() == ' '.code) start++
    return s.substring(start)
}

// `s` ending in exactly one '\n', or "".
private fun withFinalNewline(s: String): String {
    var end = s.length
    while (end > 0 && (s.byteAt(end - 1).toInt() == 10 || s.byteAt(end - 1).toInt() == ' '.code)) end--
    return if (end == 0) "" else s.substring(0, end) + "\n"
}

fun renderDoc(doc: Doc, maxWidth: Int): String = DocPrinter(maxWidth).run(doc)
