// Canonical textual KIR. Each render owns its output buffer.

import kit.collection.*
import kit.core.*

fun encodeIrString(s: String): String {
    val sb = StringBuilder()
    sb.append('"')
    val hex = "0123456789abcdef"
    for (i in 0 until s.length) {
        val u = s.byteAt(i).toInt()
        if (u == '"'.code) sb.append("\\\"")
        else if (u == '\\'.code) sb.append("\\\\")
        else if (u == '\n'.code) sb.append("\\n")
        else if (u == '\t'.code) sb.append("\\t")
        else if (u < ' '.code || u == 127) {
            sb.append("\\x")
            sb.appendByte(hex.byteAt((u ushr 4) and 0xF))
            sb.appendByte(hex.byteAt(u and 0xF))
        } else {
            sb.appendByte(u.toUByte())
        }
    }
    sb.append('"')
    return sb.toString()
}

// `<this #T, #U: ref<Foo>>`, empty for none.
fun renderIrTypeParams(tps: ArrayList<IrTypeParam>): String {
    if (tps.isEmpty()) return ""
    val sb = StringBuilder()
    sb.append("<")
    for (i in 0 until tps.size()) {
        if (i > 0) sb.append(", ")
        if (tps[i].isThis) sb.append("this ")
        sb.append("#${tps[i].name}")
        val b = tps[i].bound
        if (b != null) {
            sb.append(": ")
            sb.append(b.render())
        }
    }
    sb.append(">")
    return sb.toString()
}

object IrPrinter {
    fun render(module: IrModule): String {
        val sb = StringBuilder()
        var first = true
        for (line in module.modules) {
            sb.appendLine(line.render())
            first = false
        }
        val entryTarget = module.entry
        if (entryTarget != null) {
            sb.append("entry ")
            sb.appendLine(entryTarget.render())
            first = false
        }
        if (!module.globals.isEmpty()) {
            for (g in module.globals) {
                if (!g.meta.isEmpty()) sb.appendLine(g.meta.render())
                sb.append("global ")
                sb.append(g.name)
                sb.append(": ")
                val gi = g.init
                if (gi == null) {
                    sb.appendLine(g.type.render())
                } else {
                    sb.append(g.type.render())
                    sb.append(" init ")
                    sb.appendLine(gi.render())
                }
            }
            first = false
        }
        for (st in module.structs) {
            if (!first) sb.append('\n')
            first = false
            if (!st.meta.isEmpty()) sb.appendLine(st.meta.render())
            val generic = !st.typeParams.isEmpty()  // laid out per instantiation
            if (generic) sb.appendLine("struct ${st.name}${renderIrTypeParams(st.typeParams)}")
            else sb.appendLine("struct ${st.name} size ${st.size} align ${st.align}")
            for (f in st.fields) {
                if (!f.meta.isEmpty()) sb.appendLine("  ${f.meta.render()}")
                if (generic) sb.appendLine("  field ${f.name}: ${f.type.render()}")
                else sb.appendLine("  field ${f.name}: ${f.type.render()} at ${f.offset}")
            }
            val se = st.equals
            if (se != null) sb.appendLine("  equals ${se.render()}")
            val sh = st.hash
            if (sh != null) sb.appendLine("  hash ${sh.render()}")
            sb.appendLine("end")
        }
        for (c in module.classes) {
            if (!first) sb.append('\n')
            first = false
            printClass(sb, c)
        }
        for (fn in module.functions) {
            if (!first) sb.append('\n')
            first = false
            printFunction(sb, fn)
        }
        return sb.toString()
    }

    private fun printClass(sb: StringBuilder, c: IrClass) {
        if (!c.meta.isEmpty()) sb.appendLine(c.meta.render())
        if (c.isInterface) {
            sb.append("interface ")
            sb.append(c.name)
            sb.append(renderIrTypeParams(c.typeParams))
            if (!c.superInterfaces.isEmpty()) {
                sb.append(" extends ")
                for (i in 0 until c.superInterfaces.size()) {
                    if (i > 0) sb.append(", ")
                    sb.append(c.superInterfaces[i].render())
                }
            }
        } else {
            if (c.isAbstract) sb.append("abstract class ")
            else sb.append("class ")
            sb.append(c.name)
            sb.append(renderIrTypeParams(c.typeParams))
            val cp = c.parent
            if (cp != null) {
                sb.append(" extends ")
                sb.append(cp.render())
            }
        }
        if (c.immortalCount > 0) {
            sb.append(" immortal ${c.immortalCount}")
            val init = c.immortalInit
            if (init != null) sb.append(" init ${init.render()}")
        }
        sb.append('\n')
        val bo = c.boxOf
        if (bo != null) sb.appendLine("  box ${bo.render()} ${c.boxField}")
        for (f in c.fields) {
            if (!f.meta.isEmpty()) sb.appendLine("  ${f.meta.render()}")
            sb.append("  field ")
            sb.append(f.name)
            sb.append(": ")
            sb.append(f.type.render())
            if (f.readonly) sb.append(" readonly")
            if (f.inlineArray) sb.append(" inline")
            sb.append('\n')
        }
        for (vm in c.vdecls) {
            if (!vm.meta.isEmpty()) sb.appendLine("  ${vm.meta.render()}")
            sb.append("  virtual ")
            sb.append(vm.name)
            if (!vm.typeParams.isEmpty()) sb.append(renderIrTypeParams(vm.typeParams))
            sb.append("(")
            for (i in 0 until vm.params.size()) {
                if (i > 0) sb.append(", ")
                sb.append(vm.params[i].render())
            }
            sb.append(")")
            if (vm.fallible || vm.ret.render() != "void") {
                sb.append(": ")
                if (vm.fallible) sb.append("!")
                sb.append(vm.ret.render())
            }
            val vi = vm.impl
            if (vi != null) {
                sb.append(" = ")
                sb.append(vi.render())
            }
            sb.append('\n')
        }
        for (ov in c.overrides) {
            sb.append("  override ")
            sb.append(ov.cls)
            sb.append("::")
            sb.append(ov.name)
            sb.append(ov.sig.render())
            val oi = ov.impl
            if (oi != null) {
                sb.append(" = ")
                sb.append(oi.render())
            }
            sb.append('\n')
        }
        for (ii in c.ifaceImpls) {
            sb.append("  iface ")
            sb.appendLine(ii.iface.render())
            for (e in ii.entries) {
                sb.append("  implement ")
                sb.append(ii.iface.render())
                sb.append("::")
                sb.append(e.name)
                sb.append(e.sig.render())
                val ei = e.impl
                if (ei != null) {
                    sb.append(" = ")
                    sb.append(ei.render())
                }
                sb.append('\n')
            }
        }
        sb.appendLine("end")
    }

    private fun printFunction(sb: StringBuilder, fn: IrFunction) {
        if (!fn.meta.isEmpty()) sb.appendLine(fn.meta.render())
        if (!fn.bindingName.isEmpty()) sb.appendLine("${fn.bindingKind.text} ${fn.bindingName}")
        if (fn.isExtern) sb.append("extern fun ")
        else sb.append("fun ")
        sb.append(fn.name)
        sb.append(renderIrTypeParams(fn.typeParams))
        sb.append("(")
        for (i in 0 until fn.params.size()) {
            if (i > 0) sb.append(", ")
            sb.append("%")
            sb.append(fn.params[i].name)
            sb.append(": ")
            sb.append(fn.params[i].type.render())
        }
        sb.append(")")
        if (fn.fallible || fn.ret.render() != "void") {
            sb.append(": ")
            if (fn.fallible) sb.append("!")
            sb.append(fn.ret.render())
        }
        if (!fn.captures.isEmpty()) {
            sb.append(" captures ")
            for (i in 0 until fn.captures.size()) {
                if (i > 0) sb.append(", ")
                sb.append(fn.captures[i].render())
            }
        }
        sb.append('\n')
        if (fn.isExtern) return
        if (!fn.locals.isEmpty()) {
            sb.append("  regs ")
            for (i in 0 until fn.locals.size()) {
                if (i > 0) sb.append(", ")
                sb.append("%")
                sb.append(fn.locals[i].name)
                sb.append(": ")
                sb.append(fn.locals[i].type.render())
            }
            sb.append('\n')
        }
        for (bi in 0 until fn.blocks.size()) {
            val b = fn.blocks[bi]
            sb.append(b.label)
            sb.appendLine(":")
            for (ins in fn.instructions(bi)) {
                sb.append("  ")
                sb.appendLine(ins.renderWithSite())
            }
        }
        for (h in fn.handlers) sb.appendLine("  ${h.render()}")
        sb.appendLine("end")
    }
}
