// Struct layout helpers, ValueType methods, and struct box classes.

// The class of the boxes of the struct of IR type `struct<S>`: `S.__box`, or for
// `struct<Pair<i32, i64>>` the instantiation `Pair.__box<i32, i64>`.

import kit.collection.*
import kit.core.*

internal fun boxClassName(st: IrStructType): String {
    val parts = IrQualName.parse(st.name)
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
        val wf = IrFunction(m.irName, irTypeValueOf(m.ret!!), BindingKind.None)
        wf.typeParams = irTypeParams(c.typeParams, 0)
        wf.meta = IrMeta(classVisibility(c), GeneratedKind.StructMethod, c.irBase(), "")
        wf.params.add(IrReg("this", byref))
        wf.locals.add(IrReg("r", irTypeValueOf(m.ret!!)))
        val entry = IrBlock("entry")
        if (name == "toString") {
            var shown = c.irBase()
            val close = shown.indexOf("]")  // '[module]'
            if (close >= 0) shown = shown.substring(close + 1, shown.length)
            entry.add(IrConst("r", irOp(Opcode.ConstStr), IrStrImm(shown)))
        } else {
            wf.locals.add(IrReg("v", self))
            entry.add(IrUnary("v", irOp(Opcode.RefLoad, TypeKind.Param), "this"))
            if (name == "equals") {
                wf.params.add(IrReg("other", self))
                entry.add(IrCall("r", irOp(Opcode.CallT), IrMemberTarget.anyEquals(), IrArgs.of("v", "other")))
            } else {
                entry.add(IrCall("r", irOp(Opcode.CallT), IrMemberTarget.anyHashCode(), IrArgs.of("v")))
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
        st.equals = IrDeclTarget(IrQualName.simple(fn.name), IrSignature(eqParts))
        out.add(fn)
    }
    if (hasCustomEquality(c, true)) {
        val fn = structHashFn(c)
        st.hash = IrDeclTarget(IrQualName.simple(fn.name), IrSignature.one(self))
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
    b.add(IrUnary("${dst}_in", irOp(Opcode.RefLocal), a))
    b.add(IrFieldOp("${dst}_at", irOp(Opcode.RefField), "${dst}_in", IrMemberRef(classIrRef(c), p.name)))
    b.add(IrUnary(dst, irStorageOp(Opcode.RefLoad, t), "${dst}_at"))
}

private fun structEqualsFn(c: ClassSym): IrFunction {
    val self = irTypeValueOf(c.type)
    val wf = IrFunction("${c.irBase()}::__structEquals", IrNamed("bool", false), BindingKind.None)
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
        cur.add(IrUnary("self", irOp(Opcode.RefLocal), "a"))
        cur.add(IrCall("r", irOp(Opcode.Call), irCallTarget(own), IrArgs.of("self", "b")))
        cur.add(IrRet("r"))
        return wf
    }
    for (i in 0 until c.props.size()) {
        val p = c.props[i]
        if (p.isAccessor()) continue
        loadStructField(wf, cur, c, p, "a", "x$i")
        loadStructField(wf, cur, c, p, "b", "y$i")
        cur.add(IrCall("r", irOp(Opcode.CallT), IrMemberTarget.anyEquals(), IrArgs.of("x$i", "y$i")))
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
    val wf = IrFunction("${c.irBase()}::__structHash", IrNamed("u64", false), BindingKind.None)
    wf.typeParams = irTypeParams(c.typeParams, 0)
    wf.meta = IrMeta(classVisibility(c), GeneratedKind.StructHash, c.irBase(), "")
    wf.params.add(IrReg("a", self))
    wf.locals.add(IrReg("r", IrNamed("u64", false)))
    val entry = IrBlock("entry")
    wf.blocks.add(entry)
    val own = declaredMethod(c, "hashCode")
    if (own != null) {
        wf.locals.add(IrReg("self", byrefIr(c.type)))
        entry.add(IrUnary("self", irOp(Opcode.RefLocal), "a"))
        entry.add(IrCall("r", irOp(Opcode.Call), irCallTarget(own), IrArgs.of("self")))
        entry.add(IrRet("r"))
        return wf
    }
    // As the runtime's: 1, then h * 31 + hash(field).
    wf.locals.add(IrReg("h", IrNamed("i64", false)))
    wf.locals.add(IrReg("k", IrNamed("i64", false)))
    wf.locals.add(IrReg("s", IrNamed("i64", false)))
    entry.add(IrConst("h", irOp(Opcode.ConstI64), IrIntImm(1L)))
    entry.add(IrConst("k", irOp(Opcode.ConstI64), IrIntImm(31L)))
    for (i in 0 until c.props.size()) {
        if (c.props[i].isAccessor()) continue
        loadStructField(wf, entry, c, c.props[i], "a", "x$i")
        entry.add(IrCall("r", irOp(Opcode.CallT), IrMemberTarget.anyHashCode(), IrArgs.of("x$i")))
        entry.add(IrUnary("s", irOp(Opcode.U64ToI64), "r"))
        entry.add(IrBinary("h", irOp(Opcode.Mul, TypeKind.I64), "h", IrOperand.reg("k")))
        entry.add(IrBinary("h", irOp(Opcode.Add, TypeKind.I64), "h", IrOperand.reg("s")))
    }
    entry.add(IrUnary("r", irOp(Opcode.I64ToU64), "h"))
    entry.add(IrRet("r"))
    return wf
}

// The box of struct `c`: a class under ValueType whose Any methods forward to
// the struct's.
internal fun boxClass(program: Program, c: ClassSym, out: ArrayList<IrFunction>): IrClass {
    val any = program.anyClass!!
    val parent = program.valueTypeClass!!
    val self = irTypeOf(c.type)
    val box = boxClassName(self as IrStructType)  // `Pair.__box<#A, #B>` for a generic struct, whose box is generic too
    val boxBase = IrQualName.parse(box).base
    val boxRef = IrRefType(IrNamed(box, false), false)
    val ic = IrClass(boxBase, false, false, null)
    val anyImpl = IrIfaceImpl(LowerNames.ofClass(any))
    ic.typeParams = irTypeParams(c.typeParams, 0)
    ic.meta = IrMeta(classVisibility(c), GeneratedKind.StructBox, c.irBase(), "")
    ic.fields.add(IrField("value", self, false))
    ic.boxOf = self
    ic.boxField = "value"
    for (vs in any.vtable) {
        val ret = irTypeValueOf(vs.decl.ret!!)
        var imp = vs.impl.irName
        var impRef: IrCallTarget = irFunctionTarget(vs.impl)
        var generated = false
        if (vs.decl.name == "equals" || vs.decl.name == "hashCode" || vs.decl.name == "toString") {
            generated = true
            imp = "$boxBase::${vs.decl.name}"
            val wf = IrFunction(imp, ret, BindingKind.None)
            wf.typeParams = irTypeParams(c.typeParams, c.typeParams.size())  // bound by the receiver
            wf.meta = ic.meta
            wf.params.add(IrReg("this", boxRef))
            wf.locals.add(IrReg("r", ret))
            val entry = IrBlock("entry")
            wf.blocks.add(entry)
            if (vs.name == "toString") {
                wf.locals.add(IrReg("v", byrefIr(c.type)))
                entry.add(IrFieldOp("v", irOp(Opcode.RefField), "this", IrMemberRef(box, "value")))
                entry.add(IrCall("r", irOp(Opcode.Call), irCallTarget(c.methodsByName["toString"]!!), IrArgs.of("v")))
                entry.add(IrRet("r"))
            } else if (vs.name == "hashCode") {
                wf.locals.add(IrReg("v", self))
                entry.add(IrFieldOp("v", irOp(Opcode.FieldLoad, TypeKind.Param), "this", IrMemberRef(box, "value")))
                entry.add(IrCall("r", irOp(Opcode.CallT), IrMemberTarget.anyHashCode(), IrArgs.of("v")))
                entry.add(IrRet("r"))
            } else {
                wf.params.add(IrReg("other", IrRefType.any()))
                wf.locals.add(IrReg("o", boxRef))
                wf.locals.add(IrReg("a", self))
                wf.locals.add(IrReg("b", self))
                entry.add(IrTypeOp("r", irOp(Opcode.IsType), "other", boxRef))
                entry.add(IrBr("r", "same", "differ"))
                val same = IrBlock("same")
                same.add(IrTypeOp("o", irOp(Opcode.Cast), "other", boxRef))
                same.add(IrFieldOp("a", irOp(Opcode.FieldLoad, TypeKind.Param), "this", IrMemberRef(box, "value")))
                same.add(IrFieldOp("b", irOp(Opcode.FieldLoad, TypeKind.Param), "o", IrMemberRef(box, "value")))
                same.add(IrCall("r", irOp(Opcode.CallT), IrMemberTarget.anyEquals(), IrArgs.of("a", "b")))
                same.add(IrRet("r"))
                val differ = IrBlock("differ")
                differ.add(IrRet("r"))
                wf.blocks.add(same)
                wf.blocks.add(differ)
            }
            val genSig = ArrayList<IrType>()
            genSig.add(IrRefType(IrNamed(box, false), false))
            if (vs.decl.name == "equals") genSig.add(IrRefType(IrNamed("Any", false), false))
            impRef = IrDeclTarget(IrQualName.simple(imp), IrSignature(genSig))
            out.add(wf)
        }
        if (generated) {
            anyImpl.entries.add(IrIfaceEntry(vs.decl.definition().name, irVirtualSignature(vs.decl), impRef))
        }
    }
    ic.ifaceImpls.add(anyImpl)
    ic.ifaceImpls.add(IrIfaceImpl(LowerNames.ofClass(parent)))
    return ic
}

// The box of primitive class `c`, as `Any`: its methods forward to those std
// declares on the primitive.
internal fun primitiveBox(program: Program, c: ClassSym, out: ArrayList<IrFunction>): IrClass {
    val top = program.anyClass!!
    val self = irTypeOf(c.type)
    val box = "${c.name}.__box"
    val boxRef = IrRefType(IrNamed(box, false), false)
    val ic = IrClass(box, false, false, null)
    val anyImpl = IrIfaceImpl(LowerNames.ofClass(top))
    ic.meta = IrMeta(Visibility.Internal, GeneratedKind.StructBox, c.name, "")
    ic.fields.add(IrField("value", self, false))
    ic.boxOf = self
    ic.boxField = "value"
    val load = irStorageOp(Opcode.FieldLoad, self)
    val member = IrMemberRef(box, "value")
    for (vs in top.vtable) {
        val name = vs.decl.name
        if (name != "equals" && name != "hashCode" && name != "toString") continue
        val ret = irTypeValueOf(vs.decl.ret!!)
        val own = irFunctionTarget(c.methodsByName[name]!!)
        val imp = "$box::$name"
        val wf = IrFunction(imp, ret, BindingKind.None)
        wf.meta = ic.meta
        wf.params.add(IrReg("this", boxRef))
        wf.locals.add(IrReg("r", ret))
        wf.locals.add(IrReg("a", self))
        val entry = IrBlock("entry")
        wf.blocks.add(entry)
        val genSig = ArrayList<IrType>()
        genSig.add(boxRef)
        if (name == "equals") {
            genSig.add(IrRefType(IrNamed("Any", false), false))
            wf.params.add(IrReg("other", IrRefType.any()))
            wf.locals.add(IrReg("o", boxRef))
            wf.locals.add(IrReg("b", self))
            entry.add(IrTypeOp("r", irOp(Opcode.IsType), "other", boxRef))
            entry.add(IrBr("r", "same", "differ"))
            val same = IrBlock("same")
            same.add(IrTypeOp("o", irOp(Opcode.Cast), "other", boxRef))
            same.add(IrFieldOp("a", load, "this", member))
            same.add(IrFieldOp("b", load, "o", member))
            same.add(IrCall("r", irOp(Opcode.Call), own, IrArgs.of("a", "b")))
            same.add(IrRet("r"))
            val differ = IrBlock("differ")
            differ.add(IrRet("r"))
            wf.blocks.add(same)
            wf.blocks.add(differ)
        } else {
            entry.add(IrFieldOp("a", load, "this", member))
            entry.add(IrCall("r", irOp(Opcode.Call), own, IrArgs.of("a")))
            entry.add(IrRet("r"))
        }
        out.add(wf)
        val impRef = IrDeclTarget(IrQualName.simple(imp), IrSignature(genSig))
        anyImpl.entries.add(IrIfaceEntry(vs.decl.definition().name, irVirtualSignature(vs.decl), impRef))
    }
    ic.ifaceImpls.add(anyImpl)
    return ic
}
