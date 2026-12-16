// File URIs escape individual UTF-8 bytes. A plus is literal, unlike form data.

import kit.core.*
import kit.io.*

fun filePathToUri(path: String): String {
    var absolute = path
    if (!path.startsWith("/")) {
        val cwd = try? currentDir() ?: ""
        absolute = try? canonicalPath(path) ?: "$cwd/$path"
    }
    val hex = "0123456789ABCDEF"
    val out = StringBuilder()
    out.append("file://")
    for (i in 0 until absolute.length) {
        val b = absolute.byteAt(i).toInt()
        if (b in 65..90 || b in 97..122 || b in 48..57 || b == 47 || b == 45 || b == 95 ||
            b == 46 || b == 126) {
            out.appendByte(b.toUByte())
        } else {
            out.append('%')
            out.appendByte(hex.byteAt(b / 16))
            out.appendByte(hex.byteAt(b % 16))
        }
    }
    return out.toString()
}

private fun uriDigit(b: Int): Int {
    if (b in 48..57) return b - 48
    if (b in 65..70) return b - 55
    if (b in 97..102) return b - 87
    return -1
}

fun uriToFilePath(uri: String): String? {
    var i = 7
    if (uri.startsWith("file://localhost/")) i = 16
    else if (!uri.startsWith("file:///")) return null
    val bytes = Array<UByte>(uri.length - i)
    var n = 0
    while (i < uri.length) {
        var b = uri.byteAt(i).toInt()
        i++
        if (b == '%'.code) {
            if (i + 2 > uri.length) return null
            val hi = uriDigit(uri.byteAt(i).toInt())
            val lo = uriDigit(uri.byteAt(i + 1).toInt())
            if (hi < 0 || lo < 0) return null
            b = hi * 16 + lo
            i += 2
        }
        if (b == 0) return null
        bytes[n] = b.toUByte()
        n++
    }
    return try? stringFromBytes(bytes, n)
}
