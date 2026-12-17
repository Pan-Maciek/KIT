// Binary module image writer, the source of truth for the `.kimg` encoding. See
// docs/internals/image.md; src/image/image.cpp only reads images.
//
//   header | section table | Strings Types Classes Functions Globals Structs
//   Modules Refs | checksum
//
// Sections are 8-byte aligned, the pools are filled while the sections are
// written (in this order: globals, classes, functions, structs, modules)
// and the header carries an FNV-1a checksum over everything with its own field
// zeroed.

// Header (image.h): 8-byte magic, u32 version, u32 flags, u32 section count,
// u32 reserved, u64 checksum.

import kit.collection.*

import kit.core.*

// Source positions added in version 32. Reserve version 1 for the stable format.
internal val kFormatVersion: UInt = 32u
internal val kHeaderSize: Int = 32
internal val kSectionEntrySize: Int = 24
internal val kChecksumAt: Int = 24
internal val kFlagPart: UInt = 1u

// image.h SectionKind, in order. Code is only for executables; Resources is
// optional and the loader skips it.
internal enum class SectionKind {
    Strings, Types, Classes, Functions, Globals, Code, Structs, Modules, Refs, Resources;

    // The number in the section table.
    fun id(): Int = ordinal + 1
}

private class ImageSection(val kind: SectionKind, val data: ReadOnlyArray<UByte>)

// The encoded image; `part` is a module part (a library), like SaveOptions::part.
fun encodeImage(m: IrModule): ImmutableArray<UByte> = encodeImage(m, false, null, null)

fun encodeImagePart(m: IrModule): ImmutableArray<UByte> = encodeImage(m, true, null, null)

fun encodeImage(m: IrModule, code: ReadOnlyArray<UByte>?): ImmutableArray<UByte> =
    encodeImage(m, false, code, null)

fun encodeImage(
    m: IrModule,
    code: ReadOnlyArray<UByte>?,
    resources: ArrayList<ImgResource>?
): ImmutableArray<UByte> = encodeImage(m, false, code, resources)

fun encodeImage(img: ImgImage): ImmutableArray<UByte> = encodeImage(img, false, null, null)

fun encodeImagePart(img: ImgImage): ImmutableArray<UByte> = encodeImage(img, true, null, null)

fun encodeImage(img: ImgImage, part: Boolean, code: ReadOnlyArray<UByte>?): ImmutableArray<UByte> =
    encodeImage(img, part, code, null)

fun encodeImage(
    img: ImgImage,
    part: Boolean,
    code: ReadOnlyArray<UByte>?,
    resources: ArrayList<ImgResource>?
): ImmutableArray<UByte> {
    val tables = Tables(!part)
    val globals = imgGlobalsSection(img, tables)
    val classes = imgClassesSection(img, tables)
    val functions = imgFunctionsSection(img, tables)
    val structs = imgStructsSection(img, tables)
    val modules = imgModulesSection(img, tables)
    val refs = tables.refsSection()
    val types = tables.typesSection()
    val strings = tables.stringsSection()
    return assembleImage(part, strings, types, classes, functions, globals, structs, modules, refs, code, resources)
}

private fun encodeImage(
    m: IrModule,
    part: Boolean,
    code: ReadOnlyArray<UByte>?,
    resources: ArrayList<ImgResource>?
): ImmutableArray<UByte> {
    val tables = Tables(!part)
    // The pools are filled while the sections are written, in this order, so
    // the section writers below may not change it (docs/internals/image.md).
    val globals = globalsSection(m, tables)
    val classes = classesSection(m, tables)
    val functions = functionsSection(m, tables)
    val structs = structsSection(m, tables)
    val modules = modulesSection(m, tables)
    val refs = tables.refsSection()
    val types = tables.typesSection()
    val strings = tables.stringsSection()
    return assembleImage(part, strings, types, classes, functions, globals, structs, modules, refs, code, resources)
}

private fun assembleImage(
    part: Boolean,
    strings: ImmutableArray<UByte>,
    types: ImmutableArray<UByte>,
    classes: ImmutableArray<UByte>,
    functions: ImmutableArray<UByte>,
    globals: ImmutableArray<UByte>,
    structs: ImmutableArray<UByte>,
    modules: ImmutableArray<UByte>,
    refs: ImmutableArray<UByte>,
    code: ReadOnlyArray<UByte>?,
    resources: ArrayList<ImgResource>?
): ImmutableArray<UByte> {
    val sections = ArrayList<ImageSection>()
    sections.add(ImageSection(SectionKind.Strings, strings))
    sections.add(ImageSection(SectionKind.Types, types))
    sections.add(ImageSection(SectionKind.Classes, classes))
    sections.add(ImageSection(SectionKind.Functions, functions))
    sections.add(ImageSection(SectionKind.Globals, globals))
    sections.add(ImageSection(SectionKind.Structs, structs))
    sections.add(ImageSection(SectionKind.Modules, modules))
    sections.add(ImageSection(SectionKind.Refs, refs))
    if (code != null && code.size > 0) sections.add(ImageSection(SectionKind.Code, code))
    if (resources != null && !resources.isEmpty()) {
        sections.add(ImageSection(SectionKind.Resources, encodeResourcesSection(resources)))
    }

    val sink = ByteSink()
    sink.raw("KITIMG")
    sink.u16(0)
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
        sink.u32(sec.kind.id().toUInt())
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

private fun imgGlobalsSection(img: ImgImage, tables: Tables): ImmutableArray<UByte> {
    val sink = ByteSink()
    sink.u32(img.globals.size().toUInt())
    for (g in img.globals) {
        sink.u32(tables.str(g.name))
        sink.u32(tables.type(g.type, kNoTypeParams))
        sink.u32(tables.str(g.init))
        writeMeta(sink, tables, g.meta)
    }
    sink.u32(tables.str(img.entry))
    return sink.toImmutableArray()
}

private fun imgClassesSection(img: ImgImage, tables: Tables): ImmutableArray<UByte> {
    val sink = ByteSink()
    sink.u32(img.classes.size().toUInt())
    for (c in img.classes) {
        sink.u32(tables.str(c.name))
        var flags = 0
        if (c.isInterface) flags = flags or 1
        else if (c.isAbstract) flags = flags or 2
        val boxOf = c.boxOf
        if (boxOf != null) flags = flags or 4
        if (c.immortalCount > 0) flags = flags or 8
        sink.u8(flags)

        sink.u32(tables.str(c.parent))
        sink.u32(c.superInterfaces.size().toUInt())
        for (si in c.superInterfaces) sink.u32(tables.str(si))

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
            sink.u32(tables.str(v.impl))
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
            sink.u32(tables.str(ov.sig))
            sink.u32(tables.str(ov.impl))
        }

        sink.u32(c.ifaceImpls.size().toUInt())
        for (ii in c.ifaceImpls) {
            sink.u32(tables.str(ii.iface))
            writeTypes(sink, tables, ii.ifaceArgs, c.typeParams)
            sink.u32(ii.entries.size().toUInt())
            for (e in ii.entries) {
                sink.u32(tables.str(e.name))
                sink.u32(tables.str(e.sig))
                sink.u32(tables.str(e.impl))
            }
        }

        writeTypeParams(sink, tables, c.typeParams)
        writeTypes(sink, tables, c.parentArgs, c.typeParams)
        sink.u32(c.superInterfaceArgs.size().toUInt())
        for (sa in c.superInterfaceArgs) writeTypes(sink, tables, sa, c.typeParams)
        writeMeta(sink, tables, c.meta)
        if (boxOf != null) {  // as classesSection writes it
            sink.u32(tables.type(boxOf, c.typeParams))
            sink.u32(tables.str(c.boxField))
        }
        if (c.immortalCount > 0) {
            sink.u32(c.immortalCount.toUInt())
            sink.u32(tables.str(c.immortalInit))
        }
    }
    return sink.toImmutableArray()
}

private fun imgStructsSection(img: ImgImage, tables: Tables): ImmutableArray<UByte> {
    val sink = ByteSink()
    sink.u32(img.structs.size().toUInt())
    for (s in img.structs) {
        sink.u32(tables.str(s.name))
        sink.u32(s.size)
        sink.u32(s.align)
        sink.u32(tables.str(s.equalsFn))
        sink.u32(tables.str(s.hashFn))
        sink.u32(s.fields.size().toUInt())
        for (f in s.fields) {
            sink.u32(tables.str(f.name))
            sink.u32(tables.type(f.type, s.typeParams))
            sink.u32(f.offset)
            writeMeta(sink, tables, f.meta)
        }
        writeMeta(sink, tables, s.meta)
        writeTypeParams(sink, tables, s.typeParams)
    }
    return sink.toImmutableArray()
}

private fun imgModulesSection(img: ImgImage, tables: Tables): ImmutableArray<UByte> {
    val sink = ByteSink()
    sink.u32(img.modules.size().toUInt())
    for (d in img.modules) {
        sink.u32(tables.str(d.name))
        sink.u32(tables.str(d.version))
        sink.u8(if (d.implicit) 1 else 0)
        sink.u32(d.deps.size().toUInt())
        for (dep in d.deps) sink.u32(tables.str(dep))
    }
    return sink.toImmutableArray()
}

private fun imgFunctionsSection(img: ImgImage, tables: Tables): ImmutableArray<UByte> {
    val sink = ByteSink()
    sink.u32(img.functions.size().toUInt())
    for (fn in img.functions) {
        sink.u32(tables.str(fn.name))
        sink.u32(tables.type(fn.ret, fn.typeParams))
        sink.u32(fn.numParams.toUInt())
        sink.u8(fn.bindingKind.flags or (if (fn.fallible) 2 else 0))
        sink.u16(fn.numThisTparams)
        writeTypeParams(sink, tables, fn.typeParams)
        writeTypes(sink, tables, fn.captures, fn.typeParams)

        sink.u32(fn.regs.size().toUInt())
        for (r in fn.regs) {
            sink.u32(tables.str(r.name))
            sink.u32(tables.type(r.type, fn.typeParams))
        }

        sink.u32(fn.strings.size().toUInt())
        for (s in fn.strings) sink.u32(tables.str(s))
        sink.u32(tables.str(fn.bindingName))
        writeMeta(sink, tables, fn.meta)

        sink.u32(fn.calls.size().toUInt())
        for (c in fn.calls) {
            sink.u32(tables.ref(c.callee, c.method, c.sig))
            sink.u32(c.args.size().toUInt())
            for (a in c.args) sink.u16(a)
            writeTypes(sink, tables, c.typeArgs, fn.typeParams)
            writeErrorEdge(sink, c.errReg, c.okBlock, c.errBlock)
        }

        sink.u32(fn.members.size().toUInt())
        for (mr in fn.members) {
            sink.u32(tables.str(mr.cls))
            sink.u32(tables.str(mr.field))
            writeTypes(sink, tables, mr.typeArgs, fn.typeParams)
        }

        sink.u32(fn.globals.size().toUInt())
        for (g in fn.globals) sink.u32(tables.str(g))

        sink.u32(fn.typeOps.size().toUInt())
        for (t in fn.typeOps) sink.u32(tables.type(t, fn.typeParams))

        sink.u32(fn.consts.size().toUInt())
        for (v in fn.consts) sink.u64(v.toULong())

        sink.u32(fn.switches.size().toUInt())
        for (sw in fn.switches) {
            sink.u16(sw.defaultBlock)
            sink.u32(sw.cases.size().toUInt())
            for (c in sw.cases) {
                sink.u32(c.value.toUInt())
                sink.u16(c.target)
            }
        }

        sink.u32(fn.handlers.size().toUInt())
        for (h in fn.handlers) {
            sink.u16(h.startBlock)
            sink.u16(h.endBlock)
            sink.u32(tables.str(h.catchClass))
            sink.u16(h.handlerBlock)
            sink.u16(h.exReg)
        }

        sink.u32(fn.blocks.size().toUInt())
        val marks = ArrayList<ImgMark>()
        var start = 0
        for (bl in fn.blocks) {
            for (m in bl.marks) marks.add(ImgMark(start + m.instr, m.file, m.line, m.column))
            start += bl.instrs.size()
            val code = ByteSink()
            for (ins in bl.instrs) writeImgInstr(code, ins)
            val codeBytes = code.toImmutableArray()
            sink.u32(tables.str(bl.label))
            sink.u32(bl.instrs.size().toUInt())
            sink.u32(codeBytes.size.toUInt())
            sink.raw(codeBytes)
        }
        writeSourcePositions(sink, tables, fn.sources, marks)
    }
    return sink.toImmutableArray()
}

private fun writeImgReg(sink: ByteSink, index: Int) {
    sink.uvarint((index + 1).toUInt())
}

private fun writeImgInstr(sink: ByteSink, i: ImgInstr) {
    sink.u8(i.op.ordinal or (if (i.mod != TypeKind.Void) 0x80 else 0))
    if (i.mod != TypeKind.Void) sink.u8(i.mod.ordinal)
    val shape = i.info.shape
    when (shape) {
        Shape.Const -> {
            writeImgReg(sink, i.dst)
            if (i.op != Opcode.ConstNull && i.op != Opcode.Default && i.op != Opcode.OptNone) {
                if (usesConstPool(i.info, false)) sink.uvarint(i.imm.toUInt())
                else sink.svarint(i.imm)
            }
        }
        Shape.Mov, Shape.Unary -> {
            writeImgReg(sink, i.dst)
            writeImgReg(sink, i.a)
        }
        Shape.Binary -> {
            writeImgReg(sink, i.dst)
            writeImgReg(sink, i.a)
            if (!i.immB) {
                writeImgReg(sink, i.b)
            } else {
                sink.uvarint(0u)
                if (usesConstPool(i.info, true)) sink.uvarint(i.imm.toUInt())
                else sink.svarint(i.imm)
            }
        }
        Shape.Store -> {
            writeImgReg(sink, i.a)
            if (!i.immB) {
                writeImgReg(sink, i.b)
            } else {
                sink.uvarint(0u)
                if (usesConstPool(i.info, true)) sink.uvarint(i.imm.toUInt())
                else sink.svarint(i.imm)
            }
            writeImgReg(sink, i.c)
        }
        Shape.Call, Shape.ClosureNew -> {
            writeImgReg(sink, i.dst)
            sink.uvarint(i.imm.toUInt())
        }
        Shape.Jmp -> {
            sink.uvarint(i.b.toUInt())
        }
        Shape.Br -> {
            writeImgReg(sink, i.a)
            sink.uvarint(i.b.toUInt())
            sink.uvarint(i.c.toUInt())
        }
        Shape.Switch -> {
            writeImgReg(sink, i.a)
            sink.uvarint(i.imm.toUInt())
        }
        Shape.Ret -> {
            writeImgReg(sink, i.a)
        }
        Shape.Trap -> {
            sink.uvarint(i.imm.toUInt())
        }
        Shape.ConstStr, Shape.New, Shape.GlobalLoad -> {
            writeImgReg(sink, i.dst)
            sink.uvarint(i.imm.toUInt())
            if (i.op == Opcode.ConstObj) sink.uvarint(i.a.toUInt())  // the instance index
        }
        Shape.FieldLoad, Shape.TypeOp, Shape.ClosureCap, Shape.ClosureCall -> {
            writeImgReg(sink, i.dst)
            writeImgReg(sink, i.a)
            sink.uvarint(i.imm.toUInt())
        }
        Shape.FieldStore -> {
            writeImgReg(sink, i.a)
            sink.uvarint(i.imm.toUInt())
            writeImgReg(sink, i.c)
        }
        Shape.GlobalStore -> {
            writeImgReg(sink, i.a)
            sink.uvarint(i.imm.toUInt())
        }
        Shape.Effect -> {
            writeImgReg(sink, i.a)
        }
        Shape.RefStore -> {
            writeImgReg(sink, i.a)
            writeImgReg(sink, i.c)
        }
    }
}

// 64-bit FNV-1a, the image checksum (offset basis and prime; docs/internals/image.md).
private fun fnv1a64(sink: ByteSink): ULong {
    var h = 14695981039346656037uL
    val n = sink.size()
    for (i in 0 until n) {
        h = (h xor sink.byteAt(i).toULong()) * 1099511628211uL
    }
    return h
}
