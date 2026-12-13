// Struct layout helpers, ValueType methods, and struct box classes.

// The class of the boxes of the struct of IR type `struct<S>`.
internal fun boxClassName(structIr: String): String = "${structIr.substring(7, structIr.length - 1)}.__box"

// Whether struct `c` or one nested in it declares its own equality (`hash`:
// its own `hashCode`), which the runtime's field by field one cannot call.
private fun hasCustomEquality(c: ClassSym, hash: Boolean): Boolean {
    if (declaredMethod(c, if (hash) "hashCode" else "__equals") != null) return true
    for (p in c.props) {
        val t = p.type!!
        if (t is StructType && hasCustomEquality(t.cls, hash)) return true
    }
    return false
}

private fun declaredMethod(c: ClassSym, name: String): FunSym? {
    val m = c.methodsByName[name] ?: return null
    return if (m.synthetic) null else m
}

// The methods struct `c` gets from ValueType, and the functions its IR
// declaration names if its equality is custom (docs/internals/ir.md "Equality and
// hashing").
internal fun lowerValueTypeMethods(program: Program, c: ClassSym, st: IrStruct, out: ArrayList<IrFunction>) {
    val self = irTypeOf(c.type)
    val byref = byrefIr(c.type)
    for (name in valueTypeMethodNames()) {
        val m = c.methodsByName[name] ?: continue
        if (!m.synthetic) continue
        val wf = IrFunction(m.irName, irTypeOf(m.ret!!), false)
        wf.meta = metaLine(classVisibility(c), "structMethod", c.irBase(), "")
        wf.params.add(IrReg("this", byref))
        wf.locals.add(IrReg("r", irTypeOf(m.ret!!)))
        val entry = IrBlock("entry")
        if (name == "toString") {
            var shown = c.irBase()
            val close = shown.indexOf("]")  // '[module]'
            if (close >= 0) shown = shown.substring(close + 1, shown.length)
            entry.instrs.add("%r = const.str ${encodeIrString(shown)}")
        } else {
            wf.locals.add(IrReg("v", self))
            entry.instrs.add("%v = ref.load.t %this")
            if (name == "equals") {
                wf.params.add(IrReg("other", self))
                entry.instrs.add("%r = call.t Any::equals[ref<Any>](%v, %other)")
            } else {
                entry.instrs.add("%r = call.t Any::hashCode[](%v)")
            }
        }
        entry.instrs.add("ret %r")
        wf.blocks.add(entry)
        out.add(wf)
    }
    if (hasCustomEquality(c, false)) {
        val fn = structEqualsFn(c)
        st.lines.add("  equals ${fn.name}[$self, $self]")
        out.add(fn)
    }
    if (hasCustomEquality(c, true)) {
        val fn = structHashFn(c)
        st.lines.add("  hash ${fn.name}[$self]")
        out.add(fn)
    }
}

private fun valueTypeMethodNames(): ArrayList<String> {
    val names = ArrayList<String>()
    names.add("equals")
    names.add("hashCode")
    names.add("toString")
    return names
}

// `%<dst> = <field p of the struct register %a>`, with `%<dst>_at` its byref.
private fun loadStructField(wf: IrFunction, b: IrBlock, c: ClassSym, p: PropSym, a: String, dst: String) {
    val t = p.type!!
    wf.locals.add(IrReg("${dst}_in", byrefIr(c.type)))
    wf.locals.add(IrReg("${dst}_at", byrefIr(t)))
    wf.locals.add(IrReg(dst, irTypeOf(t)))
    b.instrs.add("%${dst}_in = ref.local %$a")
    b.instrs.add("%${dst}_at = ref.field %${dst}_in, ${classIrRef(c)}::${p.name}")
    b.instrs.add("%$dst = ref.load.${storageSuffixOf(t)} %${dst}_at")
}

private fun structEqualsFn(c: ClassSym): IrFunction {
    val self = irTypeOf(c.type)
    val wf = IrFunction("${c.irBase()}::__structEquals", "bool", false)
    wf.meta = metaLine(classVisibility(c), "structEquals", c.irBase(), "")
    wf.params.add(IrReg("a", self))
    wf.params.add(IrReg("b", self))
    wf.locals.add(IrReg("r", "bool"))
    var cur = IrBlock("entry")
    wf.blocks.add(cur)
    val own = declaredMethod(c, "__equals")
    if (own != null) {
        wf.locals.add(IrReg("self", byrefIr(c.type)))
        cur.instrs.add("%self = ref.local %a")
        cur.instrs.add("%r = call ${irFunctionRef(own)}(%self, %b)")
        cur.instrs.add("ret %r")
        return wf
    }
    for (i in 0 until c.props.size()) {
        val p = c.props[i]
        loadStructField(wf, cur, c, p, "a", "x$i")
        loadStructField(wf, cur, c, p, "b", "y$i")
        cur.instrs.add("%r = call.t Any::equals[ref<Any>](%x$i, %y$i)")
        cur.instrs.add("br %r, next$i, differ")
        cur = IrBlock("next$i")
        wf.blocks.add(cur)
    }
    cur.instrs.add("ret %r")
    val differ = IrBlock("differ")
    differ.instrs.add("ret %r")
    wf.blocks.add(differ)
    return wf
}

private fun structHashFn(c: ClassSym): IrFunction {
    val self = irTypeOf(c.type)
    val wf = IrFunction("${c.irBase()}::__structHash", "u64", false)
    wf.meta = metaLine(classVisibility(c), "structHash", c.irBase(), "")
    wf.params.add(IrReg("a", self))
    wf.locals.add(IrReg("r", "u64"))
    val entry = IrBlock("entry")
    wf.blocks.add(entry)
    val own = declaredMethod(c, "hashCode")
    if (own != null) {
        wf.locals.add(IrReg("self", byrefIr(c.type)))
        entry.instrs.add("%self = ref.local %a")
        entry.instrs.add("%r = call ${irFunctionRef(own)}(%self)")
        entry.instrs.add("ret %r")
        return wf
    }
    // As the runtime's: 1, then h * 31 + hash(field).
    wf.locals.add(IrReg("h", "i64"))
    wf.locals.add(IrReg("k", "i64"))
    wf.locals.add(IrReg("s", "i64"))
    entry.instrs.add("%h = const.i64 1")
    entry.instrs.add("%k = const.i64 31")
    for (i in 0 until c.props.size()) {
        loadStructField(wf, entry, c, c.props[i], "a", "x$i")
        entry.instrs.add("%r = call.t Any::hashCode[](%x$i)")
        entry.instrs.add("%s = u64.to.i64 %r")
        entry.instrs.add("%h = mul.i64 %h, %k")
        entry.instrs.add("%h = add.i64 %h, %s")
    }
    entry.instrs.add("%r = i64.to.u64 %h")
    entry.instrs.add("ret %r")
    return wf
}

// The box of struct `c`: a class under ValueType whose Any methods forward to
// the struct's.
internal fun boxClass(program: Program, c: ClassSym, out: ArrayList<IrFunction>): IrClass {
    val parent = program.valueTypeClass!!
    val self = irTypeOf(c.type)
    val box = boxClassName(self)
    val boxRef = "ref<$box>"
    val ic = IrClass(box, false, false, classIrRef(parent))
    ic.meta = metaLine(classVisibility(c), "structBox", c.irBase(), "")
    ic.fields.add(IrField("value", self, false))
    for (vs in parent.vtable) {
        val ret = irTypeOf(vs.decl.ret!!)
        var imp = vs.impl.irName
        var impRef = irFunctionRef(vs.impl)
        var generated = false
        if (vs.decl.name == "equals" || vs.decl.name == "hashCode" || vs.decl.name == "toString") {
            generated = true
            imp = "$box::${vs.decl.name}"
            val wf = IrFunction(imp, ret, false)
            wf.meta = ic.meta
            wf.params.add(IrReg("this", boxRef))
            wf.locals.add(IrReg("r", ret))
            val entry = IrBlock("entry")
            wf.blocks.add(entry)
            if (vs.name == "toString") {
                wf.locals.add(IrReg("v", byrefIr(c.type)))
                entry.instrs.add("%v = ref.field %this, $box::value")
                entry.instrs.add("%r = call ${irFunctionRef(c.methodsByName["toString"]!!)}(%v)")
                entry.instrs.add("ret %r")
            } else if (vs.name == "hashCode") {
                wf.locals.add(IrReg("v", self))
                entry.instrs.add("%v = field.load.t %this, $box::value")
                entry.instrs.add("%r = call.t Any::hashCode[](%v)")
                entry.instrs.add("ret %r")
            } else {
                wf.params.add(IrReg("other", "ref<Any>"))
                wf.locals.add(IrReg("o", boxRef))
                wf.locals.add(IrReg("a", self))
                wf.locals.add(IrReg("b", self))
                entry.instrs.add("%r = is.type %other, $boxRef")
                entry.instrs.add("br %r, same, differ")
                val same = IrBlock("same")
                same.instrs.add("%o = cast %other, $boxRef")
                same.instrs.add("%a = field.load.t %this, $box::value")
                same.instrs.add("%b = field.load.t %o, $box::value")
                same.instrs.add("%r = call.t Any::equals[ref<Any>](%a, %b)")
                same.instrs.add("ret %r")
                val differ = IrBlock("differ")
                differ.instrs.add("ret %r")
                wf.blocks.add(same)
                wf.blocks.add(differ)
            }
            val genSig = ArrayList<String>()
            genSig.add(boxRef)
            if (vs.decl.name == "equals") genSig.add("ref<Any>")
            impRef = "${imp}${openIrSignature(genSig)}"
            out.add(wf)
        }
        if (generated) ic.overrides.add(IrOverride(irDeclaringClass(vs.decl), vs.decl.definition().name, irVirtualSig(vs.decl), impRef))
    }
    return ic
}
