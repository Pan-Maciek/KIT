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
private val kFormatVersion: UInt = 23u
private val kHeaderSize: Int = 32
private val kSectionEntrySize: Int = 24
private val kChecksumAt: Int = 24
private val kFlagPart: UInt = 1u

// Section kinds (image.h, SectionKind); Code (6) is only for executables and
// is not written here.
private val kSectionStrings: Int = 1
private val kSectionTypes: Int = 2
private val kSectionClasses: Int = 3
private val kSectionFunctions: Int = 4
private val kSectionGlobals: Int = 5
private val kSectionStructs: Int = 7
private val kSectionModules: Int = 8
private val kSectionRefs: Int = 9

private class ImageSection(val kind: Int, val data: ImmutableArray<UByte>)

// Globals and modules have no generic types.
private val kNoTypeParams: ArrayList<IrTypeParam> = ArrayList<IrTypeParam>()

// The encoded image; `part` is a module part (a library), like SaveOptions::part.
fun encodeImage(m: IrModule): ImmutableArray<UByte> = encodeImage(m, false)

fun encodeImagePart(m: IrModule): ImmutableArray<UByte> = encodeImage(m, true)

private fun encodeImage(m: IrModule, part: Boolean): ImmutableArray<UByte> {
    val tables = Tables()
    // The native writer fills the pools while writing the sections, in this
    // order; the section bytes below may not change that order.
    val globals = globalsSection(m, tables)
    val classes = classesSection(m)
    val functions = functionsSection(m)
    val structs = structsSection(m)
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

    val checksum = fnv1a64(sink.toImmutableArray())
    sink.patchU64(kChecksumAt, checksum)
    return sink.toImmutableArray()
}

// The Globals section: count, each `{str name, type, str init, meta}`, then
// the entry function name ("" for `main`). `init` is the lazy initializer's
// call reference, "" for none.
private fun globalsSection(m: IrModule, tables: Tables): ImmutableArray<UByte> {
    val sink = ByteSink()
    sink.u32(m.globals.size().toUInt())
    for (g in m.globals) {
        sink.u32(tables.str(g.name))
        sink.u32(tables.type(g.type, kNoTypeParams))
        val init = g.init
        sink.u32(tables.str(if (init == null) "" else init.render()))
        writeMeta(sink, tables, g.meta)
    }
    val entry = m.entry
    sink.u32(tables.str(if (entry == null) "" else entry.render()))
    return sink.toImmutableArray()
}

// The Modules section: count, each `{str name, str version, u8 implicit,
// u32 dependency count, str dependency...}`.
private fun modulesSection(m: IrModule, tables: Tables): ImmutableArray<UByte> {
    val sink = ByteSink()
    sink.u32(m.modules.size().toUInt())
    for (d in m.modules) {
        sink.u32(tables.str(d.name))
        sink.u32(tables.str(d.version))
        sink.u8(if (d.implicit) 1 else 0)
        sink.u32(d.deps.size().toUInt())
        for (dep in d.deps) sink.u32(tables.str(dep))
    }
    return sink.toImmutableArray()
}

// The class, function and struct sections are written by step 5. Until then
// the encoder takes a module without them, which still checks the header,
// the pool sections and the checksum against the native writer.
private fun classesSection(m: IrModule): ImmutableArray<UByte> {
    if (!m.classes.isEmpty()) panic("image encoder: the Classes section is not written yet")
    return emptySection()
}

private fun functionsSection(m: IrModule): ImmutableArray<UByte> {
    if (!m.functions.isEmpty()) panic("image encoder: the Functions section is not written yet")
    return emptySection()
}

private fun structsSection(m: IrModule): ImmutableArray<UByte> {
    if (!m.structs.isEmpty()) panic("image encoder: the Structs section is not written yet")
    return emptySection()
}

private fun emptySection(): ImmutableArray<UByte> {
    val sink = ByteSink()
    sink.u32(0u)
    return sink.toImmutableArray()
}

// A declaration's meta byte: visibility in bits 0-1, the generated kind in
// bits 2-6, bit 7 when an owner/provenance string follows (image.cpp write_meta).
private fun writeMeta(sink: ByteSink, tables: Tables, meta: IrMeta) {
    val hasText = !meta.owner.isEmpty() || !meta.file.isEmpty()
    var flags = visibilityCode(meta.visibility) or (generatedCode(meta.kind) shl 2)
    if (hasText) flags = flags or 0x80
    sink.u8(flags)
    if (!hasText) return
    sink.u32(tables.str(meta.owner))
    sink.u32(tables.str(meta.file))
}

private fun visibilityCode(visibility: String): Int = when (visibility) {
    "public" -> 0
    "internal" -> 1
    "private" -> 2
    else -> panic("image encoder: unknown visibility '$visibility'")
}

// GeneratedKind order (src/ir/ir.h); "" is a source declaration.
private fun generatedCode(kind: String): Int = when (kind) {
    "" -> 0
    "tuple" -> 1
    "cell" -> 2
    "lambda" -> 3
    "structBox" -> 4
    "structMethod" -> 5
    "structEquals" -> 6
    "structHash" -> 7
    "equalityDispatch" -> 8
    "globalInit" -> 9
    else -> panic("image encoder: unknown generated kind '$kind'")
}

// 64-bit FNV-1a, the image checksum (image.cpp fnv1a64; offset basis and prime).
private fun fnv1a64(bytes: ReadOnlyArray<UByte>): ULong {
    var h = 14695981039346656037uL
    for (i in 0 until bytes.size) {
        h = (h xor bytes[i].toULong()) * 1099511628211uL
    }
    return h
}
