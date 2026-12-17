// Internal @Native wrappers for Phase 0 runtime/OS natives (`src/vm/natives.cpp`).
// Kept internal to the compiler/CLI so they do not pollute user-facing `std/`.

import kit.collection.*
import kit.core.*
import kit.io.*

@Native("kit.rt.selfExePath")
private external fun rtSelfExePath(): Array<UByte>

@Native("kit.rt.fileSize")
private external fun rtFileSize(path: ReadOnlyArray<UByte>, pathLen: Int): Long

@Native("kit.rt.readFileRange")
private external fun rtReadFileRange(
    path: ReadOnlyArray<UByte>,
    pathLen: Int,
    offset: Long,
    len: Int
): Array<UByte>?

@Native("kit.rt.writeFileAtomic")
private external fun rtWriteFileAtomic(
    path: ReadOnlyArray<UByte>,
    pathLen: Int,
    data: ReadOnlyArray<UByte>,
    dataLen: Int,
    mode: Int
): Array<UByte>?

@Native("kit.rt.makeDirectories")
private external fun rtMakeDirectories(path: ReadOnlyArray<UByte>, pathLen: Int): Boolean

@Native("kit.rt.getEnv")
private external fun rtGetEnv(name: ReadOnlyArray<UByte>, nameLen: Int): Array<UByte>?

@Native("kit.rt.precompile")
private external fun rtPrecompile(kimg: ReadOnlyArray<UByte>, kimgLen: Int): Array<UByte>?

@Native("kit.rt.runImage")
private external fun rtRunImage(
    kimg: ReadOnlyArray<UByte>,
    kimgLen: Int,
    entry: ReadOnlyArray<UByte>,
    entryLen: Int,
    argsBuf: ReadOnlyArray<UByte>,
    argsLen: Int,
    heapInit: Long,
    heapMax: Long,
    flags: Int,
    prog: ReadOnlyArray<UByte>,
    progLen: Int
): Int

@Native("kit.rt.runTest")
private external fun rtRunTest(
    kimg: ReadOnlyArray<UByte>,
    kimgLen: Int,
    testName: ReadOnlyArray<UByte>,
    testNameLen: Int,
    gcStress: Boolean
): Array<UByte>?

internal fun toolSelfExePath(): String {
    val raw = rtSelfExePath()
    return try? stringFromBytes(raw, raw.size) ?: ""
}

internal fun toolFileSize(path: String): Long {
    val p = path.toByteArray()
    return rtFileSize(p, p.size)
}

internal fun toolReadFileRange(path: String, offset: Long, len: Int): Array<UByte>? {
    val p = path.toByteArray()
    return rtReadFileRange(p, p.size, offset, len)
}

internal fun toolWriteFileAtomic(path: String, data: ReadOnlyArray<UByte>, mode: Int): String? {
    val p = path.toByteArray()
    val err = rtWriteFileAtomic(p, p.size, data, data.size, mode) ?: return null
    return try? stringFromBytes(err, err.size) ?: "writeFileAtomic failed"
}

internal fun toolMakeDirectories(path: String): Boolean {
    val p = path.toByteArray()
    return rtMakeDirectories(p, p.size)
}

internal fun toolGetEnv(name: String): String? {
    val n = name.toByteArray()
    val v = rtGetEnv(n, n.size) ?: return null
    return try? stringFromBytes(v, v.size)
}

internal fun toolPrecompile(kimg: ReadOnlyArray<UByte>): Array<UByte>? =
    rtPrecompile(kimg, kimg.size)

internal fun toolRunImage(
    kimg: ReadOnlyArray<UByte>,
    entry: String,
    args: ArrayList<String>,
    heapInit: Long,
    heapMax: Long,
    flags: Int,
    prog: String
): Int {
    val e = entry.toByteArray()
    val p = prog.toByteArray()
    val buf = ByteBuffer()
    for (a in args) {
        buf.putAll(a)
        buf.put(0.toUByte())
    }
    val argsBytes = buf.toImmutableArray()
    return rtRunImage(kimg, kimg.size, e, e.size, argsBytes, argsBytes.size, heapInit, heapMax, flags, p, p.size)
}

internal fun toolRunTest(kimg: ReadOnlyArray<UByte>, testName: String, gcStress: Boolean): String? {
    val t = testName.toByteArray()
    val err = rtRunTest(kimg, kimg.size, t, t.size, gcStress) ?: return null
    return try? stringFromBytes(err, err.size) ?: "test failed"
}

@Native("kit.rt.linkProject")
private external fun rtLinkProject(
    source: ReadOnlyArray<UByte>, sourceLen: Int,
    archives: ReadOnlyArray<UByte>, archivesLen: Int,
    args: ReadOnlyArray<UByte>, argsLen: Int
): Array<UByte>?

// Null in the relinked compiler, otherwise the child status or a host diagnostic.
internal fun toolLinkProject(source: String, archives: ArrayList<String>, args: Array<String>): String? {
    val c = source.toByteArray()
    val libs = ByteBuffer()
    for (path in archives) {
        libs.putAll(path)
        libs.put(0.toUByte())
    }
    val command = ByteBuffer()
    for (arg in args) {
        command.putAll(arg)
        command.put(0.toUByte())
    }
    val l = libs.toImmutableArray()
    val a = command.toImmutableArray()
    val result = rtLinkProject(c, c.size, l, l.size, a, a.size) ?: return null
    return try? stringFromBytes(result, result.size) ?: "native project link failed"
}
