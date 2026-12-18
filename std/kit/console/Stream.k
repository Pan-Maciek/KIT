package kit.console

import kit.collection.*
import kit.core.*
import kit.io.*

// An output stream (stdout or stderr) that knows whether it is a terminal, how wide it is
// and whether to emit colour. Depends on Term.k, Style.k and ColorPolicy.k only.

/// Standard output or standard error. Create one with `Stream.forFd(1)` or
/// `Stream.forFd(2)`, or use the top-level `out` and `err`.
class Stream {
    private val fd: Int
    /// Whether this stream is a terminal.
    val isTty: Boolean
    /// The terminal width in columns; 80 when unknown (not a terminal).
    val width: Int
    private val noColor: String?
    private val cliColorForce: String?
    private val term: String?
    /// The `--color` setting. Assign it (e.g. from a `--color` flag) to change `usesColor()`.
    var mode: ColorMode

    /// A stream for `fd` (1 standard output, 2 standard error); any other value writes
    /// to standard output.
    constructor fun forFd(fd: Int): Stream = Stream {
        fd = fd,
        isTty = isTty(fd),
        width = terminalWidth(fd) ?: 80,
        noColor = getEnv("NO_COLOR"),
        cliColorForce = getEnv("CLICOLOR_FORCE"),
        term = getEnv("TERM"),
        mode = ColorMode.Auto
    }

    /// Whether `paint` emits escape sequences, decided from `mode`, the environment
    /// (`NO_COLOR`, `CLICOLOR_FORCE`, `TERM`) and `isTty`.
    fun usesColor(): Boolean = colorEnabled(mode, isTty, noColor, cliColorForce, term)

    /// `s` styled with `style`, or plain `s` when colour is off.
    fun paint(style: Style, s: String): String = if (usesColor()) style.render(s) else s

    fun red(s: String): String = paint(styleRed, s)
    fun green(s: String): String = paint(styleGreen, s)
    fun yellow(s: String): String = paint(styleYellow, s)
    fun blue(s: String): String = paint(styleBlue, s)
    fun magenta(s: String): String = paint(styleMagenta, s)
    fun cyan(s: String): String = paint(styleCyan, s)
    fun gray(s: String): String = paint(styleGray, s)
    fun bold(s: String): String = paint(styleBold, s)
    fun dim(s: String): String = paint(styleDim, s)
    fun underline(s: String): String = paint(styleUnderline, s)

    /// Writes `s` without a newline.
    fun print(s: String) {
        if (fd == 2) eprint(s) else writeStdout(s)
    }

    /// Writes `s` and a newline.
    fun println(s: String) {
        if (fd == 2) eprintln(s) else writeStdoutLine(s)
    }

    /// Word-wraps `text` to `width` columns, prefixing every line with `indent` spaces.
    /// Words are separated by whitespace; existing line breaks start new paragraphs and
    /// empty lines are kept. ANSI escape sequences do not count towards line length. A
    /// word longer than a line is put on a line of its own.
    fun wrap(text: String, indent: Int): String = wrapText(text, width, indent)
}

// Aliases so `Stream` methods named like the style vals do not shadow them.
private val styleRed: Style = red
private val styleGreen: Style = green
private val styleYellow: Style = yellow
private val styleBlue: Style = blue
private val styleMagenta: Style = magenta
private val styleCyan: Style = cyan
private val styleGray: Style = gray
private val styleBold: Style = bold
private val styleDim: Style = dim
private val styleUnderline: Style = underline

private fun writeStdout(s: String) {
    print(s)
}

private fun writeStdoutLine(s: String) {
    println(s)
}

private fun spaces(n: Int): String {
    val sb = StringBuilder.new()
    var i = 0
    while (i < n) {
        sb.append(" ")
        i += 1
    }
    return sb.toString()
}

/// The number of bytes of `s` outside ANSI CSI escape sequences (`ESC [ ... letter`).
private fun visibleLength(s: String): Int {
    var n = 0
    var i = 0
    val len = s.length
    while (i < len) {
        if (s.byteAt(i).toInt() == 27 && i + 1 < len && s.byteAt(i + 1).toInt() == 91) {
            i += 2
            while (i < len && (s.byteAt(i).toInt() < 64 || s.byteAt(i).toInt() > 126)) i += 1
            i += 1
        } else {
            n += 1
            i += 1
        }
    }
    return n
}

/// Word-wraps `text` to `width` columns with `indent` leading spaces on every line.
fun wrapText(text: String, width: Int, indent: Int): String {
    val pad = spaces(indent)
    val limit = if (width - indent < 1) 1 else width - indent
    val sb = StringBuilder.new()
    val lines = text.lines()
    var first = true
    for (li in 0..lines.size() - 1) {
        if (!first) sb.append("\n")
        first = false
        val words = lines[li].splitWhitespace()
        if (words.size() == 0) continue
        var lineLen = 0
        var started = false
        sb.append(pad)
        for (wi in 0..words.size() - 1) {
            val w = words[wi]
            val wl = visibleLength(w)
            if (started && lineLen + 1 + wl > limit) {
                sb.append("\n")
                sb.append(pad)
                lineLen = 0
                started = false
            }
            if (started) {
                sb.append(" ")
                lineLen += 1
            }
            sb.append(w)
            lineLen += wl
            started = true
        }
    }
    return sb.toString()
}

/// Standard output.
val out: Stream = Stream.forFd(1)
/// Standard error.
val err: Stream = Stream.forFd(2)
