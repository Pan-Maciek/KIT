// The Classes section (image.cpp classes_section). A class or interface is
// written as `{name, flags, parent, super interfaces, fields, virtual
// declarations, overrides, interface implementations, type parameters, parent
// arguments, per-super-interface arguments, meta}`.
//
// Parent and super-interface *names* are the base names without arguments; the
// arguments follow in their own type lists. The typed model keeps them in the
// qualified names (`Base<i32>`), which is exactly why step 1 typed them.

fun classesSection(m: IrModule, tables: Tables): ImmutableArray<UByte> {
    val sink = ByteSink()
    sink.u32(m.classes.size().toUInt())
    for (c in m.classes) {
        sink.u32(tables.str(c.name))
        var flags = 0
        if (c.isInterface) flags = flags or 1
        if (c.isAbstract) flags = flags or 2
        sink.u8(flags)

        val parent = c.parent
        sink.u32(tables.str(if (parent == null) "" else parent.base))
        sink.u32(c.superInterfaces.size().toUInt())
        for (si in c.superInterfaces) sink.u32(tables.str(si.base))

        sink.u32(c.fields.size().toUInt())
        for (f in c.fields) {
            sink.u32(tables.str(f.name))
            sink.u32(tables.type(f.type, c.typeParams))
            sink.u8(if (f.readonly) 1 else 0)
            writeMeta(sink, tables, f.meta)
        }

        sink.u32(c.vdecls.size().toUInt())
        for (v in c.vdecls) {
            sink.u32(tables.str(v.name))
            val impl = v.impl
            sink.u32(tables.str(if (impl == null) "" else impl.render()))
            sink.u32(tables.type(v.ret, c.typeParams))
            sink.u32(v.params.size().toUInt())
            for (p in v.params) sink.u32(tables.type(p, c.typeParams))
            writeMeta(sink, tables, v.meta)
        }

        sink.u32(c.overrides.size().toUInt())
        for (ov in c.overrides) {
            sink.u32(tables.str(ov.cls))
            sink.u32(tables.str(ov.name))
            sink.u32(tables.str(ov.sig.render()))
            val impl = ov.impl
            sink.u32(tables.str(if (impl == null) "" else impl.render()))
        }

        sink.u32(c.ifaceImpls.size().toUInt())
        for (ii in c.ifaceImpls) {
            sink.u32(tables.str(ii.iface.base))
            writeTypes(sink, tables, ii.iface.args, c.typeParams)
            sink.u32(ii.entries.size().toUInt())
            for (e in ii.entries) {
                sink.u32(tables.str(e.name))
                sink.u32(tables.str(e.sig.render()))
                val impl = e.impl
                sink.u32(tables.str(if (impl == null) "" else impl.render()))
            }
        }

        writeTypeParams(sink, tables, c.typeParams)
        if (parent == null) writeTypes(sink, tables, kNoTypes, c.typeParams)
        else writeTypes(sink, tables, parent.args, c.typeParams)
        // One argument list per super interface (the model keeps the arguments
        // on the interface's qualified name).
        sink.u32(c.superInterfaces.size().toUInt())
        for (si in c.superInterfaces) writeTypes(sink, tables, si.args, c.typeParams)
        writeMeta(sink, tables, c.meta)
    }
    return sink.toImmutableArray()
}

// An empty type-argument list (a parent or interface without arguments).
private val kNoTypes: ArrayList<IrType> = ArrayList<IrType>()
