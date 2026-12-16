// The Globals section (image.cpp globals_section): each module global
// `{str name, type, str init, meta}`, then the entry function name ("" for
// `main`). `init` is the lazy initializer's call reference, "" for none.

import kit.core.*

fun globalsSection(m: IrModule, tables: Tables): ImmutableArray<UByte> {
    val sink = ByteSink()
    sink.u32(m.globals.size().toUInt())
    for (g in m.globals) {
        sink.u32(tables.str(g.name))
        sink.u32(tables.type(g.type, kNoTypeParams))
        sink.u32(tables.str(imageFnRefOrEmpty(m, tables, g.init)))
        writeMeta(sink, tables, g.meta)
    }
    val entry = m.entry
    sink.u32(tables.str(if (entry == null) "" else entry.render()))
    return sink.toImmutableArray()
}
