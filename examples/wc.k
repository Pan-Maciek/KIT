// kit run examples/wc.k -- README.md examples/wc.k
// Like wc -lwc, count LF bytes, ASCII-whitespace-delimited words and UTF-8 bytes.

import kit.io.*

struct Counts(val lines: Int, val words: Int, val bytes: Int) {
    operator fun plus(other: Counts): Counts =
        Counts(lines + other.lines, words + other.words, bytes + other.bytes)

    fun report(path: String) {
        println("$lines $words $bytes $path")
    }
}

fun count(data: Array<UByte>): Counts {
    var lines = 0
    var words = 0
    var inWord = false
    for (byte in data) {
        val c = byte.toInt()
        if (c == 10) lines++
        val space = c == 32 || 9 <= c <= 13
        if (!space && !inWord) words++
        inWord = !space
    }
    return Counts(lines, words, data.size)
}

fun main(paths: Array<String>) {
    if (paths.size == 0) {
        eprintln("usage: wc FILE...")
        exitProcess(1)
    }
    var total = Counts(0, 0, 0)
    var failed = false
    for (path in paths) {
        val data = try readFileBytes(path) catch {
            is NotFound -> {
                eprintln("$path: not found")
                failed = true
                continue
            }
            else -> {
                eprintln("$path: cannot read")
                failed = true
                continue
            }
        }
        val stats = count(data)
        stats.report(path)
        total += stats
    }
    if (paths.size > 1) total.report("total")
    if (failed) exitProcess(1)
}
