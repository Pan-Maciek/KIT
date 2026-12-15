// Struct layout helpers, ValueType methods, and struct box classes.

// The class of the boxes of the struct of IR type `struct<S>`: `S.__box`, or for
// `struct<Pair<i32, i64>>` the instantiation `Pair.__box<i32, i64>`.
internal fun boxClassName(structIr: String): String {
    val parts = irClassText(structIr.substring(7, structIr.length - 1))
    return IrQualName("${parts.base}.__box", parts.args).render()
}

// Whether struct `c` or one nested in it declares its own equality (`hash`:
// its own `hashCode`), or holds references, which the runtime's field by field
// one cannot compare by `equals`: then kitc generates the function.
private fun hasCustomEquality(c: ClassSym, hash: Boolean): Boolean {
    if (declaredMethod(c, if (hash) "hashCode" else "__equals") != null) return true
    if (c.structHasRefs || c.genericDef != null) return true  // a generic struct always has them (arguments may be references)
    for (p in c.props) {
        if (p.isAccessor()) continue  // computed: not a field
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
    val self = irTypeValueOf(c.type)
    val byref = byrefIr(c.type)
    for (name in valueTypeMethodNames()) {
        val m = c.methodsByName[name] ?: continue
        if (!m.synthetic) continue
        val wf = IrFunction(m.irName, irTypeValueOf(m.ret!!), false)
        wf.typeParams = irTypeParams(c.typeParams, 0)
        wf.meta = IrMeta(classVisibility(c), GeneratedKind.StructMethod, c.irBase(), "")
        wf.params.add(IrReg("this", byref))
        wf.locals.add(IrReg("r", irTypeValueOf(m.ret!!)))
        val entry = IrBlock("entry")
        if (name == "toString") {
            var shown = c.irBase()
            val close = shown.indexOf("]")  // '[module]'
            if (close >= 0) shown = shown.substring(close + 1, shown.length)
            entry.add(IrConst("r", "const.str", IrStrImm(shown)))
        } else {
            wf.locals.add(IrReg("v", self))
            entry.add(IrUnary("v", "ref.load.t", "this"))
            if (name == "equals") {
                wf.params.add(IrReg("other", self))
                entry.add(IrCall("r", "call.t", irAnyTarget("equals", irAnyList()), irArgs2("v", "other")))
            } else {
                entry.add(IrCall("r", "call.t", irAnyTarget("hashCode", ArrayList<IrType>()), irArgs("v")))
            }
        }
        entry.add(IrRet("r"))
        wf.blocks.add(entry)
        out.add(wf)
    }
    if (hasCustomEquality(c, false)) {
        val fn = structEqualsFn(c)
        val eqParts = ArrayList<IrType>()
        eqParts.add(self)
        eqParts.add(self)
        st.equals = IrDeclTarget(IrQualName(fn.name, ArrayList<IrType>()), IrSignature(eqParts))
        out.add(fn)
    }
    if (hasCustomEquality(c, true)) {
        val fn = structHashFn(c)
        st.hash = IrDeclTarget(IrQualName(fn.name, ArrayList<IrType>()), IrSignature(irOneList(self)))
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
    wf.locals.add(IrReg(dst, irTypeValueOf(t)))
    b.add(IrUnary("${dst}_in", "ref.local", a))
    b.add(IrFieldOp("${dst}_at", "ref.field", "${dst}_in", IrMemberRef(classIrRef(c), p.name)))
    b.add(IrUnary(dst, "ref.load.${storageSuffixOf(t)}", "${dst}_at"))
}

private fun structEqualsFn(c: ClassSym): IrFunction {
    val self = irTypeValueOf(c.type)
    val wf = IrFunction("${c.irBase()}::__structEquals", IrNamed("bool", false), false)
    wf.typeParams = irTypeParams(c.typeParams, 0)
    wf.meta = IrMeta(classVisibility(c), GeneratedKind.StructEquals, c.irBase(), "")
    wf.params.add(IrReg("a", self))
    wf.params.add(IrReg("b", self))
    wf.locals.add(IrReg("r", IrNamed("bool", false)))
    var cur = IrBlock("entry")
    wf.blocks.add(cur)
    val own = declaredMethod(c, "__equals")
    if (own != null) {
        wf.locals.add(IrReg("self", byrefIr(c.type)))
        cur.add(IrUnary("self", "ref.local", "a"))
        cur.add(IrCall("r", "call", irCallTarget(own), irArgs2("self", "b")))
        cur.add(IrRet("r"))
        return wf
    }
    for (i in 0 until c.props.size()) {
        val p = c.props[i]
        if (p.isAccessor()) continue
        loadStructField(wf, cur, c, p, "a", "x$i")
        loadStructField(wf, cur, c, p, "b", "y$i")
        cur.add(IrCall("r", "call.t", irAnyTarget("equals", irAnyList()), irArgs2("x$i", "y$i")))
        cur.add(IrBr("r", "next$i", "differ"))
        cur = IrBlock("next$i")
        wf.blocks.add(cur)
    }
    cur.add(IrRet("r"))
    val differ = IrBlock("differ")
    differ.add(IrRet("r"))
    wf.blocks.add(differ)
    return wf
}

private fun structHashFn(c: ClassSym): IrFunction {
    val self = irTypeValueOf(c.type)
    val wf = IrFunction("${c.irBase()}::__structHash", IrNamed("u64", false), false)
    wf.typeParams = irTypeParams(c.typeParams, 0)
    wf.meta = IrMeta(classVisibility(c), GeneratedKind.StructHash, c.irBase(), "")
    wf.params.add(IrReg("a", self))
    wf.locals.add(IrReg("r", IrNamed("u64", false)))
    val entry = IrBlock("entry")
    wf.blocks.add(entry)
    val own = declaredMethod(c, "hashCode")
    if (own != null) {
        wf.locals.add(IrReg("self", byrefIr(c.type)))
        entry.add(IrUnary("self", "ref.local", "a"))
        entry.add(IrCall("r", "call", irCallTarget(own), irArgs("self")))
        entry.add(IrRet("r"))
        return wf
    }
    // As the runtime's: 1, then h * 31 + hash(field).
    wf.locals.add(IrReg("h", IrNamed("i64", false)))
    wf.locals.add(IrReg("k", IrNamed("i64", false)))
    wf.locals.add(IrReg("s", IrNamed("i64", false)))
    entry.add(IrConst("h", "const.i64", irInt(1L)))
    entry.add(IrConst("k", "const.i64", irInt(31L)))
    for (i in 0 until c.props.size()) {
        if (c.props[i].isAccessor()) continue
        loadStructField(wf, entry, c, c.props[i], "a", "x$i")
        entry.add(IrCall("r", "call.t", irAnyTarget("hashCode", ArrayList<IrType>()), irArgs("x$i")))
        entry.add(IrUnary("s", "u64.to.i64", "r"))
        entry.add(IrBinary("h", "mul.i64", "h", irRegOperand("k")))
        entry.add(IrBinary("h", "add.i64", "h", irRegOperand("s")))
    }
    entry.add(IrUnary("r", "i64.to.u64", "h"))
    entry.add(IrRet("r"))
    return wf
}

// The box of struct `c`: a class under ValueType whose Any methods forward to
// the struct's.
internal fun boxClass(program: Program, c: ClassSym, out: ArrayList<IrFunction>): IrClass {
    val parent = program.valueTypeClass!!
    val self = irTypeOf(c.type)
    val box = boxClassName(self)  // `Pair.__box<#A, #B>` for a generic struct, whose box is generic too
    val boxBase = irClassText(box).base
    val boxRef = IrRefType(IrNamed(box, false), false)
    // With `Any` and `ValueType` traits, the box lists both as interfaces and has no parent.
    val traits = program.anyClass!!.isInterface
    val ic = IrClass(boxBase, false, false, if (traits) null else irClassName(parent))
    val anyImpl = IrIfaceImpl(irClassName(program.anyClass!!))
    ic.typeParams = irTypeParams(c.typeParams, 0)
    ic.meta = IrMeta(classVisibility(c), GeneratedKind.StructBox, c.irBase(), "")
    ic.fields.add(IrField("value", parseIrType(self), false))
    ic.boxOf = parseIrType(self)
    ic.boxField = "value"
    for (vs in (if (traits) program.anyClass!!.vtable else parent.vtable)) {
        val ret = irTypeValueOf(vs.decl.ret!!)
        var imp = vs.impl.irName
        var impRef: IrCallTarget = irFunctionTarget(vs.impl)
        var generated = false
        if (vs.decl.name == "equals" || vs.decl.name == "hashCode" || vs.decl.name == "toString") {
            generated = true
            imp = "$boxBase::${vs.decl.name}"
            val wf = IrFunction(imp, ret, false)
            wf.typeParams = irTypeParams(c.typeParams, c.typeParams.size())  // bound by the receiver
            wf.meta = ic.meta
            wf.params.add(IrReg("this", boxRef))
            wf.locals.add(IrReg("r", ret))
            val entry = IrBlock("entry")
            wf.blocks.add(entry)
            if (vs.name == "toString") {
                wf.locals.add(IrReg("v", byrefIr(c.type)))
                entry.add(IrFieldOp("v", "ref.field", "this", IrMemberRef(box, "value")))
                entry.add(IrCall("r", "call", irCallTarget(c.methodsByName["toString"]!!), irArgs("v")))
                entry.add(IrRet("r"))
            } else if (vs.name == "hashCode") {
                wf.locals.add(IrReg("v", parseIrType(self)))
                entry.add(IrFieldOp("v", "field.load.t", "this", IrMemberRef(box, "value")))
                entry.add(IrCall("r", "call.t", irAnyTarget("hashCode", ArrayList<IrType>()), irArgs("v")))
                entry.add(IrRet("r"))
            } else {
                wf.params.add(IrReg("other", irAnyType()))
                wf.locals.add(IrReg("o", boxRef))
                wf.locals.add(IrReg("a", parseIrType(self)))
                wf.locals.add(IrReg("b", parseIrType(self)))
                entry.add(IrTypeOp("r", "is.type", "other", boxRef))
                entry.add(IrBr("r", "same", "differ"))
                val same = IrBlock("same")
                same.add(IrTypeOp("o", "cast", "other", boxRef))
                same.add(IrFieldOp("a", "field.load.t", "this", IrMemberRef(box, "value")))
                same.add(IrFieldOp("b", "field.load.t", "o", IrMemberRef(box, "value")))
                same.add(IrCall("r", "call.t", irAnyTarget("equals", irAnyList()), irArgs2("a", "b")))
                same.add(IrRet("r"))
                val differ = IrBlock("differ")
                differ.add(IrRet("r"))
                wf.blocks.add(same)
                wf.blocks.add(differ)
            }
            val genSig = ArrayList<IrType>()
            genSig.add(IrRefType(IrNamed(box, false), false))
            if (vs.decl.name == "equals") genSig.add(IrRefType(IrNamed("Any", false), false))
            impRef = IrDeclTarget(IrQualName(imp, ArrayList<IrType>()), IrSignature(genSig))
            out.add(wf)
        }
        if (generated) {
            if (traits) anyImpl.entries.add(IrIfaceEntry(vs.decl.definition().name, irVirtualSignature(vs.decl), impRef))
            else ic.overrides.add(IrOverride(irDeclaringClass(vs.decl), vs.decl.definition().name, irVirtualSignature(vs.decl), impRef))
        }
    }
    if (traits) {
        ic.ifaceImpls.add(anyImpl)
        ic.ifaceImpls.add(IrIfaceImpl(irClassName(parent)))
    }
    return ic
}

// The box of primitive class `c`, as `Any`: its methods forward to those std
// declares on the primitive.
internal fun primitiveBox(program: Program, c: ClassSym, out: ArrayList<IrFunction>): IrClass {
    val top = program.anyClass!!
    val self = irTypeOf(c.type)
    val box = "${c.name}.__box"
    val boxRef = IrRefType(IrNamed(box, false), false)
    val traits = top.isInterface
    val ic = IrClass(box, false, false, if (traits) null else irClassName(top))
    val anyImpl = IrIfaceImpl(irClassName(top))
    ic.meta = IrMeta(Visibility.Internal, GeneratedKind.StructBox, c.name, "")
    ic.fields.add(IrField("value", parseIrType(self), false))
    ic.boxOf = parseIrType(self)
    ic.boxField = "value"
    val load = "field.load.${storageSuffix(self)}"
    val member = IrMemberRef(box, "value")
    for (vs in top.vtable) {
        val name = vs.decl.name
        if (name != "equals" && name != "hashCode" && name != "toString") continue
        val ret = irTypeValueOf(vs.decl.ret!!)
        val own = irFunctionTarget(c.methodsByName[name]!!)
        val imp = "$box::$name"
        val wf = IrFunction(imp, ret, false)
        wf.meta = ic.meta
        wf.params.add(IrReg("this", boxRef))
        wf.locals.add(IrReg("r", ret))
        wf.locals.add(IrReg("a", parseIrType(self)))
        val entry = IrBlock("entry")
        wf.blocks.add(entry)
        val genSig = ArrayList<IrType>()
        genSig.add(boxRef)
        if (name == "equals") {
            genSig.add(IrRefType(IrNamed("Any", false), false))
            wf.params.add(IrReg("other", irAnyType()))
            wf.locals.add(IrReg("o", boxRef))
            wf.locals.add(IrReg("b", parseIrType(self)))
            entry.add(IrTypeOp("r", "is.type", "other", boxRef))
            entry.add(IrBr("r", "same", "differ"))
            val same = IrBlock("same")
            same.add(IrTypeOp("o", "cast", "other", boxRef))
            same.add(IrFieldOp("a", load, "this", member))
            same.add(IrFieldOp("b", load, "o", member))
            same.add(IrCall("r", "call", own, irArgs2("a", "b")))
            same.add(IrRet("r"))
            val differ = IrBlock("differ")
            differ.add(IrRet("r"))
            wf.blocks.add(same)
            wf.blocks.add(differ)
        } else {
            entry.add(IrFieldOp("a", load, "this", member))
            entry.add(IrCall("r", "call", own, irArgs("a")))
            entry.add(IrRet("r"))
        }
        out.add(wf)
        val impRef = IrDeclTarget(IrQualName(imp, ArrayList<IrType>()), IrSignature(genSig))
        if (traits) anyImpl.entries.add(IrIfaceEntry(vs.decl.definition().name, irVirtualSignature(vs.decl), impRef))
        else ic.overrides.add(IrOverride(irDeclaringClass(vs.decl), vs.decl.definition().name, irVirtualSignature(vs.decl), impRef))
    }
    if (traits) ic.ifaceImpls.add(anyImpl)
    return ic
}
