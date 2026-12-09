// Standard I/O and process helpers backed by static runtime natives.

@Native("kit.rt.stdoutWrite")
private external fun rtStdoutWrite(bytes: ByteArray, len: Int)

@Native("kit.rt.stderrWrite")
private external fun rtStderrWrite(bytes: ByteArray, len: Int)

@Native("kit.rt.readFile")
private external fun rtReadFile(path: ByteArray, pathLen: Int): ByteArray?

@Native("kit.rt.writeFile")
private external fun rtWriteFile(path: ByteArray, pathLen: Int, data: ByteArray, dataLen: Int): Boolean

@Native("kit.rt.exit")
private external fun rtExit(code: Int)

fun print(s: String) {
    val raw = s.toByteArray()
    rtStdoutWrite(raw, raw.size)
}

fun eprint(s: String) {
    val raw = s.toByteArray()
    rtStderrWrite(raw, raw.size)
}

fun eprintln(s: String) {
    eprint(s)
    eprint("\n")
}

fun readFileBytes(path: String): ByteArray? {
    val p = path.toByteArray()
    return rtReadFile(p, p.size)
}

fun readFileText(path: String): String? {
    val data = readFileBytes(path) ?: return null
    return stringFromBytes(data, data.size)
}

fun writeFileBytes(path: String, data: ByteArray): Boolean {
    val p = path.toByteArray()
    return rtWriteFile(p, p.size, data, data.size)
}

fun writeFileText(path: String, text: String): Boolean {
    return writeFileBytes(path, text.toByteArray())
}

fun exitProcess(code: Int): Nothing {
    rtExit(code)
    while (true) {}
}

class File(val path: String) {
    fun readBytes(): ByteArray? = readFileBytes(path)
    fun readText(): String? = readFileText(path)
    fun writeBytes(data: ByteArray): Boolean = writeFileBytes(path, data)
    fun writeText(text: String): Boolean = writeFileText(path, text)
}
