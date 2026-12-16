// The Classes section (image.cpp classes_section). A class or interface is
// written as `{name, flags, parent, super interfaces, fields, virtual
// declarations, overrides, interface implementations, type parameters, parent
// arguments, per-super-interface arguments, meta}`, then for a box (flag 4)
// `{type boxed, str field}`, then for an immortal class (flag 8) `{u32 count, str init}`.
//
// Parent and super-interface *names* are the base names without arguments; the
// arguments follow in their own type lists. The typed model keeps them in the
// qualified names (`Base<i32>`), which is exactly why step 1 typed them.

import kit.core.*

fun classesSection(m: IrModule, tables: Tables): ImmutableArray<UByte> {
    val sink = ByteSink()
    sink.u32(m.classes.size().toUInt())
    for (c in m.classes) {
        sink.u32(tables.str(c.name))
        var flags = 0
        if (c.isInterface) flags = flags or 1
        else if (c.isAbstract) flags = flags or 2
        val boxOf = c.boxOf
        if (boxOf != null) flags = flags or 4
        if (c.immortalCount > 0) flags = flags or 8
        sink.u8(flags)

        val parent = c.parent
        sink.u32(tables.str(if (parent == null) "" else parent.base))
        sink.u32(c.superInterfaces.size().toUInt())
        for (si in c.superInterfaces) sink.u32(tables.str(si.base))

        sink.u32(c.fields.size().toUInt())
        for (f in c.fields) {
            sink.u32(tables.str(f.name))
            sink.u32(tables.type(f.type, c.typeParams))
            sink.u8((if (f.readonly) 1 else 0) or (if (f.inlineArray) 2 else 0))
            writeMeta(sink, tables, f.meta)
        }

        sink.u32(c.vdecls.size().toUInt())
        for (v in c.vdecls) {
            sink.u32(tables.str(v.name))
            sink.u32(tables.str(imageFnRefOrEmpty(m, tables, v.impl)))
            val scope = vmethodScope(c.typeParams, v.typeParams)
            sink.u32(tables.type(v.ret, scope))
            writeTypes(sink, tables, v.params, scope)
            writeVMethodTypeParams(sink, tables, c.typeParams, v.typeParams)
            writeMeta(sink, tables, v.meta)
            sink.u8(if (v.fallible) 1 else 0)
        }

        sink.u32(c.overrides.size().toUInt())
        for (ov in c.overrides) {
            sink.u32(tables.str(ov.cls))
            sink.u32(tables.str(ov.name))
            sink.u32(tables.str(imageDeclSig(m, tables, ov.cls, ov.name, ov.sig)))
            sink.u32(tables.str(imageFnRefOrEmpty(m, tables, ov.impl)))
        }

        sink.u32(c.ifaceImpls.size().toUInt())
        for (ii in c.ifaceImpls) {
            sink.u32(tables.str(ii.iface.base))
            writeTypes(sink, tables, ii.iface.args, c.typeParams)
            sink.u32(ii.entries.size().toUInt())
            for (e in ii.entries) {
                sink.u32(tables.str(e.name))
                sink.u32(tables.str(imageDeclSig(m, tables, ii.iface.base, e.name, e.sig)))
                sink.u32(tables.str(imageFnRefOrEmpty(m, tables, e.impl)))
            }
        }

        writeTypeParams(sink, tables, c.typeParams)
        if (parent == null) sink.u32(0u)
        else writeTypes(sink, tables, parent.args, c.typeParams)
        // One argument list per super interface (the model keeps the arguments
        // on the interface's qualified name).
        sink.u32(c.superInterfaces.size().toUInt())
        for (si in c.superInterfaces) writeTypes(sink, tables, si.args, c.typeParams)
        writeMeta(sink, tables, c.meta)
        if (boxOf != null) {  // flag 4: the value it boxes and the field holding it
            sink.u32(tables.type(boxOf, c.typeParams))
            sink.u32(tables.str(c.boxField))
        }
        if (c.immortalCount > 0) {  // flag 8: an immortal class
            sink.u32(c.immortalCount.toUInt())
            sink.u32(tables.str(imageFnRefOrEmpty(m, tables, c.immortalInit)))
        }
    }
    return sink.toImmutableArray()
}
