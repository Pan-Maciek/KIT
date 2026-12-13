// The Functions section (image.cpp functions_section), declaration part: each
// function `{name, ret, num_params, flags, num_this_tparams, type parameters,
// captures, registers, string literals, native binding, meta}` and then its
// side tables and instruction blocks.
//
// The side tables (calls, members, globals, type ops, constants, switches) and
// the blocks are collected from the instructions, which is step 6. Until then a
// function must have no body; a module part's extern functions do not.

fun functionsSection(m: IrModule, tables: Tables): ImmutableArray<UByte> {
    val sink = ByteSink()
    sink.u32(m.functions.size().toUInt())
    for (fn in m.functions) {
        if (!fn.blocks.isEmpty() || !fn.entryPrefix.isEmpty())
            panic("image encoder: function bodies are not written yet (step 6)")

        sink.u32(tables.str(fn.name))
        sink.u32(tables.type(fn.ret, fn.typeParams))
        sink.u32(fn.params.size().toUInt())
        sink.u8(if (fn.isExtern) 1 else 0)
        var thisParams = 0
        for (tp in fn.typeParams) if (tp.isThis) thisParams = thisParams + 1
        sink.u16(thisParams)
        writeTypeParams(sink, tables, fn.typeParams)
        writeTypes(sink, tables, fn.captures, fn.typeParams)

        val regs = irFunctionRegs(fn)
        sink.u32(regs.size().toUInt())
        for (r in regs) {
            sink.u32(tables.str(r.name))
            sink.u32(tables.type(r.type, fn.typeParams))
        }

        // String literals come from const.str/trap instructions (step 6).
        sink.u32(0u)
        sink.u32(tables.str(fn.native))
        writeMeta(sink, tables, fn.meta)

        // The side tables and blocks, all empty until step 6.
        sink.u32(0u)  // calls
        sink.u32(0u)  // members
        sink.u32(0u)  // globals
        sink.u32(0u)  // type ops
        sink.u32(0u)  // constants
        sink.u32(0u)  // switches
        sink.u32(0u)  // blocks
    }
    return sink.toImmutableArray()
}
