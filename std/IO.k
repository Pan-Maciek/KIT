// Standard I/O and process helpers backed by static runtime natives.

@Native("kit.rt.stdoutWrite")
private external fun rtStdoutWrite(bytes: ReadOnlyArray<UByte>, len: Int)

@Native("kit.rt.stderrWrite")
private external fun rtStderrWrite(bytes: ReadOnlyArray<UByte>, len: Int)

@Native("kit.rt.readFile")
private external fun rtReadFile(path: ReadOnlyArray<UByte>, pathLen: Int): Array<UByte>?

@Native("kit.rt.writeFile")
private external fun rtWriteFile(path: ReadOnlyArray<UByte>, pathLen: Int, data: ReadOnlyArray<UByte>, dataLen: Int): Boolean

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

fun readFileBytes(path: String): Array<UByte>? {
    val p = path.toByteArray()
    return rtReadFile(p, p.size)
}

fun readFileText(path: String): String? {
    val data = readFileBytes(path) ?: return null
    return stringFromBytes(data, data.size)
}

fun writeFile(path: String, data: ReadOnlyArray<UByte>): Boolean {
    val p = path.toByteArray()
    return rtWriteFile(p, p.size, data, data.size)
}

fun writeFile(path: String, text: String): Boolean = writeFile(path, text.toByteArray())

fun exitProcess(code: Int): Nothing {
    rtExit(code)
    while (true) {}
}

class File(val path: String) {
    fun readBytes(): Array<UByte>? = readFileBytes(path)
    fun readText(): String? = readFileText(path)
    fun writeBytes(data: ReadOnlyArray<UByte>): Boolean = writeFile(path, data)
    fun writeText(text: String): Boolean = writeFile(path, text)
}
