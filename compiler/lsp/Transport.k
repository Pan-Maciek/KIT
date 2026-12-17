// Keep unread bytes between frames, including a following message from the same read.

import kit.core.*
import kit.io.*

class LspReader {
    private val buf = Array<UByte>(8192)
    private var at = 0
    private var limit = 0

    // Input the client already sent, which the next `readMessage` handles without blocking.
    fun hasBuffered(): Boolean = at < limit

    private fun refill(): Boolean {
        if (at < limit) return true
        at = 0
        limit = try? readStdin(buf, buf.size) ?: 0
        return limit > 0
    }

    private fun headerLine(): String? {
        val line = StringBuilder()
        while (refill()) {
            var b = buf[at].toInt()
            at++
            if (b == 10) return line.toString()
            if (b == 13) continue
            if (b > 127) return null
            if (b in 65..90) b += 32
            line.appendByte(b.toUByte())
        }
        return null
    }

    fun readMessage(): String? {
        var length = -1
        while (true) {
            val line = headerLine() ?: return null
            if (line.isEmpty()) break
            if (!line.startsWith("content-length:")) continue
            var i = 15
            while (i < line.length && (line.byteAt(i).toInt() == 32 || line.byteAt(i).toInt() == 9))
                i++
            if (i == line.length || length >= 0) return null
            length = 0
            while (i < line.length) {
                val digit = line.byteAt(i).toInt() - 48
                if (digit !in 0..9 || length > (2147483647 - digit) / 10) return null
                length = length * 10 + digit
                i++
            }
        }
        if (length < 0) return null
        val body = ByteBuffer()
        var remaining = length
        while (remaining > 0) {
            if (!refill()) return null
            val count = if (remaining < limit - at) remaining else limit - at
            body.putAll(copyOfRange(buf, at, at + count))
            at += count
            remaining -= count
        }
        return try? stringFromBytes(body.toImmutableArray(), length)
    }
}

fun writeLspMessage(jsonText: String) {
    print("Content-Length: ${jsonText.length}\r\n\r\n")
    print(jsonText)
    flushStdout()
}
