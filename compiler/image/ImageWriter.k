// The binary module image (`.kimg`): the bytes the native writer produces for
// the same module (src/image/image.cpp `save`, format version 23, see
// docs/internals/image.md).
//
//   header | section table | Strings Types Classes Functions Globals Structs
//   Modules Refs | checksum
//
// Sections are 8-byte aligned, the pools are filled while the sections are
// written (in the native order: globals, classes, functions, structs, modules)
// and the header carries an FNV-1a checksum over everything with its own field
// zeroed.

// Header (image.h): 8-byte magic, u32 version, u32 flags, u32 section count,
// u32 reserved, u64 checksum.
internal val kFormatVersion: UInt = 23u
internal val kHeaderSize: Int = 32
internal val kSectionEntrySize: Int = 24
internal val kChecksumAt: Int = 24
internal val kFlagPart: UInt = 1u

// Section kinds (image.h, SectionKind); Code (6) is only for executables and
// is not written here.
internal val kSectionStrings: Int = 1
internal val kSectionTypes: Int = 2
internal val kSectionClasses: Int = 3
internal val kSectionFunctions: Int = 4
internal val kSectionGlobals: Int = 5
internal val kSectionCode: Int = 6
internal val kSectionStructs: Int = 7
internal val kSectionModules: Int = 8
internal val kSectionRefs: Int = 9
internal val kLastSection: Int = 9

private class ImageSection(val kind: Int, val data: ImmutableArray<UByte>)

// The encoded image; `part` is a module part (a library), like SaveOptions::part.
fun encodeImage(m: IrModule): ImmutableArray<UByte> = encodeImage(m, false)

fun encodeImagePart(m: IrModule): ImmutableArray<UByte> = encodeImage(m, true)

private fun encodeImage(m: IrModule, part: Boolean): ImmutableArray<UByte> {
    val tables = Tables(!part)
    // The native writer fills the pools while writing the sections, in this
    // order; the section writers below may not change it.
    val globals = globalsSection(m, tables)
    val classes = classesSection(m, tables)
    val functions = functionsSection(m, tables)
    val structs = structsSection(m, tables)
    val modules = modulesSection(m, tables)
    val refs = tables.refsSection()
    val types = tables.typesSection()
    val strings = tables.stringsSection()

    val sections = ArrayList<ImageSection>()
    sections.add(ImageSection(kSectionStrings, strings))
    sections.add(ImageSection(kSectionTypes, types))
    sections.add(ImageSection(kSectionClasses, classes))
    sections.add(ImageSection(kSectionFunctions, functions))
    sections.add(ImageSection(kSectionGlobals, globals))
    sections.add(ImageSection(kSectionStructs, structs))
    sections.add(ImageSection(kSectionModules, modules))
    sections.add(ImageSection(kSectionRefs, refs))

    val sink = ByteSink()
    sink.u8('K'.code)
    sink.u8('I'.code)
    sink.u8('T'.code)
    sink.u8('I'.code)
    sink.u8('M'.code)
    sink.u8('G'.code)
    sink.u8(0)
    sink.u8(0)
    sink.u32(kFormatVersion)
    sink.u32(if (part) kFlagPart else 0u)
    sink.u32(sections.size().toUInt())
    sink.u32(0u)  // reserved
    sink.u64(0uL)  // checksum, patched below

    // The section table: each entry is kind, flags (0), offset and size, and
    // the offsets already account for the 8-byte alignment of every section.
    var offset = kHeaderSize + sections.size() * kSectionEntrySize
    for (sec in sections) {
        offset = ((offset + 7) / 8) * 8
        sink.u32(sec.kind.toUInt())
        sink.u32(0u)
        sink.u64(offset.toULong())
        sink.u64(sec.data.size.toULong())
        offset = offset + sec.data.size
    }
    for (sec in sections) {
        sink.align(8)
        sink.raw(sec.data)
    }

    val checksum = fnv1a64(sink)
    sink.patchU64(kChecksumAt, checksum)
    return sink.toImmutableArray()
}

// 64-bit FNV-1a, the image checksum (image.cpp fnv1a64; offset basis and prime).
private fun fnv1a64(sink: ByteSink): ULong {
    var h = 14695981039346656037uL
    val n = sink.size()
    for (i in 0 until n) {
        h = (h xor sink.byteAt(i).toULong()) * 1099511628211uL
    }
    return h
}
