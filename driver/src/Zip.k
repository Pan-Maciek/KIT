package driver

// Minimal zip archives (PKWARE APPNOTE): enough for `.klib` bundles
// (docs/modules.md §4). The writer stores entries uncompressed with a fixed
// timestamp, so the same inputs give the same bytes. The reader accepts
// stored entries only (no deflate, encryption, data descriptors or zip64) and
// bounds-checks everything, so a corrupt archive is a Fail, never a panic.
//
// The kit port of src/zip.cpp.

// `name` is '/'-separated, relative, with no "." or ".." parts.
class ZipEntry(val name: String, val data: ReadOnlyArray<Byte>)

private val localSig = 0x04034b50
private val centralSig = 0x02014b50
private val endSig = 0x06054b50
private val localSize = 30
private val centralSize = 46
private val endSize = 22
private val version = 20       // 2.0: stored entries, directories
private val utf8Flag = 0x0800
private val dosDate = 33       // 1980-01-01, the earliest DOS date

private val crcTable: ImmutableArray<Int> = ImmutableArray(256) { i ->
    var c = i
    for (k in 0 until 8) c = if ((c and 1) != 0) 0xedb88320L.toInt() xor (c ushr 1) else c ushr 1
    c
}

// CRC-32 as an unsigned value.
fun crc32(bytes: ReadOnlyArray<Byte>): Long {
    var c = -1
    for (i in 0 until bytes.size) c = crcTable[(c xor bytes[i].toInt()) and 0xFF] xor (c ushr 8)
    return c.inv().toLong() and 0xffffffffL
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
            val c = name.byteAt(i).toInt() and 0xFF
            if (c == '\\'.code || c == ':'.code || c < 0x20) return false
        }
    }
    return true
}

fun writeZip(entries: List<ZipEntry>): ImmutableArray<Byte> {
    val out = ByteBuffer()
    val central = ByteBuffer()
    for (i in 0 until entries.size()) {
        val e = entries.get(i)
        val name = e.name.toByteArray()
        val offset = out.size
        val crc = crc32(e.data).toInt()
        val size = e.data.size

        out.put32(localSig)
        out.put16(version)
        out.put16(utf8Flag)
        out.put16(0)             // stored
        out.put16(0)             // time
        out.put16(dosDate)
        out.put32(crc)
        out.put32(size)
        out.put32(size)
        out.put16(name.size)
        out.put16(0)             // extra
        out.putAll(name)
        out.putAll(e.data)

        central.put32(centralSig)
        central.put16(version)   // made by: MS-DOS, 2.0
        central.put16(version)
        central.put16(utf8Flag)
        central.put16(0)
        central.put16(0)
        central.put16(dosDate)
        central.put32(crc)
        central.put32(size)
        central.put32(size)
        central.put16(name.size)
        central.put16(0)         // extra
        central.put16(0)         // comment
        central.put16(0)         // disk
        central.put16(0)         // internal attributes
        central.put32(0)         // external attributes
        central.put32(offset)
        central.putAll(name)
    }
    val cdOffset = out.size
    out.putAll(central.toBytes())
    out.put32(endSig)
    out.put16(0)
    out.put16(0)
    out.put16(entries.size())
    out.put16(entries.size())
    out.put32(central.size)
    out.put32(cdOffset)
    out.put16(0)                 // comment
    return out.toBytes()
}

private fun invalid(message: String): Fail<List<ZipEntry>> =
    Fail<List<ZipEntry>>("not a valid zip archive: $message")

// The end record is the last thing in the file, followed by a comment of at
// most 64 KiB. Returns its offset, or -1.
private fun findEnd(b: ReadOnlyArray<Byte>): Int {
    val lowest = if (b.size > endSize + 0xffff) b.size - endSize - 0xffff else 0
    for (at in b.size - endSize downTo lowest) {
        if (get32(b, at) == endSig.toLong() && at + endSize + get16(b, at + 20) == b.size) return at
    }
    return -1
}

// Entries in central-directory order. Rejects duplicate and unsafe names.
fun readZip(b: ReadOnlyArray<Byte>): Outcome<List<ZipEntry>> {
    if (b.size < endSize) return invalid("too short")
    val end = findEnd(b)
    if (end < 0) return invalid("no end of central directory record")
    if (get16(b, end + 4) != 0 || get16(b, end + 6) != 0) return invalid("multi-disk archives are not supported")
    val count = get16(b, end + 10)
    if (get16(b, end + 8) != count) return invalid("inconsistent entry counts")
    val cdSize = get32(b, end + 12)
    val cdOffset = get32(b, end + 16)
    if (cdOffset == 0xffffffffL || count == 0xffff) return invalid("zip64 archives are not supported")
    // Offsets are untrusted 32-bit values, so they are compared as Longs; once
    // in bounds they fit an Int.
    val cdEnd = cdOffset + cdSize
    if (cdEnd > end.toLong()) return invalid("central directory out of bounds")

    val entries = ArrayList<ZipEntry>()
    val seen = HashSet<String>()
    var at = cdOffset.toInt()
    for (i in 0 until count) {
        if ((at + centralSize).toLong() > cdEnd || get32(b, at) != centralSig.toLong())
            return invalid("bad central directory entry")
        val flags = get16(b, at + 8)
        val method = get16(b, at + 10)
        val crc = get32(b, at + 16)
        val csize = get32(b, at + 20)
        val usize = get32(b, at + 24)
        val nameLen = get16(b, at + 28)
        val local = get32(b, at + 42)
        val next = at + centralSize + nameLen + get16(b, at + 30) + get16(b, at + 32)
        if (next.toLong() > cdEnd) return invalid("central directory entry out of bounds")
        val nameBytes = copyOfRange(b, at + centralSize, at + centralSize + nameLen)
        val name = stringFromBytes(nameBytes, nameLen) ?: return invalid("entry name is not valid UTF-8")
        at = next

        if ((flags and 0x0001) != 0) return Fail<List<ZipEntry>>("'$name': encrypted entries are not supported")
        if ((flags and 0x0008) != 0) return Fail<List<ZipEntry>>("'$name': data descriptors are not supported")
        if (name.endsWith("/")) {
            if (csize != 0L || usize != 0L) return invalid("directory entry '$name' has data")
            continue  // directories are implied by file names
        }
        if (!validEntryName(name)) return invalid("unsafe entry name '$name'")
        if (method != 0)
            return Fail<List<ZipEntry>>("'$name': compression method $method is not supported (only stored entries)")
        if (csize != usize) return invalid("'$name': stored entry with different sizes")
        if (!seen.add(name)) return invalid("duplicate entry '$name'")

        if (local + localSize.toLong() > cdOffset || get32(b, local.toInt()) != localSig.toLong())
            return invalid("'$name': bad local header")
        val header = local.toInt()
        val data = header + localSize + get16(b, header + 26) + get16(b, header + 28)
        // The name length is checked first, so the name bytes are in bounds
        // once the data is.
        if (get16(b, header + 8) != method || get16(b, header + 26) != nameLen)
            return invalid("'$name': local header does not match the central directory")
        if (data.toLong() + usize > cdOffset) return invalid("'$name': data out of bounds")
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
