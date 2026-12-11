package driver

// Minimal zip archives (PKWARE APPNOTE): enough for `.klib` bundles
// (docs/modules.md §4). The writer stores entries uncompressed with a fixed
// timestamp, so the same inputs give the same bytes. The reader accepts
// stored entries only (no deflate, encryption, data descriptors or zip64) and
// bounds-checks everything, so a corrupt archive is a Fail, never a panic.
//
// The kit port of src/zip.cpp.

// `name` is '/'-separated, relative, with no "." or ".." parts.
class ZipEntry(val name: String, val data: ReadOnlyArray<UByte>)

private val localSig = 0x04034b50u
private val centralSig = 0x02014b50u
private val endSig = 0x06054b50u
private val localSize = 30
private val centralSize = 46
private val endSize = 22
private val version: UShort = 20u       // 2.0: stored entries, directories
private val utf8Flag: UShort = 0x0800u
private val dosDate: UShort = 33u       // 1980-01-01, the earliest DOS date

private val crcTable: ImmutableArray<UInt> = ImmutableArray(256) { i ->
    var c = i.toUInt()
    for (k in 0 until 8) c = if ((c and 1u) != 0u) 0xedb88320u xor (c shr 1) else c shr 1
    c
}

fun crc32(bytes: ReadOnlyArray<UByte>): UInt {
    var c = 0xffffffffu
    for (i in 0 until bytes.size) c = crcTable[((c xor bytes[i].toUInt()) and 0xFFu).toInt()] xor (c shr 8)
    return c.inv()
}

// Whether `name` is a safe relative entry name (see ZipEntry).
fun validEntryName(name: String): Boolean {
    val n = name.length
    if (n == 0 || n > 0xffff || name.startsWith("/") || name.endsWith("/")) return false
    var start = 0
    for (i in 0..n) {
        if (i == n || name.byteAt(i).toInt() == '/'.code) {
            val part = name.substring(start, i)
            if (part.isEmpty() || part == "." || part == "..") return false
            start = i + 1
        } else {
            val c = name.byteAt(i).toInt()
            if (c == '\\'.code || c == ':'.code || c < 0x20) return false
        }
    }
    return true
}

fun writeZip(entries: List<ZipEntry>): ImmutableArray<UByte> {
    val out = ByteBuffer()
    val central = ByteBuffer()
    for (i in 0 until entries.size()) {
        val e = entries.get(i)
        val name = e.name.toByteArray()
        val offset = out.size.toUInt()
        val crc = crc32(e.data)
        val size = e.data.size.toUInt()
        val nameSize = name.size.toUShort()

        out.putUInt(localSig)
        out.putUShort(version)
        out.putUShort(utf8Flag)
        out.putUShort(0)             // stored
        out.putUShort(0)             // time
        out.putUShort(dosDate)
        out.putUInt(crc)
        out.putUInt(size)
        out.putUInt(size)
        out.putUShort(nameSize)
        out.putUShort(0)             // extra
        out.putAll(name)
        out.putAll(e.data)

        central.putUInt(centralSig)
        central.putUShort(version)   // made by: MS-DOS, 2.0
        central.putUShort(version)
        central.putUShort(utf8Flag)
        central.putUShort(0)
        central.putUShort(0)
        central.putUShort(dosDate)
        central.putUInt(crc)
        central.putUInt(size)
        central.putUInt(size)
        central.putUShort(nameSize)
        central.putUShort(0)         // extra
        central.putUShort(0)         // comment
        central.putUShort(0)         // disk
        central.putUShort(0)         // internal attributes
        central.putUInt(0)         // external attributes
        central.putUInt(offset)
        central.putAll(name)
    }
    val cdOffset = out.size.toUInt()
    out.putAll(central.toImmutableArray())
    out.putUInt(endSig)
    out.putUShort(0)
    out.putUShort(0)
    out.putUShort(entries.size().toUShort())
    out.putUShort(entries.size().toUShort())
    out.putUInt(central.size.toUInt())
    out.putUInt(cdOffset)
    out.putUShort(0)                 // comment
    return out.toImmutableArray()
}

private fun invalid(message: String): Fail<List<ZipEntry>> =
    Fail<List<ZipEntry>>("not a valid zip archive: $message")

// The end record is the last thing in the file, followed by a comment of at
// most 64 KiB. Returns its offset, or -1.
private fun findEnd(b: ReadOnlyArray<UByte>): Int {
    val lowest = if (b.size > endSize + 0xffff) b.size - endSize - 0xffff else 0
    for (at in b.size - endSize downTo lowest) {
        if (readUInt(b, at) == endSig && at + endSize + readUShort(b, at + 20).toInt() == b.size) return at
    }
    return -1
}

// Entries in central-directory order. Rejects duplicate and unsafe names.
fun readZip(b: ReadOnlyArray<UByte>): Outcome<List<ZipEntry>> {
    if (b.size < endSize) return invalid("too short")
    val end = findEnd(b)
    if (end < 0) return invalid("no end of central directory record")
    if (u16(b, end + 4) != 0 || u16(b, end + 6) != 0) return invalid("multi-disk archives are not supported")
    val count = u16(b, end + 10)
    if (u16(b, end + 8) != count) return invalid("inconsistent entry counts")
    val cdSize = readUInt(b, end + 12)
    val cdOffset = readUInt(b, end + 16)
    if (cdOffset == 0xffffffffu || count == 0xffff) return invalid("zip64 archives are not supported")
    // Offsets and sizes are untrusted 32-bit values, so their sums are taken
    // as ULongs; once in bounds they fit an Int.
    val cdEnd = cdOffset.toULong() + cdSize.toULong()
    if (cdEnd > end.toULong()) return invalid("central directory out of bounds")

    val entries = ArrayList<ZipEntry>()
    val seen = HashSet<String>()
    var at = cdOffset.toInt()
    for (i in 0 until count) {
        if ((at + centralSize).toULong() > cdEnd || readUInt(b, at) != centralSig)
            return invalid("bad central directory entry")
        val flags = u16(b, at + 8)
        val method = u16(b, at + 10)
        val crc = readUInt(b, at + 16)
        val csize = readUInt(b, at + 20)
        val usize = readUInt(b, at + 24)
        val nameLen = u16(b, at + 28)
        val local = readUInt(b, at + 42)
        val next = at + centralSize + nameLen + u16(b, at + 30) + u16(b, at + 32)
        if (next.toULong() > cdEnd) return invalid("central directory entry out of bounds")
        val nameBytes = copyOfRange(b, at + centralSize, at + centralSize + nameLen)
        val name = stringFromBytes(nameBytes, nameLen) ?: return invalid("entry name is not valid UTF-8")
        at = next

        if ((flags and 0x0001) != 0) return Fail<List<ZipEntry>>("'$name': encrypted entries are not supported")
        if ((flags and 0x0008) != 0) return Fail<List<ZipEntry>>("'$name': data descriptors are not supported")
        if (name.endsWith("/")) {
            if (csize != 0u || usize != 0u) return invalid("directory entry '$name' has data")
            continue  // directories are implied by file names
        }
        if (!validEntryName(name)) return invalid("unsafe entry name '$name'")
        if (method != 0)
            return Fail<List<ZipEntry>>("'$name': compression method $method is not supported (only stored entries)")
        if (csize != usize) return invalid("'$name': stored entry with different sizes")
        if (!seen.add(name)) return invalid("duplicate entry '$name'")

        if (local.toULong() + localSize.toULong() > cdOffset.toULong() || readUInt(b, local.toInt()) != localSig)
            return invalid("'$name': bad local header")
        val header = local.toInt()
        val data = header + localSize + u16(b, header + 26) + u16(b, header + 28)
        // The name length is checked first, so the name bytes are in bounds
        // once the data is.
        if (u16(b, header + 8) != method || u16(b, header + 26) != nameLen)
            return invalid("'$name': local header does not match the central directory")
        if (data.toULong() + usize.toULong() > cdOffset.toULong()) return invalid("'$name': data out of bounds")
        for (k in 0 until nameLen) {
            if (b[header + localSize + k] != nameBytes[k])
                return invalid("'$name': local header does not match the central directory")
        }
        val contents = copyOfRange(b, data, data + usize.toInt())
        if (crc32(contents) != crc) return invalid("'$name': checksum mismatch")
        entries.add(ZipEntry(name, contents))
    }
    return Ok<List<ZipEntry>>(entries)
}

// A 16-bit field as an Int, for offsets and lengths.
private fun u16(b: ReadOnlyArray<UByte>, at: Int): Int = readUShort(b, at).toInt()
