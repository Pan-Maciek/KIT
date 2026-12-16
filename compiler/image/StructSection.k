// The Structs section (image.cpp structs_section): each struct
// `{str name, u32 size, u32 align, str equals, str hash, fields, meta}` with
// fields `{str name, type, u32 offset, meta}`, then the type parameters (version 26).
// `equals` and `hash` are the custom functions' call references, "" for the field-wise
// defaults. A generic struct has size, alignment and offsets 0.

import kit.core.*

fun structsSection(m: IrModule, tables: Tables): ImmutableArray<UByte> {
    val sink = ByteSink()
    sink.u32(m.structs.size().toUInt())
    for (s in m.structs) {
        sink.u32(tables.str(s.name))
        sink.u32(s.size.toUInt())
        sink.u32(s.align.toUInt())
        sink.u32(tables.str(imageFnRefOrEmpty(m, tables, s.equals)))
        sink.u32(tables.str(imageFnRefOrEmpty(m, tables, s.hash)))
        sink.u32(s.fields.size().toUInt())
        for (f in s.fields) {
            sink.u32(tables.str(f.name))
            sink.u32(tables.type(f.type, s.typeParams))
            sink.u32(f.offset.toUInt())
            writeMeta(sink, tables, f.meta)
        }
        writeMeta(sink, tables, s.meta)
        writeTypeParams(sink, tables, s.typeParams)
    }
    return sink.toImmutableArray()
}
