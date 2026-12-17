// One function's instructions collected into the side tables and block bytes
// the native writer stores (src/image/image.cpp `functions_section`).
//
// The native parser builds these while reading the `.kir` text
// (src/ir/parser.cpp): strings, constants, calls, members, globals, type ops and
// switches keep first-use order, and block 0's stream starts with the lowering's
// entry prefix. The pools (Tables) are filled later, when the function section
// is written in the image's field order.

// A call site's side-table entry (src/ir/ir.h CallInfo, as far as the image
// stores it): the shared method reference plus the argument registers and type
// arguments.

import kit.collection.*
import kit.core.*

class IrCallSite(
    val callee: String,
    val method: String,
    val sig: String,
    val args: ArrayList<Int>,
    val typeArgs: ArrayList<IrType>
) {
    // A `.try` call's error edge (CallInfo::err_reg and blocks); null registers for other calls.
    var errReg: Int? = null
    var okBlock: Int = 0
    var errBlock: Int = 0
}

// A member operand (`New`, `FieldLoad`, `FieldStore`): the class (or struct)
// name, the field ("" for `new`) and the type arguments.
class IrMemberSite(val cls: String, val field: String, val args: ArrayList<IrType>)

// A `switch`: the default target and the value/target pairs, all block indices.
class IrSwitchSite(val defaultBlock: Int, val values: ArrayList<Int>, val targets: ArrayList<Int>)

// One block's instruction stream: its instruction count and encoded bytes.
class IrBlockCode(val label: String, val count: Int, val code: ImmutableArray<UByte>)

class IndexAt(val at: Int)

// The registers and blocks of a function, and what its instructions intern.
class FunctionBuilder(val fn: IrFunction, val module: IrModule, val tables: Tables) {
    val strings: ArrayList<String> = ArrayList<String>()
    val consts: ArrayList<Long> = ArrayList<Long>()
    val calls: ArrayList<IrCallSite> = ArrayList<IrCallSite>()
    val members: ArrayList<IrMemberSite> = ArrayList<IrMemberSite>()
    val globals: ArrayList<String> = ArrayList<String>()
    val typeOps: ArrayList<IrType> = ArrayList<IrType>()
    val switches: ArrayList<IrSwitchSite> = ArrayList<IrSwitchSite>()
    val blocks: ArrayList<IrBlockCode> = ArrayList<IrBlockCode>()
    // The source files the position marks name, in first-use order, and the marks.
    val sources: ArrayList<String> = ArrayList<String>()
    val marks: ArrayList<ImgMark> = ArrayList<ImgMark>()
    private val sourceIndex: HashMap<String, IndexAt> = HashMap<String, IndexAt>()

    // Register indices match the order written to the function section.
    val registers: ArrayList<IrReg> = ArrayList<IrReg>.withCapacity(fn.params.size() + fn.locals.size())
    private val regs: HashMap<String, IndexAt> = HashMap<String, IndexAt>()
    private val labels: HashMap<String, IndexAt> = HashMap<String, IndexAt>()
    private val stringIndex: HashMap<String, IndexAt> = HashMap<String, IndexAt>()
    private val constIndexMap: HashMap<Long, IndexAt> = HashMap<Long, IndexAt>()
    private val memberIndexMap: HashMap<String, IndexAt> = HashMap<String, IndexAt>()
    private val globalIndexMap: HashMap<String, IndexAt> = HashMap<String, IndexAt>()
    private val typeOpIndexMap: HashMap<String, IndexAt> = HashMap<String, IndexAt>()

    init {
        registers.addAll(fn.params)
        registers.addAll(fn.locals)
        if (registers.size() >= 65535) panic("image encoder: function '${fn.name}' has too many registers")
        for (i in 0 until registers.size()) {
            if (registers[i].name in regs) panic("image encoder: duplicate register %${registers[i].name}")
            regs[registers[i].name] = IndexAt(i)
        }
        if (fn.blocks.size() > 65535) panic("image encoder: function '${fn.name}' has too many blocks")
        for (i in 0 until fn.blocks.size()) {
            if (fn.blocks[i].label in labels) panic("image encoder: duplicate block '${fn.blocks[i].label}'")
            labels[fn.blocks[i].label] = IndexAt(i)
        }
        var start = 0
        for (i in 0 until fn.blocks.size()) {
            val instrs = fn.instructions(i)
            val sink = ByteSink()
            for (k in 0 until instrs.size()) encodeInstr(sink, instrs[k], this)
            addMarks(instrs, start)
            start += instrs.size()
            blocks.add(IrBlockCode(fn.blocks[i].label, instrs.size(), sink.toImmutableArray()))
        }
    }

    // A mark where the position of a block's instructions changes (`start`: the block's first instruction, counted
    // through the function). An instruction without a position is left with the previous one's.
    private fun addMarks(instrs: ArrayList<IrInstr>, start: Int) {
        var file = -1
        var line = 0
        var column = 0
        for (k in 0 until instrs.size()) {
            val loc = instrs[k].loc
            if (!loc.isValid() || loc.fileId >= module.sources.size()) continue
            val source = module.sources[loc.fileId]
            val text = source.text ?: continue
            val at = text.lineCol(loc.start)
            val col = if (at.col > 65535) 65535 else at.col
            val f = internSource(source.name)
            if (f == file && at.line == line && col == column) continue
            file = f
            line = at.line
            column = col
            marks.add(ImgMark(start + k, f, line, col))
        }
    }

    private fun internSource(name: String): Int {
        val at = sourceIndex[name]
        if (at != null) return at.at
        val index = sources.size()
        sources.add(name)
        sourceIndex[name] = IndexAt(index)
        return index
    }

    fun reg(name: String): Int {
        val at = regs[name]
        if (at == null) panic("image encoder: unknown register %$name in '${fn.name}'")
        return at.at
    }

    fun block(label: String): Int {
        val at = labels[label]
        if (at == null) panic("image encoder: unknown block '$label' in '${fn.name}'")
        return at.at
    }

    // The index of `s` in the function's string literals, adding it at first use.
    fun internString(s: String): Int {
        val at = stringIndex[s]
        if (at != null) return at.at
        val index = strings.size()
        strings.add(s)
        stringIndex[s] = IndexAt(index)
        return index
    }

    // The index of the constant `v` (its 64-bit pattern), adding it at first use.
    fun constIndex(v: Long): Int {
        val at = constIndexMap[v]
        if (at != null) return at.at
        val index = consts.size()
        consts.add(v)
        constIndexMap[v] = IndexAt(index)
        return index
    }

    fun addCall(callee: String, method: String, sig: String, args: ArrayList<Int>,
                typeArgs: ArrayList<IrType>): Int {
        calls.add(IrCallSite(callee, method, sig, args, typeArgs))
        return calls.size() - 1
    }

    fun memberIndex(cls: String, field: String, args: ArrayList<IrType>): Int {
        val key = memberKey(cls, field, args)
        val at = memberIndexMap[key]
        if (at != null) return at.at
        val index = members.size()
        members.add(IrMemberSite(cls, field, args))
        memberIndexMap[key] = IndexAt(index)
        return index
    }

    fun globalIndex(name: String): Int {
        val at = globalIndexMap[name]
        if (at != null) return at.at
        val index = globals.size()
        globals.add(name)
        globalIndexMap[name] = IndexAt(index)
        return index
    }

    fun typeOpIndex(t: IrType): Int {
        val key = typeKey(t, fn.typeParams)
        val at = typeOpIndexMap[key]
        if (at != null) return at.at
        val index = typeOps.size()
        typeOps.add(t)
        typeOpIndexMap[key] = IndexAt(index)
        return index
    }

    fun addSwitch(sw: IrSwitch): Int {
        val values = ArrayList<Int>()
        val targets = ArrayList<Int>()
        for (i in 0 until sw.cases.size()) {
            values.add(sw.cases[i].value)
            targets.add(block(sw.cases[i].label))
        }
        switches.add(IrSwitchSite(block(sw.defaultLabel), values, targets))
        return switches.size() - 1
    }

    // The instance members a type-argument list distinguishes; type parameters
    // are compared by the pool's identity, as the native `Type` comparison does.
    private fun memberKey(cls: String, field: String, args: ArrayList<IrType>): String {
        val sb = StringBuilder()
        sb.append(cls)
        sb.appendByte(0.toUByte())
        sb.append(field)
        for (a in args) {
            sb.appendByte(0.toUByte())
            sb.append(typeKey(a, fn.typeParams))
        }
        return sb.toString()
    }
}
