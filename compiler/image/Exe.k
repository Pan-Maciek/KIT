// Self-contained executable packager and reader, mirroring `src/image/exe.cpp`.
//
//   [ kit runtime | zero padding to 4 KiB | module image | footer (40 bytes) ]

import kit.collection.*
import kit.io.*

import kit.core.*

internal val kExeMagic: String = "KITEXE"
internal val kFooterSize: Int = 40
internal val kImageAlign: Int = 4096

class ExeFooter(
    val imageOffset: Long,
    val imageSize: Long,
    val version: UInt,
    val checksum: ULong
)

// Why an executable could not be read or written, as a message for the user.
error class ExeError(val message: String)

private fun fnv1a64Bytes(bytes: ReadOnlyArray<UByte>): ULong {
    var h = 14695981039346656037uL
    for (i in 0 until bytes.size) {
        h = (h xor bytes[i].toULong()) * 1099511628211uL
    }
    return h
}

private fun hasExeMagic(bytes: ReadOnlyArray<UByte>, at: Int): Boolean {
    if (at + 8 > bytes.size) return false
    return bytes[at].toInt() == 'K'.code &&
        bytes[at + 1].toInt() == 'I'.code &&
        bytes[at + 2].toInt() == 'T'.code &&
        bytes[at + 3].toInt() == 'E'.code &&
        bytes[at + 4].toInt() == 'X'.code &&
        bytes[at + 5].toInt() == 'E'.code &&
        bytes[at + 6].toInt() == 0 &&
        bytes[at + 7].toInt() == 0
}

private fun exeReadU32(bytes: ReadOnlyArray<UByte>, at: Int): UInt {
    val b0 = bytes[at].toUInt()
    val b1 = bytes[at + 1].toUInt() shl 8
    val b2 = bytes[at + 2].toUInt() shl 16
    val b3 = bytes[at + 3].toUInt() shl 24
    return b0 or b1 or b2 or b3
}

private fun exeReadU64(bytes: ReadOnlyArray<UByte>, at: Int): ULong {
    val lo = exeReadU32(bytes, at).toULong()
    val hi = exeReadU32(bytes, at + 4).toULong()
    return lo or (hi shl 32)
}

fun makeExeFooter(imageOffset: Long, image: ReadOnlyArray<UByte>): ImmutableArray<UByte> {
    val sink = ByteSink()
    sink.u8('K'.code)
    sink.u8('I'.code)
    sink.u8('T'.code)
    sink.u8('E'.code)
    sink.u8('X'.code)
    sink.u8('E'.code)
    sink.u8(0)
    sink.u8(0)
    sink.u64(imageOffset.toULong())
    sink.u64(image.size.toULong())
    sink.u32(kFormatVersion)
    sink.u32(0u)
    sink.u64(fnv1a64Bytes(image))
    return sink.toImmutableArray()
}

// The footer of the executable at `path`; null if `path` is not one (no footer).
fun readExeFooter(path: String): ExeError!ExeFooter? {
    val size = toolFileSize(path)
    if (size < 0L) return null
    if (size < kFooterSize.toLong()) return null
    val footerBytes = toolReadFileRange(path, size - kFooterSize.toLong(), kFooterSize)
        ?: return ExeError("cannot read '$path'")
    if (!hasExeMagic(footerBytes, 0)) return null

    val offsetU = exeReadU64(footerBytes, 8)
    val imageSizeU = exeReadU64(footerBytes, 16)
    val version = exeReadU32(footerBytes, 24)
    val reserved = exeReadU32(footerBytes, 28)
    val checksum = exeReadU64(footerBytes, 32)

    if (version !in kMinFormatVersion..kFormatVersion) {
        return ExeError(
            "'$path': embedded image has format version $version (this runtime reads version $kFormatVersion)"
        )
    }
    val bodyU = (size - kFooterSize.toLong()).toULong()
    if (reserved != 0u || offsetU > bodyU || imageSizeU != bodyU - offsetU) {
        return ExeError("'$path': corrupt executable footer")
    }
    if (offsetU > 9223372036854775807uL || imageSizeU > 9223372036854775807uL) {
        return ExeError("'$path': corrupt executable footer")
    }
    return ExeFooter(offsetU.toLong(), imageSizeU.toLong(), version, checksum)
}

// The image embedded in the executable at `path`; null if `path` is not one.
fun readEmbeddedImage(path: String): ExeError!Array<UByte>? {
    val f = (try readExeFooter(path)) ?: return null
    if (f.imageSize > 2147483647L) return ExeError("'$path': embedded image too large")
    val image = toolReadFileRange(path, f.imageOffset, f.imageSize.toInt())
        ?: return ExeError("cannot read the embedded image of '$path'")
    if (fnv1a64Bytes(image) != f.checksum) return ExeError("'$path': corrupt embedded image (checksum mismatch)")
    return image
}

// What the running executable is made of before its image: the runtime.
fun readSelfRuntimePrefix(): ExeError!Array<UByte> {
    val selfPath = toolSelfExePath()
    if (selfPath.isEmpty()) return ExeError("cannot determine self executable path")
    val f = try readExeFooter(selfPath)
    if (f == null) {
        val size = toolFileSize(selfPath)
        if (size !in 1L..2147483647L) return ExeError("'$selfPath': invalid runtime size")
        return toolReadFileRange(selfPath, 0L, size.toInt())
            ?: return ExeError("cannot read runtime from '$selfPath'")
    }
    if (f.imageOffset !in 1L..2147483647L) return ExeError("'$selfPath': invalid runtime prefix size")
    return toolReadFileRange(selfPath, 0L, f.imageOffset.toInt())
        ?: return ExeError("cannot read runtime prefix from '$selfPath'")
}

fun readSelfResources(): ArrayList<ImgResource>? {
    val envImg = toolGetEnv("KIT_IMAGE")
    if (envImg != null && !envImg.isEmpty()) {
        val bytes = try? readFileBytes(envImg) ?: return null
        return readImageResources(bytes)
    }
    val selfPath = toolSelfExePath()
    if (selfPath.isEmpty()) return null
    val embedded = try readEmbeddedImage(selfPath) catch { else -> return null }
    return readImageResources(embedded ?: return ArrayList<ImgResource>())
}

fun assembleExecutableBytes(
    runtime: ReadOnlyArray<UByte>,
    image: ReadOnlyArray<UByte>
): ImmutableArray<UByte> {
    val sink = ByteSink()
    sink.raw(runtime)
    sink.align(kImageAlign)
    val offset = sink.size().toLong()
    sink.raw(image)
    sink.raw(makeExeFooter(offset, image))
    return sink.toImmutableArray()
}

fun writeExecutable(
    runtime: ReadOnlyArray<UByte>,
    image: ReadOnlyArray<UByte>,
    outPath: String
): ExeError!Unit {
    val bytes = assembleExecutableBytes(runtime, image)
    val failure = toolWriteFileAtomic(outPath, bytes, 493)
    if (failure != null) return ExeError(failure)
}
