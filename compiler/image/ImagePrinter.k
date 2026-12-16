// `javap`-style printer for decoded `.kimg` images (`ImgImage` from
// `ImageReader.k`), plus `.kir` instruction rendering (`renderImgInstr`) that
// matches `src/ir/printer.cpp` `print_instr`.

import kit.collection.*
import kit.core.*

class ImagePrintOptions(
    val code: Boolean,
    val verbose: Boolean,
    val summaryOnly: Boolean,
    val filter: String
)

fun defaultImagePrintOptions(): ImagePrintOptions = ImagePrintOptions(true, true, false, "")

internal fun sectionKindName(id: Int): String =
    if (id in 1..SectionKind.entries.size) SectionKind.entries[id - 1].name else "Kind($id)"

private fun hexDigits(): String = "0123456789abcdef"

private fun hexByte(b: Int): String {
    val d = hexDigits()
    return d.substring((b shr 4) and 15, ((b shr 4) and 15) + 1) + d.substring(b and 15, (b and 15) + 1)
}

private fun hexU64(v: ULong): String {
    val sb = StringBuilder()
    sb.append("0x")
    var shift = 60
    while (shift >= 0) {
        val nib = ((v shr shift) and 15uL).toInt()
        sb.append(hexDigits().substring(nib, nib + 1))
        shift = shift - 4
    }
    return sb.toString()
}

// Mirrors `encode_string_literal` in `src/ir/string_literal.cpp`.
fun encodeIrStringLiteral(s: String): String {
    val sb = StringBuilder()
    sb.append('"')
    for (i in 0 until s.length) {
        val u = s.byteAt(i).toInt()
        if (u == 34) {
            sb.append("\\\"")
        } else if (u == 92) {
            sb.append("\\\\")
        } else if (u == 10) {
            sb.append("\\n")
        } else if (u == 9) {
            sb.append("\\t")
        } else if (u < 32 || u == 127) {
            sb.append("\\x")
            sb.append(hexByte(u))
        } else {
            sb.appendByte(u.toUByte())
        }
    }
    sb.append('"')
    return sb.toString()
}

private fun formatImgTypeArgs(args: ArrayList<IrType>): String {
    if (args.isEmpty()) return ""
    val sb = StringBuilder()
    sb.append('<')
    for (i in 0 until args.size()) {
        if (i > 0) sb.append(", ")
        sb.append(imgUnwrapRef(args[i]).render())
    }
    sb.append('>')
    return sb.toString()
}

private fun formatImgTypeParams(tps: ArrayList<IrTypeParam>): String {
    if (tps.isEmpty()) return ""
    val sb = StringBuilder()
    sb.append('<')
    for (i in 0 until tps.size()) {
        if (i > 0) sb.append(", ")
        val tp = tps[i]
        if (tp.isThis) sb.append("this ")
        sb.append('#')
        sb.append(tp.name)
        val b = tp.bound
        if (b != null) {
            sb.append(": ")
            sb.append(b.render())
        }
    }
    sb.append('>')
    return sb.toString()
}

private fun regName(fn: ImgFunction, r: Int): String {
    if (r in 0..<fn.regs.size()) return "%${fn.regs[r].name}"
    return "%?$r"
}

private fun blockName(fn: ImgFunction, b: Int): String {
    if (b in 0..<fn.blocks.size()) return fn.blocks[b].label
    return "?$b"
}

private fun immText(kind: TypeKind, v: Long): String {
    if (kind == TypeKind.F64) return stringOf(bitsToDouble(v))
    if (kind == TypeKind.Bool) return if (v != 0L) "true" else "false"
    if (kind == TypeKind.U32) return stringOf(v.toUInt())
    if (kind == TypeKind.U64) return stringOf(v.toULong())
    return stringOf(v)
}

private fun constOrImmText(fn: ImgFunction, instr: ImgInstr, kind: TypeKind, immB: Boolean): String {
    if (usesConstPool(instr.info, immB)) {
        if (instr.imm !in 0..<fn.consts.size()) return "?const${instr.imm}"
        return immText(kind, fn.consts[instr.imm])
    }
    return immText(kind, instr.imm.toLong())
}

// Replaces `#0`, `#1`, ... in a canonical signature with the names in `tps`,
// mirroring `name_sig_params` in `src/ir/link.cpp`.
private fun nameSigParams(sig: String, tps: ArrayList<IrTypeParam>): String {
    if (sig.isEmpty() || tps.isEmpty() || sig.indexOf('#') < 0) return sig
    val sb = StringBuilder()
    var i = 0
    while (i < sig.length) {
        val c = sig.byteAt(i).toInt()
        if (c == 35 && i + 1 < sig.length) {
            val d = sig.byteAt(i + 1).toInt()
            if (d in 48..57) {
                var j = i + 1
                var idx = 0
                while (j < sig.length && sig.byteAt(j).toInt() in 48..57) {
                    idx = idx * 10 + (sig.byteAt(j).toInt() - 48)
                    j = j + 1
                }
                if (idx < tps.size()) {
                    sb.append('#')
                    sb.append(tps[idx].name)
                    i = j
                    continue
                }
            }
        }
        sb.appendByte(c.toUByte())
        i = i + 1
    }
    return sb.toString()
}

private fun canonicalImgType(t: IrType): IrType = when (t) {
    is IrParamType -> IrParamType(t.name, t.nullable)
    else -> t
}

private fun imgParamListCanonicalSig(params: ArrayList<IrType>, tps: ArrayList<IrTypeParam>): String {
    val sb = StringBuilder()
    sb.append('[')
    for (i in 0 until params.size()) {
        if (i > 0) sb.append(", ")
        val c = canonicalType(params[i], tps)
        sb.append((if (c == null) canonicalImgType(params[i]) else c).render())
    }
    sb.append(']')
    return sb.toString()
}

private fun imgFunctionCanonicalSig(f: ImgFunction): String {
    val params = ArrayList<IrType>()
    for (i in 0 until f.numParams) params.add(f.regs[i].type)
    return imgParamListCanonicalSig(params, f.typeParams)
}

private fun findImgClass(img: ImgImage, name: String): ImgClass? {
    for (c in img.classes) if (c.name == name) return c
    return null
}

private fun findVMethodDeclClass(img: ImgImage, cls: ImgClass, method: String, sig: String): ImgClass? {
    for (vd in cls.vdecls) {
        if (vd.name == method && imgParamListCanonicalSig(vd.params, cls.typeParams) == sig) {
            return cls
        }
    }
    if (!cls.parent.isEmpty()) {
        val p = findImgClass(img, cls.parent)
        if (p != null) {
            val found = findVMethodDeclClass(img, p, method, sig)
            if (found != null) return found
        }
    }
    for (si in cls.superInterfaces) {
        val iface = findImgClass(img, si)
        if (iface != null) {
            val found = findVMethodDeclClass(img, iface, method, sig)
            if (found != null) return found
        }
    }
    return null
}

private fun namedImgCallSig(img: ImgImage?, c: ImgCall): String {
    if (img == null || c.sig.isEmpty() || c.sig.indexOf('#') < 0) return c.sig
    if (c.method.isEmpty()) {
        for (f in img.functions) {
            if (f.name == c.callee && imgFunctionCanonicalSig(f) == c.sig) {
                return nameSigParams(c.sig, f.typeParams)
            }
        }
        return c.sig
    }
    val cls = findImgClass(img, c.callee)
    if (cls != null) {
        val decl = findVMethodDeclClass(img, cls, c.method, c.sig)
        if (decl != null) return nameSigParams(c.sig, decl.typeParams)
    }
    return c.sig
}

private fun formatImgCallTarget(img: ImgImage?, c: ImgCall): String {
    val sb = StringBuilder()
    sb.append(c.callee)
    sb.append(formatImgTypeArgs(c.typeArgs))
    if (!c.method.isEmpty()) {
        sb.append("::")
        sb.append(c.method)
    }
    sb.append(namedImgCallSig(img, c))
    sb.append('(')
    for (i in 0 until c.args.size()) {
        if (i > 0) sb.append(", ")
        sb.append(c.args[i])
    }
    sb.append(')')
    return sb.toString()
}

private fun renderCallSite(img: ImgImage?, fn: ImgFunction, c: ImgCall): String {
    val sb = StringBuilder()
    sb.append(c.callee)
    sb.append(formatImgTypeArgs(c.typeArgs))
    if (!c.method.isEmpty()) {
        sb.append("::")
        sb.append(c.method)
    }
    sb.append(namedImgCallSig(img, c))
    sb.append('(')
    for (i in 0 until c.args.size()) {
        if (i > 0) sb.append(", ")
        sb.append(regName(fn, c.args[i]))
    }
    sb.append(')')
    return sb.toString()
}

private fun renderMemberSite(fn: ImgFunction, imm: Int): String {
    if (imm !in 0..<fn.members.size()) return "?member$imm"
    val mr = fn.members[imm]
    val cls = mr.cls + formatImgTypeArgs(mr.typeArgs)
    return if (mr.field.isEmpty()) cls else "$cls::${mr.field}"
}

private fun renderGlobalSite(fn: ImgFunction, imm: Int): String {
    if (imm !in 0..<fn.globals.size()) return "?global$imm"
    return fn.globals[imm]
}

// Renders one decoded instruction identically to `print_instr` in `src/ir/printer.cpp`.
fun renderImgInstr(img: ImgImage?, fn: ImgFunction, instr: ImgInstr): String {
    val sb = StringBuilder()
    if (instr.dst != kImgNoReg) {
        sb.append(regName(fn, instr.dst))
        sb.append(" = ")
    }
    sb.append(instr.info.name)
    val shape = instr.info.shape
    when (shape) {
        Shape.Const -> {
            if (instr.op != Opcode.ConstNull && instr.op != Opcode.Default && instr.op != Opcode.OptNone) {
                sb.append(' ')
                sb.append(constOrImmText(fn, instr, instr.info.result, false))
            }
        }
        Shape.Mov, Shape.Unary -> {
            sb.append(' ')
            sb.append(regName(fn, instr.a))
        }
        Shape.Binary -> {
            sb.append(' ')
            sb.append(regName(fn, instr.a))
            sb.append(", ")
            if (instr.immB) sb.append(constOrImmText(fn, instr, instr.info.b, true))
            else sb.append(regName(fn, instr.b))
        }
        Shape.Store -> {
            sb.append(' ')
            sb.append(regName(fn, instr.a))
            sb.append(", ")
            if (instr.immB) sb.append(constOrImmText(fn, instr, instr.info.b, true))
            else sb.append(regName(fn, instr.b))
            sb.append(", ")
            sb.append(regName(fn, instr.c))
        }
        Shape.Call, Shape.ClosureNew -> {
            if (instr.imm !in 0..<fn.calls.size()) {
                sb.append(" ?call${instr.imm}()")
            } else {
                sb.append(' ')
                sb.append(renderCallSite(img, fn, fn.calls[instr.imm]))
            }
        }
        Shape.Jmp -> {
            sb.append(' ')
            sb.append(blockName(fn, instr.b))
        }
        Shape.Br -> {
            sb.append(' ')
            sb.append(regName(fn, instr.a))
            sb.append(", ")
            sb.append(blockName(fn, instr.b))
            sb.append(", ")
            sb.append(blockName(fn, instr.c))
        }
        Shape.Switch -> {
            sb.append(' ')
            sb.append(regName(fn, instr.a))
            sb.append(", ")
            if (instr.imm !in 0..<fn.switches.size()) {
                sb.append("?switch${instr.imm}")
            } else {
                val sw = fn.switches[instr.imm]
                sb.append(blockName(fn, sw.defaultBlock))
                sb.append(", [")
                for (i in 0 until sw.cases.size()) {
                    if (i > 0) sb.append(", ")
                    sb.append(stringOf(sw.cases[i].value))
                    sb.append(" -> ")
                    sb.append(blockName(fn, sw.cases[i].target))
                }
                sb.append(']')
            }
        }
        Shape.Ret -> {
            if (instr.a != kImgNoReg) {
                sb.append(' ')
                sb.append(regName(fn, instr.a))
            }
        }
        Shape.ConstStr, Shape.Trap -> {
            if (instr.imm !in 0..<fn.strings.size()) {
                sb.append(" ?str${instr.imm}")
            } else {
                sb.append(' ')
                sb.append(encodeIrStringLiteral(fn.strings[instr.imm]))
            }
        }
        Shape.New -> {
            sb.append(' ')
            sb.append(renderMemberSite(fn, instr.imm))
            if (instr.op == Opcode.ConstObj) sb.append(", ${instr.a}")
        }
        Shape.FieldLoad -> {
            sb.append(' ')
            sb.append(regName(fn, instr.a))
            sb.append(", ")
            sb.append(renderMemberSite(fn, instr.imm))
        }
        Shape.FieldStore -> {
            sb.append(' ')
            sb.append(regName(fn, instr.a))
            sb.append(", ")
            sb.append(renderMemberSite(fn, instr.imm))
            sb.append(", ")
            sb.append(regName(fn, instr.c))
        }
        Shape.GlobalLoad -> {
            sb.append(' ')
            sb.append(renderGlobalSite(fn, instr.imm))
        }
        Shape.GlobalStore -> {
            sb.append(' ')
            sb.append(renderGlobalSite(fn, instr.imm))
            sb.append(", ")
            sb.append(regName(fn, instr.a))
        }
        Shape.TypeOp -> {
            sb.append(' ')
            sb.append(regName(fn, instr.a))
            sb.append(", ")
            if (instr.imm !in 0..<fn.typeOps.size()) {
                sb.append("?type${instr.imm}")
            } else {
                sb.append(fn.typeOps[instr.imm].render())
            }
        }
        Shape.Effect -> {
            sb.append(' ')
            sb.append(regName(fn, instr.a))
        }
        Shape.RefStore -> {
            sb.append(' ')
            sb.append(regName(fn, instr.a))
            sb.append(", ")
            sb.append(regName(fn, instr.c))
        }
        Shape.ClosureCap -> {
            sb.append(' ')
            sb.append(regName(fn, instr.a))
            sb.append(", ")
            sb.append(stringOf(instr.imm))
        }
        Shape.ClosureCall -> {
            sb.append(' ')
            sb.append(regName(fn, instr.a))
            if (instr.imm !in 0..<fn.calls.size()) {
                sb.append("(?call${instr.imm})")
            } else {
                val c = fn.calls[instr.imm]
                sb.append('(')
                for (i in 0 until c.args.size()) {
                    if (i > 0) sb.append(", ")
                    sb.append(regName(fn, c.args[i]))
                }
                sb.append(')')
            }
        }
    }
    if (isTryCall(instr.op) && instr.imm in 0..<fn.calls.size()) {
        val c = fn.calls[instr.imm]
        val errReg = c.errReg
        if (errReg != null) {
            sb.append(" -> ${blockName(fn, c.okBlock)}, err(${regName(fn, errReg)}) -> ${blockName(fn, c.errBlock)}")
        }
    }
    return sb.toString()
}

private fun padRight(s: String, width: Int): String {
    if (s.length >= width) return s
    val sb = StringBuilder()
    sb.append(s)
    for (i in 0 until width - s.length) sb.append(' ')
    return sb.toString()
}

private fun matchesFilter(name: String, filter: String): Boolean {
    if (filter.isEmpty()) return true
    if (name == filter) return true
    if (name.endsWith("]$filter")) return true
    return false
}

fun printImage(img: ImgImage, opts: ImagePrintOptions): String {
    val sb = StringBuilder()

    if (opts.verbose || opts.summaryOnly) {
        val kindLabel = if ((img.flags and kFlagPart) != 0u) "part" else "program"
        val chkLabel = if (img.checksumOk) "ok" else "bad"
        sb.appendLine(
            "header: version ${img.version}, flags ${img.flags} ($kindLabel), " +
                "checksum ${hexU64(img.checksum)} ($chkLabel)"
        )
        sb.appendLine("sections (${img.sections.size()}):")
        for (sec in img.sections) {
            sb.appendLine(
                "  ${padRight(sectionKindName(sec.kind), 10)} offset ${sec.offset}  size ${sec.size}"
            )
        }
    }

    if (opts.summaryOnly) return sb.toString()

    if (opts.verbose) {
        sb.appendLine("Strings (${img.strings.size()}):")
        for (i in 0 until img.strings.size()) {
            sb.appendLine("  #$i = ${encodeIrStringLiteral(img.strings[i])}")
        }
        sb.appendLine("Types (${img.types.size()}):")
        for (i in 0 until img.types.size()) {
            sb.appendLine("  #$i = ${img.types[i].render()}")
        }
        sb.appendLine("Refs (${img.refs.size()}):")
        for (i in 0 until img.refs.size()) {
            val mr = img.refs[i]
            val target = if (mr.callee.isEmpty() && mr.method.isEmpty() && mr.sig.isEmpty()) "<closure>"
                         else if (mr.method.isEmpty()) "${mr.callee}${mr.sig}"
                         else "${mr.callee}::${mr.method}${mr.sig}"
            sb.appendLine("  #$i = $target")
        }
    }

    if (opts.filter.isEmpty()) {
        if (!img.modules.isEmpty()) {
            sb.appendLine("Modules (${img.modules.size()}):")
            for (m in img.modules) {
                val imp = if (m.implicit) " implicit" else ""
                val ver = if (m.version.isEmpty()) "" else " ${m.version}"
                val deps = StringBuilder()
                for (i in 0 until m.deps.size()) {
                    if (i > 0) deps.append(", ")
                    deps.append(m.deps[i])
                }
                sb.appendLine("  ${m.name}$ver$imp deps [$deps]")
            }
        }
        if (!img.structs.isEmpty()) {
            sb.appendLine("Structs (${img.structs.size()}):")
            for (st in img.structs) {
                val meta = st.meta.render()
                if (!meta.isEmpty()) sb.appendLine("  $meta")
                val eq = if (st.equalsFn.isEmpty()) "" else " equals=${st.equalsFn}"
                val hs = if (st.hashFn.isEmpty()) "" else " hash=${st.hashFn}"
                val tps = if (st.typeParams.isEmpty()) "" else renderIrTypeParams(st.typeParams)
                sb.appendLine("  struct ${st.name}$tps size ${st.size} align ${st.align}$eq$hs")
                for (f in st.fields) {
                    val fm = f.meta.render()
                    val fmText = if (fm.isEmpty()) "" else " ($fm)"
                    sb.appendLine("    field ${f.name}: ${f.type.render()} @${f.offset}$fmText")
                }
            }
        }
        if (!img.globals.isEmpty() || !img.entry.isEmpty()) {
            sb.appendLine("Globals (${img.globals.size()}):")
            for (g in img.globals) {
                val meta = g.meta.render()
                if (!meta.isEmpty()) sb.appendLine("  $meta")
                val init = if (g.init.isEmpty()) "" else " init ${g.init}"
                sb.appendLine("  global ${g.name}: ${g.type.render()}$init")
            }
            if (!img.entry.isEmpty()) sb.appendLine("  entry ${img.entry}")
        }
    }

    for (c in img.classes) {
        if (!matchesFilter(c.name, opts.filter)) continue
        val meta = c.meta.render()
        if (!meta.isEmpty()) sb.appendLine(meta)
        val kind = if (c.isInterface) "interface" else if (c.isAbstract) "abstract class" else "class"
        val hdr = StringBuilder()
        hdr.append("$kind ${c.name}${formatImgTypeParams(c.typeParams)}")
        if (c.isInterface && !c.superInterfaces.isEmpty()) {
            hdr.append(" extends ")
            for (i in 0 until c.superInterfaces.size()) {
                if (i > 0) hdr.append(", ")
                hdr.append(c.superInterfaces[i])
                if (i < c.superInterfaceArgs.size()) hdr.append(formatImgTypeArgs(c.superInterfaceArgs[i]))
            }
        } else if (!c.parent.isEmpty()) {
            hdr.append(" extends ${c.parent}${formatImgTypeArgs(c.parentArgs)}")
        }
        if (c.immortalCount > 0) {
            hdr.append(" immortal ${c.immortalCount}")
            if (!c.immortalInit.isEmpty()) hdr.append(" init ${c.immortalInit}")
        }
        sb.appendLine(hdr.toString())
        val boxOf = c.boxOf
        if (boxOf != null) sb.appendLine("  box ${boxOf.render()} ${c.boxField}")
        for (f in c.fields) {
            val fm = f.meta.render()
            val fmText = if (fm.isEmpty()) "" else " ($fm)"
            val ro = (if (f.readonly) " readonly" else "") + (if (f.inlineArray) " inline" else "")
            sb.appendLine("  field ${f.name}: ${f.type.render()}$ro$fmText")
        }
        for (vd in c.vdecls) {
            val vm = vd.meta.render()
            val vmText = if (vm.isEmpty()) "" else " ($vm)"
            val ps = StringBuilder()
            for (i in 0 until vd.params.size()) {
                if (i > 0) ps.append(", ")
                ps.append(vd.params[i].render())
            }
            val vdRet = vd.ret
            val ret = if (vd.fallible) ": !${vdRet.render()}"
                else if (vdRet is IrNamed && vdRet.text == "void") "" else ": ${vdRet.render()}"
            val impl = if (vd.impl.isEmpty()) "" else " = ${vd.impl}"
            val own = StringBuilder()
            if (!vd.typeParams.isEmpty()) {
                own.append("<")
                for (i in 0 until vd.typeParams.size()) {
                    if (i > 0) own.append(", ")
                    val tp = vd.typeParams[i]
                    own.append("#${tp.name}")
                    val b = tp.bound
                    if (b != null) own.append(": ${b.render()}")
                }
                own.append(">")
            }
            sb.appendLine("  virtual ${vd.name}${own.toString()}($ps)$ret$impl$vmText")
        }
        for (ov in c.overrides) {
            val impl = if (ov.impl.isEmpty()) "" else " = ${ov.impl}"
            sb.appendLine("  override ${ov.cls}::${ov.name}${ov.sig}$impl")
        }
        for (ii in c.ifaceImpls) {
            sb.appendLine("  iface ${ii.iface}${formatImgTypeArgs(ii.ifaceArgs)}")
            for (e in ii.entries) {
                val impl = if (e.impl.isEmpty()) "" else " = ${e.impl}"
                sb.appendLine("    ${e.name}${e.sig}$impl")
            }
        }
    }

    for (fn in img.functions) {
        if (!matchesFilter(fn.name, opts.filter)) continue
        val meta = fn.meta.render()
        if (!meta.isEmpty()) sb.appendLine(meta)
        if (!fn.nativeName.isEmpty()) sb.appendLine("native ${fn.nativeName}")
        val prefix = if (fn.isExtern) "extern fun " else "fun "
        val sig = StringBuilder()
        sig.append("$prefix${fn.name}${formatImgTypeParams(fn.typeParams)}(")
        for (i in 0 until fn.numParams) {
            if (i > 0) sig.append(", ")
            sig.append("%${fn.regs[i].name}: ${fn.regs[i].type.render()}")
        }
        sig.append(')')
        val fnRet = fn.ret
        if (fn.fallible) {
            sig.append(": !${fnRet.render()}")
        } else if (!(fnRet is IrNamed && fnRet.text == "void")) {
            sig.append(": ${fnRet.render()}")
        }
        if (!fn.captures.isEmpty()) {
            sig.append(" captures ")
            for (i in 0 until fn.captures.size()) {
                if (i > 0) sig.append(", ")
                sig.append(fn.captures[i].render())
            }
        }
        sb.appendLine(sig.toString())
        if (fn.isExtern) continue

        if (fn.regs.size() > fn.numParams) {
            sb.appendLine("  registers (${fn.regs.size()}):")
            for (i in 0 until fn.regs.size()) {
                sb.appendLine("    %${fn.regs[i].name}: ${fn.regs[i].type.render()}")
            }
        }

        if (opts.verbose) {
            if (!fn.strings.isEmpty()) {
                for (i in 0 until fn.strings.size()) {
                    sb.appendLine("  strings[$i] = ${encodeIrStringLiteral(fn.strings[i])}")
                }
            }
            if (!fn.consts.isEmpty()) {
                for (i in 0 until fn.consts.size()) {
                    sb.appendLine("  consts[$i] = ${hexU64(fn.consts[i].toULong())} (${fn.consts[i]})")
                }
            }
            if (!fn.calls.isEmpty()) {
                for (i in 0 until fn.calls.size()) {
                    sb.appendLine("  calls[$i] = ${renderCallSite(img, fn, fn.calls[i])}")
                }
            }
            if (!fn.members.isEmpty()) {
                for (i in 0 until fn.members.size()) {
                    sb.appendLine("  members[$i] = ${renderMemberSite(fn, i)}")
                }
            }
            if (!fn.globals.isEmpty()) {
                for (i in 0 until fn.globals.size()) {
                    sb.appendLine("  globals[$i] = ${fn.globals[i]}")
                }
            }
            if (!fn.typeOps.isEmpty()) {
                for (i in 0 until fn.typeOps.size()) {
                    sb.appendLine("  type_ops[$i] = ${fn.typeOps[i].render()}")
                }
            }
            if (!fn.switches.isEmpty()) {
                for (i in 0 until fn.switches.size()) {
                    val sw = fn.switches[i]
                    val cases = StringBuilder()
                    for (k in 0 until sw.cases.size()) {
                        if (k > 0) cases.append(", ")
                        cases.append("${sw.cases[k].value} -> ${blockName(fn, sw.cases[k].target)}")
                    }
                    sb.appendLine("  switches[$i] = ${blockName(fn, sw.defaultBlock)}, [$cases]")
                }
            }
        }

        if (opts.code) {
            for (bl in fn.blocks) {
                sb.appendLine("  block ${bl.label}:")
                for (i in 0 until bl.instrs.size()) {
                    sb.appendLine("    $i: ${renderImgInstr(img, fn, bl.instrs[i])}")
                }
            }
        }
        for (h in fn.handlers) {
            sb.appendLine("  catch ${h.catchClass} [${blockName(fn, h.startBlock)}, ${blockName(fn, h.endBlock - 1)}]" +
                " -> ${blockName(fn, h.handlerBlock)}(${regName(fn, h.exReg)})")
        }
    }

    return sb.toString()
}
