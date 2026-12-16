// The Modules section (image.cpp modules_section): the modules that
// contributed declarations, each `{str name, str version, u8 implicit,
// u32 dependency count, str dependency...}`.

import kit.core.*

fun modulesSection(m: IrModule, tables: Tables): ImmutableArray<UByte> {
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
