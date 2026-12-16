// Source files and positions in them. A position is a byte offset; lines and columns are worked out from the
// file's line table only when someone asks (docs/design/tooling.md §2.1).

// `len` bytes of the file `fileId` from the byte offset `start`.

import kit.core.*
import kit.io.*

struct Span(val fileId: Int, val start: Int, val len: Int) {
    fun end(): Int = start + len

    fun isValid(): Boolean = fileId >= 0 && start >= 0

    // The smallest span covering both; an invalid `other`, or one in another file, is ignored.
    fun merge(other: Span): Span {
        if (!isValid()) return other
        if (!other.isValid() || other.fileId != fileId) return Span(fileId, start, len)
        val s = if (other.start < start) other.start else start
        val e = if (other.end() > end()) other.end() else end()
        return Span(fileId, s, e - s)
    }
}

fun noSpan(): Span = Span(-1, 0, 0)

// As in diagnostics: both 1-based, the column counted in bytes.
struct LineCol(val line: Int, val col: Int)

// As in the Language Server Protocol: both 0-based, `character` counted in UTF-16 code units.
struct LspPos(val line: Int, val character: Int)

// The contents of one file and where its lines start. The bytes need not be valid UTF-8.
class SourceText(
    val fileId: Int,
    val path: String,
    val bytes: ImmutableArray<UByte>,
    val lineStarts: Array<Int>
) {
    fun lineCount(): Int = lineStarts.size

    fun lineCol(offset: Int): LineCol {
        val off = clampOffset(offset)
        val i = lineIndex(off)
        return LineCol(i + 1, off - lineStarts[i] + 1)
    }

    fun lineStartOffset(line1Based: Int): Int = lineStarts[clampLine(line1Based - 1)]

    // An offset inside a code point gives the position of that code point.
    fun toLspPos(offset: Int): LspPos {
        val off = clampOffset(offset)
        val li = lineIndex(off)
        var i = lineStarts[li]
        var utf16 = 0
        while (i < off) {
            val n = scalarLength(i)
            if (i + n > off) break
            utf16 += if (n == 4) 2 else 1
            i += n
        }
        return LspPos(li, utf16)
    }

    // The offset of a position, stopping at the end of its line and before a code point it falls inside.
    fun fromLspPos(line: Int, character: Int): Int {
        val li = clampLine(line)
        val end = lineEnd(li)
        var i = lineStarts[li]
        var utf16 = 0
        while (i < end && utf16 < character) {
            val n = scalarLength(i)
            val units = if (n == 4) 2 else 1
            if (utf16 + units > character) break
            utf16 += units
            i += n
        }
        return i
    }

    fun slice(start: Int, len: Int): TextSlice = TextSlice(this, start, len)

    fun slice(span: Span): TextSlice = TextSlice(this, span.start, span.len)

    // The bytes [start, end) as a String; invalid UTF-8 becomes '?'.
    fun textOf(start: Int, end: Int): String {
        var i = clampOffset(start)
        val stop = clampOffset(end)
        if (stop <= i) return ""
        val sb = StringBuilder()
        while (i < stop) {
            val b = bytes[i].toInt()
            if (b < 0x80) {
                sb.appendByte(b.toUByte())
                i++
            } else {
                var n = 1
                while (i + n < stop && n < 4 && ((bytes[i + n].toInt() and 0xC0) == 0x80)) n++
                if (isValidUtf8(bytes, i, i + n)) {
                    for (k in 0 until n) sb.appendByte(bytes[i + k])
                } else {
                    sb.append('?')
                }
                i += n
            }
        }
        return sb.toString()
    }

    fun textOf(span: Span): String = textOf(span.start, span.end())

    // A line without its line break, or "" past the end.
    fun lineText(line0Based: Int): String {
        if (line0Based !in 0..<lineStarts.size) return ""
        return textOf(lineStarts[line0Based], lineEnd(line0Based))
    }

    private fun clampOffset(offset: Int): Int =
        if (offset < 0) 0 else if (offset > bytes.size) bytes.size else offset

    private fun clampLine(line: Int): Int =
        if (line < 0) 0 else if (line >= lineStarts.size) lineStarts.size - 1 else line

    // The 0-based line holding `off`: the last one starting at or before it.
    private fun lineIndex(off: Int): Int {
        var lo = 0
        var hi = lineStarts.size - 1
        while (lo < hi) {
            val mid = lo + (hi - lo + 1) / 2
            if (lineStarts[mid] <= off) lo = mid
            else hi = mid - 1
        }
        return lo
    }

    // Where line `li` ends, before its "\n" or "\r\n".
    private fun lineEnd(li: Int): Int {
        var end = if (li + 1 < lineStarts.size) lineStarts[li + 1] - 1 else bytes.size
        if (end > lineStarts[li] && bytes[end - 1].toInt() == 13) end--
        return end
    }

    // The length of the UTF-8 sequence at `i`; a byte that does not start a valid one counts alone.
    private fun scalarLength(i: Int): Int {
        val b = bytes[i].toInt()
        val n = if (b in 0xC2..0xDF) 2 else if (b in 0xE0..0xEF) 3 else if (b in 0xF0..0xF4) 4 else 1
        if (n == 1 || i + n > bytes.size || !isValidUtf8(bytes, i, i + n)) return 1
        return n
    }
}

// Copies `bytes`, so later writes to the caller's array do not show.
fun makeSourceText(fileId: Int, path: String, bytes: ReadOnlyArray<UByte>): SourceText {
    val copy = copyOfRange(bytes, 0, bytes.size)
    var lines = 1
    for (i in 0 until copy.size) if (copy[i].toInt() == 10) lines++
    val lineStarts = Array<Int>(lines)
    var next = 1
    for (i in 0 until copy.size) {
        if (copy[i].toInt() == 10) {
            lineStarts[next] = i + 1
            next++
        }
    }
    return SourceText(fileId, path, copy, lineStarts)
}

// A view of `len` bytes of a file, to compare, hash and write out text without making a String.
struct TextSlice(val src: SourceText, val start: Int, val len: Int) {
    fun isEmpty(): Boolean = len <= 0

    fun byteAt(i: Int): UByte = src.bytes[start + i]

    fun equalsString(s: String): Boolean {
        if (len != s.length) return false
        for (i in 0 until len) if (src.bytes[start + i] != s.byteAt(i)) return false
        return true
    }

    // The same bytes, wherever they are (`==` also compares the file and position).
    fun equalsSlice(other: TextSlice): Boolean {
        if (len != other.len) return false
        for (i in 0 until len) if (src.bytes[start + i] != other.src.bytes[other.start + i]) return false
        return true
    }

    fun startsWith(prefix: String): Boolean {
        if (len < prefix.length) return false
        for (i in 0 until prefix.length) if (src.bytes[start + i] != prefix.byteAt(i)) return false
        return true
    }

    // FNV-1a, as `String.hashCode`.
    fun contentHash(): ULong {
        var h = 14695981039346656037uL
        for (i in 0 until len) h = (h xor src.bytes[start + i].toULong()) * 1099511628211uL
        return h
    }

    override fun toString(): String = src.textOf(start, start + len)

    // The bytes as they are, valid UTF-8 or not.
    fun appendTo(sb: StringBuilder) {
        for (i in 0 until len) sb.appendByte(src.bytes[start + i])
    }
}
