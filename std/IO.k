package kit.io

import kit.collection.*
import kit.core.*

// Standard I/O and process helpers backed by static runtime natives.

@Native("kit.rt.stdoutWrite")
private external fun rtStdoutWrite(bytes: ReadOnlyArray<UByte>, len: Int)

@Native("kit.rt.stderrWrite")
private external fun rtStderrWrite(bytes: ReadOnlyArray<UByte>, len: Int)

@Native("kit.rt.readFile")
private external fun rtReadFile(path: ReadOnlyArray<UByte>, pathLen: Int): Array<UByte>?

@Native("kit.rt.writeFile")
private external fun rtWriteFile(
    path: ReadOnlyArray<UByte>, pathLen: Int, data: ReadOnlyArray<UByte>, dataLen: Int
): Boolean

@Native("kit.rt.fileKind")
private external fun rtFileKind(path: ReadOnlyArray<UByte>, pathLen: Int): Int

@Native("kit.rt.listDir")
private external fun rtListDir(path: ReadOnlyArray<UByte>, pathLen: Int): Array<UByte>?

@Native("kit.rt.canonicalPath")
private external fun rtCanonicalPath(path: ReadOnlyArray<UByte>, pathLen: Int): Array<UByte>?

@Native("kit.rt.lastIoError")
private external fun rtLastIoError(): Int

@Native("kit.rt.lastIoErrorMessage")
private external fun rtLastIoErrorMessage(): String

@Native("kit.rt.exit")
private external fun rtExit(code: Int)

@Native("kit.rt.stdinRead")
private external fun rtStdinRead(buf: Array<UByte>, maxLen: Int): Int

@Native("kit.rt.stdoutFlush")
private external fun rtStdoutFlush()

@Native("kit.rt.currentDir")
private external fun rtCurrentDir(): Array<UByte>?

/// Writes `s` to standard output without a trailing newline.
fun print(s: String) {
    val raw = s.toByteArray()
    rtStdoutWrite(raw, raw.size)
}

/// Writes `s` to standard error without a trailing newline.
fun eprint(s: String) {
    val raw = s.toByteArray()
    rtStderrWrite(raw, raw.size)
}

/// Writes `s` followed by a newline to standard error.
fun eprintln(s: String) {
    eprint(s)
    eprint("\n")
}

/// The file or directory does not exist.
error object NotFound
/// Access to the file or directory is denied.
error object PermissionDenied
/// A file operation named a directory.
error object IsDirectory
/// A directory operation named something that is not a directory.
error object NotDirectory

/// Any other failure of the system, with the path and its description.
error class IoFailure(val path: String, val message: String)

/// Errors reported by the file system and standard-stream functions.
error set IoError = {
    NotFound, PermissionDenied, IsDirectory, NotDirectory, InvalidUtf8, IoFailure
}

// The error of the file system native that has just failed.
private fun ioError(path: String): IoError = when (rtLastIoError()) {
    1 -> NotFound
    2 -> PermissionDenied
    3 -> IsDirectory
    4 -> NotDirectory
    else -> IoFailure(path, rtLastIoErrorMessage())
}

/// All bytes of the file at `path`.
fun readFileBytes(path: String): IoError!Array<UByte> {
    val p = path.toByteArray()
    return rtReadFile(p, p.size) ?: return ioError(path)
}

/// The UTF-8 text of the file at `path`; fails with `InvalidUtf8` if it is not UTF-8.
fun readFileText(path: String): IoError!String {
    val data = try readFileBytes(path)
    return try stringFromBytes(data, data.size)
}

/// Writes `data` to the file at `path`, replacing it.
fun writeFile(path: String, data: ReadOnlyArray<UByte>): IoError!Unit {
    val p = path.toByteArray()
    if (!rtWriteFile(p, p.size, data, data.size)) return ioError(path)
}

/// Writes the UTF-8 bytes of `text` to the file at `path`, replacing it.
fun writeFile(path: String, text: String): IoError!Unit = try writeFile(path, text.toByteArray())

private fun fileKind(path: String): Int {
    val p = path.toByteArray()
    return rtFileKind(p, p.size)
}

/// Whether `path` is a regular file. Follows symlinks.
fun isFile(path: String): Boolean = fileKind(path) == 1

/// Whether `path` is a directory. Follows symlinks.
fun isDirectory(path: String): Boolean = fileKind(path) == 2

/// One entry of a directory. A symlink to a directory is neither a directory
/// nor a file, so that walking a tree cannot loop.
class DirEntry(val name: String, val isDirectory: Boolean, val isFile: Boolean)

/// The entries of a directory, sorted by name. A name that is not UTF-8 fails
/// with `InvalidUtf8`.
fun listDirectory(path: String): IoError!List<DirEntry> {
    val p = path.toByteArray()
    val data = rtListDir(p, p.size) ?: return ioError(path)
    val out = ArrayList<DirEntry>()
    var at = 0
    while (at < data.size) {
        var end = at + 1
        while (data[end] != 0u) end++
        val bytes = copyOfRange(data, at + 1, end)
        val name = try stringFromBytes(bytes, bytes.size)
        out.add(DirEntry(name, data[at].toInt() == 'd'.code, data[at].toInt() == 'f'.code))
        at = end + 1
    }
    return out
}

/// The absolute path of `path` with symlinks, "." and ".." resolved as far as
/// it exists.
fun canonicalPath(path: String): IoError!String {
    val p = path.toByteArray()
    val out = rtCanonicalPath(p, p.size) ?: return ioError(path)
    return try stringFromBytes(out, out.size)
}

/// Exits the process with status `code`.
fun exitProcess(code: Int): Nothing {
    rtExit(code)
    while (true) {}
}

/// Flushes buffered standard output.
fun flushStdout() {
    rtStdoutFlush()
}

/// Reads up to `maxLen` bytes of standard input into `buf[0 until n]` and
/// returns the number read (0 at end of input).
fun readStdin(buf: Array<UByte>, maxLen: Int): IoError!Int {
    require(maxLen >= 0 && maxLen <= buf.size, "maxLen out of range")
    val n = rtStdinRead(buf, maxLen)
    if (n < 0) return ioError("<stdin>")
    return n
}

/// All of standard input, up to the end of the stream.
fun readStdinAll(): IoError!ImmutableArray<UByte> {
    val buf = Array<UByte>(4096)
    val bb = ByteBuffer()
    while (true) {
        val n = try readStdin(buf, buf.size)
        if (n == 0) break
        if (n == buf.size) bb.putAll(buf) else bb.putAll(copyOfRange(buf, 0, n))
    }
    return bb.toImmutableArray()
}

/// All of standard input as a String; fails with `InvalidUtf8` if it is not UTF-8.
fun readStdinText(): IoError!String {
    val data = try readStdinAll()
    return try stringFromBytes(data, data.size)
}

/// The absolute path of the working directory.
fun currentDir(): IoError!String {
    val out = rtCurrentDir() ?: return ioError(".")
    return try stringFromBytes(out, out.size)
}

/// A file at `path`.
class File(val path: String) {
    /// All bytes of the file.
    fun readBytes(): IoError!Array<UByte> = try readFileBytes(path)
    /// The UTF-8 text of the file.
    fun readText(): IoError!String = try readFileText(path)
    /// Replaces the file with `data`.
    fun writeBytes(data: ReadOnlyArray<UByte>): IoError!Unit = try writeFile(path, data)
    /// Replaces the file with the UTF-8 bytes of `text`.
    fun writeText(text: String): IoError!Unit = try writeFile(path, text)
}
