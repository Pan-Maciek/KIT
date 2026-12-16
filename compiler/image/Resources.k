// Optional `.kimg` Resources section (SectionKind::Resources = 10).
// Holds sorted named binary blobs:
//   u32 count
//   count * { u32 nameLen, u8[nameLen] utf8Name, u32 dataLen, u8[dataLen] data }


import kit.collection.*
import kit.core.*
import kit.io.*

class ImgResource(val name: String, val data: ReadOnlyArray<UByte>)

fun encodeResourcesSection(resources: ArrayList<ImgResource>): ImmutableArray<UByte> {
    val sorted = ArrayList<ImgResource>()
    for (r in resources) sorted.add(r)
    // Insertion sort by name for deterministic fixed-point `.kimg` builds.
    for (i in 1 until sorted.size()) {
        val key = sorted[i]
        var j = i - 1
        while (j >= 0 && sorted[j].name > key.name) {
            sorted[j + 1] = sorted[j]
            j--
        }
        sorted[j + 1] = key
    }

    val sink = ByteSink()
    sink.u32(sorted.size().toUInt())
    for (r in sorted) {
        val nameBytes = r.name.toByteArray()
        sink.u32(nameBytes.size.toUInt())
        sink.raw(nameBytes)
        sink.u32(r.data.size.toUInt())
        sink.raw(r.data)
    }
    return sink.toImmutableArray()
}

private fun readLeU32(bytes: ReadOnlyArray<UByte>, at: Int): UInt {
    val b0 = bytes[at].toUInt()
    val b1 = bytes[at + 1].toUInt() shl 8
    val b2 = bytes[at + 2].toUInt() shl 16
    val b3 = bytes[at + 3].toUInt() shl 24
    return b0 or b1 or b2 or b3
}

private fun readLeU64(bytes: ReadOnlyArray<UByte>, at: Int): ULong {
    val lo = readLeU32(bytes, at).toULong()
    val hi = readLeU32(bytes, at + 4).toULong()
    return lo or (hi shl 32)
}

fun decodeResourcesSection(bytes: ReadOnlyArray<UByte>): ArrayList<ImgResource>? {
    if (bytes.size < 4) return null
    val countU = readLeU32(bytes, 0)
    var pos = 4
    val remaining = bytes.size - pos
    // Each entry is at least 8 bytes (u32 nameLen + u32 dataLen).
    if (countU > (remaining / 8).toUInt() || countU > 2147483647u) return null
    val count = countU.toInt()
    val out = ArrayList<ImgResource>()
    for (i in 0 until count) {
        if (bytes.size - pos < 4) return null
        val nameLenU = readLeU32(bytes, pos)
        pos += 4
        if (nameLenU > 2147483647u || nameLenU.toInt() > bytes.size - pos) return null
        val nameLen = nameLenU.toInt()
        val name = if (nameLen == 0) {
            ""
        } else {
            val slice = copyOfRange(bytes, pos, pos + nameLen)
            try? stringFromBytes(slice, nameLen) ?: return null
        }
        pos += nameLen

        if (bytes.size - pos < 4) return null
        val dataLenU = readLeU32(bytes, pos)
        pos += 4
        if (dataLenU > 2147483647u || dataLenU.toInt() > bytes.size - pos) return null
        val dataLen = dataLenU.toInt()
        val data = copyOfRange(bytes, pos, pos + dataLen)
        pos += dataLen
        out.add(ImgResource(name, data))
    }
    if (pos != bytes.size) return null
    return out
}

fun readImageResources(kimgBytes: ReadOnlyArray<UByte>): ArrayList<ImgResource>? {
    if (kimgBytes.size < kHeaderSize) return null
    if (kimgBytes[0].toInt() != 'K'.code ||
        kimgBytes[1].toInt() != 'I'.code ||
        kimgBytes[2].toInt() != 'T'.code ||
        kimgBytes[3].toInt() != 'I'.code ||
        kimgBytes[4].toInt() != 'M'.code ||
        kimgBytes[5].toInt() != 'G'.code ||
        kimgBytes[6].toInt() != 0 ||
        kimgBytes[7].toInt() != 0
    ) {
        return null
    }
    val version = readLeU32(kimgBytes, 8)
    if (version !in kMinFormatVersion..kFormatVersion) return null
    val sectionCount = readLeU32(kimgBytes, 16)
    val maxSections = ((kimgBytes.size - kHeaderSize) / kSectionEntrySize).toUInt()
    if (sectionCount > maxSections) return null

    var found = false
    var resOffset = 0
    var resSize = 0
    for (i in 0 until sectionCount.toInt()) {
        val entryAt = kHeaderSize + i * kSectionEntrySize
        val kindU = readLeU32(kimgBytes, entryAt)
        val secFlags = readLeU32(kimgBytes, entryAt + 4)
        if (secFlags != 0u) return null
        val offset = readLeU64(kimgBytes, entryAt + 8)
        val size = readLeU64(kimgBytes, entryAt + 16)
        if (offset > kimgBytes.size.toULong() || size > kimgBytes.size.toULong() - offset) return null
        if (kindU == SectionKind.Resources.id().toUInt()) {
            if (found) return null
            if (offset > 2147483647uL || size > 2147483647uL) return null
            found = true
            resOffset = offset.toInt()
            resSize = size.toInt()
        }
    }
    if (!found) return ArrayList<ImgResource>()
    val slice = copyOfRange(kimgBytes, resOffset, resOffset + resSize)
    return decodeResourcesSection(slice)
}
