// The Functions section (image.cpp functions_section): each function's
// declaration (name, return type, parameters, type parameters, captures,
// registers, string literals, native binding, meta) followed by its side tables
// and instruction blocks.
//
// The side tables and block bytes come from FunctionBuilder; they are written
// here in the image's order, which is also when the string and type pools are
// filled for them.

import kit.core.*

fun functionsSection(m: IrModule, tables: Tables): ImmutableArray<UByte> {
    val sink = ByteSink()
    sink.u32(m.functions.size().toUInt())
    for (fn in m.functions) {
        val b = FunctionBuilder(fn, m, tables)

        sink.u32(tables.str(fn.name))
        sink.u32(tables.type(fn.ret, fn.typeParams))
        sink.u32(fn.params.size().toUInt())
        sink.u8(fn.bindingKind.flags or (if (fn.fallible) 2 else 0))
        var thisParams = 0
        for (tp in fn.typeParams) if (tp.isThis) thisParams = thisParams + 1
        sink.u16(thisParams)
        writeTypeParams(sink, tables, fn.typeParams)
        writeTypes(sink, tables, fn.captures, fn.typeParams)

        sink.u32(b.registers.size().toUInt())
        for (r in b.registers) {
            sink.u32(tables.str(r.name))
            sink.u32(tables.type(r.type, fn.typeParams))
        }

        // The string literals of const.str/trap, in first-use order.
        sink.u32(b.strings.size().toUInt())
        for (s in b.strings) sink.u32(tables.str(s))
        sink.u32(tables.str(fn.bindingName))
        writeMeta(sink, tables, fn.meta)

        // Call sites: the shared reference, the argument registers, the type
        // arguments.
        sink.u32(b.calls.size().toUInt())
        for (c in b.calls) {
            sink.u32(tables.ref(c.callee, c.method, c.sig))
            sink.u32(c.args.size().toUInt())
            for (a in c.args) sink.u16(a)
            writeTypes(sink, tables, c.typeArgs, fn.typeParams)
            writeErrorEdge(sink, c.errReg, c.okBlock, c.errBlock)
        }

        sink.u32(b.members.size().toUInt())
        for (mr in b.members) {
            sink.u32(tables.str(mr.cls))
            sink.u32(tables.str(mr.field))
            writeTypes(sink, tables, mr.args, fn.typeParams)
        }

        sink.u32(b.globals.size().toUInt())
        for (g in b.globals) sink.u32(tables.str(g))

        sink.u32(b.typeOps.size().toUInt())
        for (t in b.typeOps) sink.u32(tables.type(t, fn.typeParams))

        sink.u32(b.consts.size().toUInt())
        for (v in b.consts) sink.u64(v.toULong())

        sink.u32(b.switches.size().toUInt())
        for (sw in b.switches) {
            sink.u16(sw.defaultBlock)
            sink.u32(sw.values.size().toUInt())
            for (k in 0 until sw.values.size()) {
                sink.u32(sw.values[k].toUInt())
                sink.u16(sw.targets[k])
            }
        }

        // The exception handlers, innermost first.
        sink.u32(fn.handlers.size().toUInt())
        for (h in fn.handlers) {
            sink.u16(b.block(h.firstLabel))
            sink.u16(b.block(h.lastLabel) + 1)
            sink.u32(tables.str(h.catchClass))
            sink.u16(b.block(h.handlerLabel))
            sink.u16(b.reg(h.exReg))
        }

        // Each block: label, instruction count, byte length and the bytes.
        sink.u32(b.blocks.size().toUInt())
        for (bl in b.blocks) {
            sink.u32(tables.str(bl.label))
            sink.u32(bl.count.toUInt())
            sink.u32(bl.code.size.toUInt())
            sink.raw(bl.code)
        }
        writeSourcePositions(sink, tables, b.sources, b.marks)
    }
    return sink.toImmutableArray()
}
