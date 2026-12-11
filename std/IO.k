// Standard I/O and process helpers backed by static runtime natives.

@Native("kit.rt.stdoutWrite")
private external fun rtStdoutWrite(bytes: ReadOnlyArray<UByte>, len: Int)

@Native("kit.rt.stderrWrite")
private external fun rtStderrWrite(bytes: ReadOnlyArray<UByte>, len: Int)

@Native("kit.rt.readFile")
private external fun rtReadFile(path: ReadOnlyArray<UByte>, pathLen: Int): Array<UByte>?

@Native("kit.rt.writeFile")
private external fun rtWriteFile(path: ReadOnlyArray<UByte>, pathLen: Int, data: ReadOnlyArray<UByte>, dataLen: Int): Boolean

@Native("kit.rt.fileKind")
private external fun rtFileKind(path: ReadOnlyArray<UByte>, pathLen: Int): Int

@Native("kit.rt.listDir")
private external fun rtListDir(path: ReadOnlyArray<UByte>, pathLen: Int): Array<UByte>?

@Native("kit.rt.canonicalPath")
private external fun rtCanonicalPath(path: ReadOnlyArray<UByte>, pathLen: Int): Array<UByte>?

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

private fun fileKind(path: String): Int {
    val p = path.toByteArray()
    return rtFileKind(p, p.size)
}

// Whether `path` is a regular file, or a directory. Both follow symlinks.
fun isFile(path: String): Boolean = fileKind(path) == 1
fun isDirectory(path: String): Boolean = fileKind(path) == 2

// A symlink to a directory is neither, so that walking a tree cannot loop.
class DirEntry(val name: String, val isDirectory: Boolean, val isFile: Boolean)

// The entries of a directory, sorted by name; null if it cannot be listed (or
// holds a name that is not UTF-8).
fun listDirectory(path: String): List<DirEntry>? {
    val p = path.toByteArray()
    val data = rtListDir(p, p.size) ?: return null
    val out = ArrayList<DirEntry>()
    var at = 0
    while (at < data.size) {
        var end = at + 1
        while (data[end] != 0u) end++
        val bytes = copyOfRange(data, at + 1, end)
        val name = stringFromBytes(bytes, bytes.size) ?: return null
        out.add(DirEntry(name, data[at].toInt() == 'd'.code, data[at].toInt() == 'f'.code))
        at = end + 1
    }
    return out
}

// The absolute path of `path` with symlinks, "." and ".." resolved as far as
// it exists; null on error.
fun canonicalPath(path: String): String? {
    val p = path.toByteArray()
    val out = rtCanonicalPath(p, p.size) ?: return null
    return stringFromBytes(out, out.size)
}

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
