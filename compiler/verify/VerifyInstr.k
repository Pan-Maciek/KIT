// Per-opcode IR instruction verification: reference, member, type, global,
// heap, call and closure operations.

import kit.collection.*
import kit.core.*

private fun checkReg(vc: VerifyContext, r: Int, role: String): Boolean {
    if (r == kImgNoReg) {
        vc.error("missing $role register")
        return false
    }
    if (r !in 0..<vc.fn!!.regs.size()) {
        vc.error("$role register index $r out of range")
        return false
    }
    return true
}

private fun regType(vc: VerifyContext, r: Int): IrType = vc.fn!!.regs[r].type

private fun checkTyped(vc: VerifyContext, r: Int, want: IrType, role: String): Boolean {
    if (!checkReg(vc, r, role)) return false
    val got = regType(vc, r)
    if (!verifyIsSubtype(vc, got, want)) {
        vc.error("$role %${vc.fn!!.regs[r].name} has type ${got.render()}, expected ${want.render()}")
        return false
    }
    return true
}

private fun checkKind(vc: VerifyContext, r: Int, want: TypeKind, role: String, isDst: Boolean): Boolean {
    if (!checkReg(vc, r, role)) return false
    if (want == TypeKind.Void) return true
    val got = regType(vc, r)
    val gotKind = verifyTypeKindOf(got)
    val fits = if (isDst) verifyWidens(want, gotKind) else verifyWidens(gotKind, want)
    if (!fits && !(want == TypeKind.Ref && verifyKnownRef(vc.ctx, got))) {
        val wantName = if (want == TypeKind.Ref) "a ref type" else want.text
        vc.error("$role %${vc.fn!!.regs[r].name} has type ${got.render()}, expected $wantName")
        return false
    }
    return true
}

private fun checkBlock(vc: VerifyContext, b: Int, role: String) {
    if (b !in 0..<vc.fn!!.blocks.size()) {
        vc.error("$role block index $b out of range")
    }
}

// A call to a fallible target is a `.try` terminator with two successors and
// a register for the error; any other call has a target that cannot fail.
private fun checkCallFallibility(vc: VerifyContext, ins: ImgInstr, fallible: Boolean, what: String) {
    val name = ins.info.name
    if (isTryCall(ins.op) && !fallible) vc.error("'$name' needs a fallible target, $what is not")
    if (!isTryCall(ins.op) && fallible) vc.error("$what is fallible: '$name' cannot call it (use '$name.try')")
}

private fun checkErrorEdges(vc: VerifyContext, ins: ImgInstr, ci: ImgCall) {
    if (!isTryCall(ins.op)) {
        if (ci.errReg != null) vc.error("'${ins.info.name}' cannot have an error edge")
        return
    }
    val err = ci.errReg
    if (err == null) {
        vc.error("'${ins.info.name}' has no error edge")
        return
    }
    checkBlock(vc, ci.okBlock, "ok target")
    checkBlock(vc, ci.errBlock, "error target")
    if (ci.okBlock == ci.errBlock) vc.error("the ok and error targets must differ")
    if (checkReg(vc, err, "error") && !verifyIsErrorRef(regType(vc, err))) {
        vc.error("error register %${vc.fn!!.regs[err].name} has type ${regType(vc, err).render()}, " +
            "expected ref or ref<Error>")
    }
}

private fun checkNoImm(vc: VerifyContext, ins: ImgInstr) {
    if (ins.immB) vc.error("immediate operand not allowed here")
}

private fun checkOptional(vc: VerifyContext, r: Int, role: String): IrType? {
    if (!checkReg(vc, r, role)) return null
    val t = regType(vc, r)
    if (!verifyIsNullable(t)) {
        vc.error("$role %${vc.fn!!.regs[r].name} has type ${t.render()}, expected a nullable type")
        return null
    }
    return t
}

// `opt.none`, `opt.lift`, `opt.is_none` and `opt.unwrap`.
private fun verifyOpt(vc: VerifyContext, ins: ImgInstr) {
    checkNoImm(vc, ins)
    when (ins.op) {
        Opcode.OptNone -> {
            checkOptional(vc, ins.dst, "destination")
        }
        Opcode.OptLift -> {
            val to = checkOptional(vc, ins.dst, "destination")
            if (to == null || !checkReg(vc, ins.a, "operand")) return
            val from = regType(vc, ins.a)
            // An already optional operand stays as it is.
            if (!verifyIsSubtype(vc, from, to) && !verifyIsSubtype(vc, from, verifyNonNull(to))) {
                vc.error("operand %${vc.fn!!.regs[ins.a].name} has type ${from.render()}, expected ${verifyNonNull(to).render()}")
            }
        }
        Opcode.OptIsNone -> {
            checkOptional(vc, ins.a, "operand")
            checkTyped(vc, ins.dst, IrNamed("bool", false), "destination")
        }
        else -> {
            val from = checkOptional(vc, ins.a, "operand")
            if (from == null || !checkReg(vc, ins.dst, "destination")) return
            val payload = verifyNonNull(from)
            if (!verifyIsSubtype(vc, payload, regType(vc, ins.dst))) {
                vc.error("destination %${vc.fn!!.regs[ins.dst].name} has type ${regType(vc, ins.dst).render()}, expected ${payload.render()}")
            }
        }
    }
}

private fun instrStorageKind(ins: ImgInstr): TypeKind {
    val op = ins.op
    return when (op) {
        Opcode.FieldLoad, Opcode.FieldStore, Opcode.ArrayNew,
        Opcode.ArrayLoad, Opcode.ArrayStore, Opcode.GlobalLoad,
        Opcode.FieldArrayLoad, Opcode.FieldArrayStore,
        Opcode.GlobalStore, Opcode.RefLoad, Opcode.RefStore -> ins.mod
        else -> TypeKind.Void
    }
}

fun verifyInstr(vc: VerifyContext, ins: ImgInstr) {
    val fn = vc.fn!!
    if (irOpLookup(ins.op, ins.mod) == null) {
        vc.error("invalid opcode modifier")
        return
    }
    val info = ins.info
    if (isInternalOp(ins.op)) {
        vc.error("'${info.name}' is a runtime-internal opcode")
        return
    }
    if (usesConstPool(info, ins.immB) && (ins.imm !in 0..<fn.consts.size())) {
        vc.error("constant pool index out of range")
    }

    if (when (ins.op) { Opcode.OptNone, Opcode.OptLift, Opcode.OptIsNone, Opcode.OptUnwrap -> true; else -> false }) {
        verifyOpt(vc, ins)
        return
    }

    val shape = info.shape
    when (shape) {
        Shape.Const -> {
            if (ins.op == Opcode.Default) {
                if (checkReg(vc, ins.dst, "destination") && verifyIsByref(regType(vc, ins.dst))) {
                    vc.error("a byref has no default value")
                }
                checkNoImm(vc, ins)
                if (ins.imm != 0) vc.error("'default' takes no operand")
                return
            }
            checkKind(vc, ins.dst, info.result, "destination", true)
            if (ins.op == Opcode.ConstNull && ins.dst in 0..<fn.regs.size()) {
                val dt = regType(vc, ins.dst)
                if (verifyKnownRef(vc.ctx, dt) && !verifyIsNullable(dt)) {
                    vc.error("const.null into non-null register %${fn.regs[ins.dst].name} of type ${dt.render()}")
                }
            }
            if (ins.op == Opcode.ConstBool && ins.imm != 0 && ins.imm != 1) {
                vc.error("bool constant must be 0 or 1")
            }
            checkNoImm(vc, ins)
        }
        Shape.Mov -> {
            checkNoImm(vc, ins)
            if (checkReg(vc, ins.dst, "destination") && checkReg(vc, ins.a, "source") &&
                !verifyIsSubtype(vc, regType(vc, ins.a), regType(vc, ins.dst))) {
                vc.error("mov between different types (${regType(vc, ins.dst).render()} <- ${regType(vc, ins.a).render()})")
            }
        }
        Shape.Unary -> {
            checkNoImm(vc, ins)
            var skipDstKind = false
            if (ins.op == Opcode.NonNull && ins.dst in 0..<fn.regs.size() &&
                ins.a in 0..<fn.regs.size()) {
                val dt = regType(vc, ins.dst)
                if (dt is IrParamType && !dt.nullable && verifyTypeEquals(regType(vc, ins.a), verifyOrNull(dt))) {
                    skipDstKind = true
                }
            }
            if (!skipDstKind) checkKind(vc, ins.dst, info.result, "destination", true)
            if (checkKind(vc, ins.a, info.a, "operand", false) && ins.op == Opcode.NonNull && checkReg(vc, ins.dst, "destination")) {
                val nn = verifyNonNull(regType(vc, ins.a))
                if (!verifyIsSubtype(vc, nn, regType(vc, ins.dst))) {
                    vc.error("destination %${fn.regs[ins.dst].name} has type ${regType(vc, ins.dst).render()}, expected ${nn.render()}")
                }
            }
        }
        Shape.Binary, Shape.Store -> {
            if (shape == Shape.Binary) {
                if (ins.op != Opcode.ArrayLoad && ins.op != Opcode.FieldArrayLoad) {
                    checkKind(vc, ins.dst, info.result, "destination", true)
                }
            } else if (ins.dst != kImgNoReg) {
                vc.error("store has no destination")
            }
            checkKind(vc, ins.a, info.a, "first operand", false)
            if (ins.immB) {
                if (info.b == TypeKind.Ref) vc.error("ref operands cannot be immediates")
                if (info.b == TypeKind.Bool && ins.imm != 0 && ins.imm != 1) vc.error("bool immediate must be 0 or 1")
            } else {
                checkKind(vc, ins.b, info.b, "second operand", false)
            }
            if (shape == Shape.Store && ins.op != Opcode.ArrayStore && ins.op != Opcode.FieldArrayStore) {
                checkKind(vc, ins.c, info.c, "value operand", false)
            }
        }
        Shape.Call -> {
            checkNoImm(vc, ins)
            verifyCall(vc, ins)
            checkNotImmortalInit(vc, ins)
        }
        Shape.Jmp -> {
            checkNoImm(vc, ins)
            if (ins.dst != kImgNoReg) vc.error("jmp has no destination")
            checkBlock(vc, ins.b, "target")
        }
        Shape.Br -> {
            checkNoImm(vc, ins)
            if (ins.dst != kImgNoReg) vc.error("br has no destination")
            checkTyped(vc, ins.a, IrNamed("bool", false), "branch condition")
            checkBlock(vc, ins.b, "then")
            checkBlock(vc, ins.c, "else")
        }
        Shape.Switch -> {
            checkNoImm(vc, ins)
            if (ins.dst != kImgNoReg) vc.error("switch has no destination")
            if (checkReg(vc, ins.a, "switch scrutinee")) {
                val got = regType(vc, ins.a)
                val gk = verifyTypeKindOf(got)
                if (gk != TypeKind.U32 && !verifyWidens(gk, TypeKind.I32)) {
                    vc.error("switch scrutinee %${fn.regs[ins.a].name} has type ${got.render()}, expected i32/u32/char")
                }
            }
            if (ins.imm !in 0..<fn.switches.size()) {
                vc.error("switch side-table index out of range")
            } else {
                val sw = fn.switches[ins.imm]
                checkBlock(vc, sw.defaultBlock, "default")
                val seen = HashSet<Int>()
                for (c in sw.cases) {
                    checkBlock(vc, c.target, "case")
                    if (!seen.add(c.value)) vc.error("duplicate switch case key ${c.value}")
                }
            }
        }
        Shape.Ret -> {
            checkNoImm(vc, ins)
            if (ins.dst != kImgNoReg) vc.error("${info.name} has no destination")
            if (ins.op == Opcode.RetErr) {
                if (!fn.fallible) vc.error("'ret.err' is only allowed in a fallible function")
                if (checkReg(vc, ins.a, "error")) {
                    val t = regType(vc, ins.a)
                    if (!verifyKnownRef(vc.ctx, t) || verifyIsNullable(t)) {
                        vc.error("'ret.err' needs a non-null ref, %${fn.regs[ins.a].name} has type ${t.render()}")
                    }
                }
            } else if (ins.op == Opcode.Throw) {
                if (checkReg(vc, ins.a, "exception")) {
                    val t = regType(vc, ins.a)
                    if (!verifyKnownRef(vc.ctx, t) || verifyIsNullable(t)) {
                        vc.error("'throw' needs a non-null ref, %${fn.regs[ins.a].name} has type ${t.render()}")
                    }
                }
            } else if (verifyIsVoid(fn.ret)) {
                if (ins.a != kImgNoReg) vc.error("void function cannot return a value")
            } else if (ins.a == kImgNoReg) {
                vc.error("missing return value of type ${fn.ret.render()}")
            } else {
                checkTyped(vc, ins.a, fn.ret, "return value")
            }
        }
        Shape.ConstStr -> {
            checkNoImm(vc, ins)
            val refStr = verifyRefString()
            if (checkReg(vc, ins.dst, "destination") && !verifyIsSubtype(vc, refStr, regType(vc, ins.dst))) {
                vc.error("destination %${fn.regs[ins.dst].name} has type ${regType(vc, ins.dst).render()}, expected ${refStr.render()}")
            }
            if (ins.imm !in 0..<fn.strings.size()) vc.error("string literal index out of range")
        }
        Shape.Trap -> {
            checkNoImm(vc, ins)
            if (ins.dst != kImgNoReg) vc.error("trap has no destination")
            if (ins.imm !in 0..<fn.strings.size()) vc.error("string literal index out of range")
        }
        Shape.New, Shape.FieldLoad, Shape.FieldStore -> {
            checkNoImm(vc, ins)
            verifyMemberOp(vc, ins, info)
        }
        Shape.GlobalLoad, Shape.GlobalStore -> {
            checkNoImm(vc, ins)
            verifyGlobalOp(vc, ins, info)
        }
        Shape.TypeOp -> {
            checkNoImm(vc, ins)
            verifyTypeOp(vc, ins)
        }
        Shape.Effect -> {
            checkNoImm(vc, ins)
            if (ins.dst != kImgNoReg) vc.error("'${info.name}' has no destination")
            checkKind(vc, ins.a, info.a, "operand", false)
        }
        Shape.ClosureNew -> {
            checkNoImm(vc, ins)
            verifyClosureNew(vc, ins)
            checkNotImmortalInit(vc, ins)
        }
        Shape.ClosureCap -> {
            checkNoImm(vc, ins)
            verifyClosureCap(vc, ins)
        }
        Shape.ClosureCall -> {
            checkNoImm(vc, ins)
            verifyClosureCall(vc, ins)
        }
        Shape.RefStore -> {
            checkNoImm(vc, ins)
            if (ins.dst != kImgNoReg) vc.error("ref.store has no destination")
            checkReg(vc, ins.a, "byref operand")
            checkReg(vc, ins.c, "value operand")
        }
    }

    verifyHeapTypes(vc, ins)
    verifyRefOp(vc, ins)
}

private fun byrefOperand(vc: VerifyContext, r: Int, role: String): IrByrefType? {
    val fn = vc.fn!!
    if (r !in 0..<fn.regs.size()) return null
    val t = regType(vc, r)
    if (!(t is IrByrefType)) {
        vc.error("$role %${fn.regs[r].name} has type ${t.render()}, expected a byref")
        return null
    }
    return t
}

// What a byref to storage of type `t` points at: for `struct<S>?`, the struct inside it (at offset 0).
private fun pointee(t: IrType): IrType = if (t is IrStructType) IrStructType(t.name, false) else t

// `wantElem` is the storage addressed; a byref to a `struct<S>?` may also be to the struct in it.
private fun checkByrefDst(vc: VerifyContext, r: Int, wantElem: IrType) {
    if (!checkReg(vc, r, "destination")) return
    val want = IrByrefType(wantElem)
    val got = regType(vc, r)
    if (!verifyTypeEquals(got, want) && !verifyTypeEquals(got, IrByrefType(pointee(wantElem)))) {
        vc.error("destination %${vc.fn!!.regs[r].name} has type ${got.render()}, expected ${want.render()}")
    }
}

private fun verifyRefOp(vc: VerifyContext, ins: ImgInstr) {
    val fn = vc.fn!!
    val op = ins.op
    when (op) {
        Opcode.RefLocal -> {
            if (!checkReg(vc, ins.a, "operand")) return
            val at = regType(vc, ins.a)
            if (!(at is IrStructType)) {
                vc.error("'ref.local' needs a struct register, got ${at.render()}")
                return
            }
            checkByrefDst(vc, ins.dst, at)
        }
        Opcode.RefElem, Opcode.RefView -> {
            if (ins.a !in 0..<fn.regs.size() || !verifyIsRef(regType(vc, ins.a))) return
            val arr = regType(vc, ins.a)
            if (!verifyIsArray(arr) || verifyArrayKind(arr) != ArrayKind.Mutable) {
                vc.error("'${ins.info.name}' needs a mutable array, got ${arr.render()}")
                return
            }
            val elem = verifyArrayElem(arr)
            if (op == Opcode.RefElem) {
                if (!(elem is IrStructType) && !verifyIsStructFieldType(elem)) {
                    vc.error("'ref.elem' cannot point at an element of type ${elem.render()}")
                    return
                }
                checkByrefDst(vc, ins.dst, elem)
            } else {
                if (!verifyTypeEquals(elem, IrNamed("u8", false))) {
                    vc.error("'ref.view' needs ref<Array<u8>>, got ${arr.render()}")
                    return
                }
                if (!checkReg(vc, ins.dst, "destination")) return
                val dt = regType(vc, ins.dst)
                if (!(dt is IrByrefType) || !verifyIsStruct(dt.elem)) {
                    vc.error("'ref.view' destination must be a byref to a struct, got ${dt.render()}")
                } else if (verifyStructHasRefs(vc, (dt.elem as IrStructType).name)) {
                    vc.error("'ref.view' cannot view bytes as ${dt.elem.render()}, which holds references")
                }
            }
        }
        Opcode.RefLoad, Opcode.RefStore -> {
            val isLoad = op == Opcode.RefLoad
            val br = byrefOperand(vc, ins.a, "byref operand")
            if (br == null) return
            val e = br.elem
            if (!checkStorage(vc, e, "byref target")) return
            if (isLoad) {
                if (checkReg(vc, ins.dst, "destination") && !verifyIsSubtype(vc, e, regType(vc, ins.dst))) {
                    vc.error("destination %${fn.regs[ins.dst].name} has type ${regType(vc, ins.dst).render()}, expected ${e.render()}")
                }
            } else {
                checkTyped(vc, ins.c, verifyStoredType(e), "value operand")
            }
        }
        else -> {}
    }
}

private fun checkStorage(vc: VerifyContext, t: IrType, what: String): Boolean {
    val want = instrStorageKind(vc.instr!!)
    val got = verifyStorageClass(vc.ctx, t)
    if (got == want) return true
    val opName = vc.instr!!.info.name
    if (want == TypeKind.Param) {
        vc.error("$what has type ${t.render()}, so '$opName' cannot be used ('.t' is only for a type parameter of unknown kind; use .${got.text})")
    } else if (got == TypeKind.Param) {
        vc.error("$what has type ${t.render()}, whose kind depends on the instantiation: use '.t', not '$opName'")
    } else {
        vc.error("$what has type ${t.render()}, but '$opName' accesses ${want.text}")
    }
    return false
}

private fun verifyMemberOp(vc: VerifyContext, ins: ImgInstr, info: IrOpInfo) {
    val fn = vc.fn!!
    if (ins.imm !in 0..<fn.members.size()) {
        vc.error("member side-table index out of range")
        return
    }
    val mr = fn.members[ins.imm]
    val fInfo = vc.fnInfos[vc.fnIndex]
    val cIdx = fInfo.memberClassIndices[ins.imm]
    val sIdx = fInfo.memberStructIndices[ins.imm]
    val fldIdx = fInfo.memberFieldIndices[ins.imm]

    if (sIdx in 0..<vc.img.structs.size() && vc.img.structs[sIdx].name == mr.cls) {
        val st = vc.img.structs[sIdx]
        if (ins.op != Opcode.RefField) {
            vc.error("'${mr.cls}' is a struct: use 'ref.field' to reach its fields")
            return
        }
        if (fldIdx !in 0..<st.fields.size() || st.fields[fldIdx].name != mr.field) {
            vc.error("unresolved field '${mr.cls}.${mr.field}'")
            return
        }
        verifyStructRefField(vc, ins, mr, sIdx, fldIdx)
        return
    }

    if (cIdx !in 0..<vc.img.classes.size() || vc.img.classes[cIdx].name != mr.cls) {
        vc.error("unresolved class '${mr.cls}'")
        return
    }
    val c = vc.img.classes[cIdx]
    if (!mr.field.isEmpty() && (fldIdx !in 0..<c.fields.size() || c.fields[fldIdx].name != mr.field)) {
        vc.error("unresolved field '${mr.cls}.${mr.field}'")
        return
    }

    var objType = verifyOrNull(verifyRefClass(c.name, mr.typeArgs))
    if (!checkTypeWf(vc, objType, "class operand")) return
    if (ins.op == Opcode.ConstObj || ins.op == Opcode.ConstEntries) {
        verifyImmortalOp(vc, ins, c, mr)
        return
    }
    if (info.shape == Shape.New) {
        objType = verifyNonNull(objType)
        if (!mr.field.isEmpty()) vc.error("'new' takes a class, not a field")
        if (c.isInterface) vc.error("cannot instantiate interface '${c.name}'")
        if (c.isAbstract) vc.error("cannot instantiate abstract class '${c.name}'")
        if (c.immortalCount > 0) {
            vc.error("cannot instantiate immortal class '${c.name}': its instances are reached with 'const.obj'")
        }
        if (inlineFieldIndex(c) >= 0) vc.error("class '${c.name}' has an inline array: allocate it with 'new.inline'")
        if (checkReg(vc, ins.dst, "destination") && !verifyIsSubtype(vc, objType, regType(vc, ins.dst))) {
            vc.error("destination %${fn.regs[ins.dst].name} has type ${regType(vc, ins.dst).render()}, expected ${objType.render()}")
        }
        return
    }
    if (mr.field.isEmpty()) {
        vc.error("expected a field reference (Class.field)")
        return
    }
    checkTyped(vc, ins.a, objType, "object operand")
    val f = c.fields[fldIdx]
    val ft = verifyTypeSubst(f.type, mr.typeArgs, c.typeParams)
    val what = "field ${verifyElementSpelling(verifyNonNull(objType))}.${f.name}"
    if (ft == null) {
        vc.error("$what has type ${f.type.render()}, which is not valid for these type arguments")
        return
    }
    if (f.inlineArray) {
        vc.error("$what is an inline array: only 'field.array.len', 'field.array.load' and 'field.array.store' reach it")
        return
    }
    if (ins.op == Opcode.RefField) {
        if (f.readonly) vc.error("$what is readonly: 'ref.field' would allow writes to it")
        else if (!(ft is IrStructType) && !verifyIsOptValue(ft) && !verifyIsStructFieldType(ft)) {
            vc.error("$what has type ${ft.render()}: 'ref.field' needs a primitive or a struct")
        } else {
            checkByrefDst(vc, ins.dst, ft)
        }
        return
    }
    if (!checkStorage(vc, ft, what)) return
    if (info.shape == Shape.FieldLoad) {
        if (ins.c != kImgNoReg) vc.error("field.load has no value operand")
        if (checkReg(vc, ins.dst, "destination") && !verifyIsSubtype(vc, ft, regType(vc, ins.dst))) {
            vc.error("destination %${fn.regs[ins.dst].name} has type ${regType(vc, ins.dst).render()}, expected ${ft.render()}")
        }
    } else {
        if (ins.dst != kImgNoReg) vc.error("field.store has no destination")
        checkTyped(vc, ins.c, verifyStoredType(ft), "value operand")
        if (f.readonly) checkReadonlyStore(vc, ins, cIdx, f)
    }
}

// Only the runtime runs an immortal class's initializer, once: a second run would write its readonly fields again.
private fun checkNotImmortalInit(vc: VerifyContext, ins: ImgInstr) {
    val calls = vc.fn!!.calls
    if (ins.imm !in 0..<calls.size() || !calls[ins.imm].method.isEmpty()) return
    val callee = vc.fnInfos[vc.fnIndex].callCalleeIndices[ins.imm]
    if (vc.immortalInits[callee] != null) {
        vc.error("'${calls[ins.imm].callee}' initializes an immortal class: only the runtime calls it")
    }
}

// `const.obj C, k` and `const.entries C`: `C` is immortal (so it takes no type arguments).
private fun verifyImmortalOp(vc: VerifyContext, ins: ImgInstr, c: ImgClass, mr: ImgMember) {
    val name = ins.info.name
    if (!mr.field.isEmpty()) vc.error("'$name' takes a class, not a field")
    if (c.immortalCount == 0) {
        vc.error("'$name' needs an immortal class, '${c.name}' is not one")
        return
    }
    if (!mr.typeArgs.isEmpty()) {
        vc.error("'$name' takes no type arguments")
        return
    }
    if (ins.op == Opcode.ConstObj && ins.a !in 0..<c.immortalCount) {
        vc.error("'$name' of instance ${ins.a}, but '${c.name}' has ${c.immortalCount}")
    }
    val self = verifyNonNull(verifyOrNull(verifyRefClass(c.name, ArrayList<IrType>())))
    val result = if (ins.op == Opcode.ConstObj) self else verifyRefArray(self, ArrayKind.Immutable)
    if (checkReg(vc, ins.dst, "destination") && !verifyIsSubtype(vc, result, regType(vc, ins.dst))) {
        vc.error("destination %${vc.fn!!.regs[ins.dst].name} has type ${regType(vc, ins.dst).render()}, expected ${result.render()}")
    }
}

private fun verifyStructRefField(vc: VerifyContext, ins: ImgInstr, mr: ImgMember, sIdx: Int, fldIdx: Int) {
    val st = vc.img.structs[sIdx]
    if (mr.typeArgs.size() != st.typeParams.size()) {
        vc.error("struct '${st.name}' takes ${st.typeParams.size()} type argument(s), got ${mr.typeArgs.size()}")
        return
    }
    val args = ArrayList<IrType>()
    for (a in mr.typeArgs) args.add(imgUnwrapRef(a))
    val self = IrStructType(IrQualName(st.name, args).render(), false)
    if (!checkTypeWf(vc, self, "field reference")) return
    val br = byrefOperand(vc, ins.a, "object operand")
    if (br == null) return
    if (!verifyTypeEquals(br.elem, self)) {
        vc.error("object operand has type ${br.render()}, expected byref<${self.render()}>")
        return
    }
    val f = st.fields[fldIdx]
    val ft = if (args.isEmpty()) f.type else verifyTypeSubst(f.type, mr.typeArgs, st.typeParams)
    if (ft == null) {
        vc.error("field ${st.name}.${f.name} has type ${f.type.render()}, which is not valid for these type arguments")
        return
    }
    checkByrefDst(vc, ins.dst, ft)
}

private fun verifyTypeOp(vc: VerifyContext, ins: ImgInstr) {
    val fn = vc.fn!!
    if (ins.imm !in 0..<fn.typeOps.size()) {
        vc.error("type_ops side-table index out of range")
        return
    }
    val target = fn.typeOps[ins.imm]
    if (!verifyIsRef(target) || verifyIsUntypedRef(target)) {
        vc.error("'${ins.info.name}' target type must be a typed ref, got ${target.render()}")
        return
    }
    if (!checkTypeWf(vc, target, ins.info.name)) return
    val operandOk = checkKind(vc, ins.a, TypeKind.Ref, "operand", false)
    if (ins.op == Opcode.IsType) {
        checkTyped(vc, ins.dst, IrNamed("bool", false), "destination")
    } else {
        val result = verifyWithNullable(target, verifyIsNullable(target) || (operandOk && verifyIsNullable(regType(vc, ins.a))))
        if (checkReg(vc, ins.dst, "destination") && !verifyIsSubtype(vc, result, regType(vc, ins.dst))) {
            vc.error("destination %${fn.regs[ins.dst].name} has type ${regType(vc, ins.dst).render()}, expected ${result.render()}")
        }
    }
}

private fun verifyGlobalOp(vc: VerifyContext, ins: ImgInstr, info: IrOpInfo) {
    val fn = vc.fn!!
    if (ins.imm !in 0..<fn.globals.size()) {
        vc.error("global side-table index out of range")
        return
    }
    val gName = fn.globals[ins.imm]
    val gIdx = vc.fnInfos[vc.fnIndex].globalIndices[ins.imm]
    if (gIdx !in 0..<vc.img.globals.size() || vc.img.globals[gIdx].name != gName) {
        vc.error("unresolved global '$gName'")
        return
    }
    val g = vc.img.globals[gIdx]
    if (!checkStorage(vc, g.type, "global '${g.name}'")) return
    if (info.shape == Shape.GlobalLoad) {
        if (checkReg(vc, ins.dst, "destination") && !verifyIsSubtype(vc, g.type, regType(vc, ins.dst))) {
            vc.error("destination %${fn.regs[ins.dst].name} has type ${regType(vc, ins.dst).render()}, expected ${g.type.render()}")
        }
    } else {
        if (ins.dst != kImgNoReg) vc.error("global.store has no destination")
        checkTyped(vc, ins.a, verifyStoredType(g.type), "value operand")
    }
}

private fun checkArrayReg(vc: VerifyContext, r: Int, role: String): IrType? {
    val fn = vc.fn!!
    if (r !in 0..<fn.regs.size()) return null
    val t = regType(vc, r)
    if (!verifyIsRef(t)) return null
    if (!verifyIsArray(t)) {
        vc.error("$role %${fn.regs[r].name} has type ${t.render()}, expected an array type")
        return null
    }
    return t
}

// The index of the class's inline array field, -1 for none.
fun inlineFieldIndex(c: ImgClass): Int {
    for (i in 0 until c.fields.size()) if (c.fields[i].inlineArray) return i
    return -1
}

// The class a `new.inline` or `field.array.*` register holds (an exact, non-generic class that has an inline array):
// its index in the image, -1 with an error otherwise.
private fun inlineClassOf(vc: VerifyContext, r: Int, role: String): Int {
    if (!checkReg(vc, r, role)) return -1
    val t = regType(vc, r)
    val ci = if ((verifyIsClass(t) || verifyIsString(t)) && verifyClassTypeArgs(t).isEmpty()) vc.findClass(verifyClassName(t)) else -1
    if (ci < 0 || inlineFieldIndex(vc.img.classes[ci]) < 0) {
        vc.error("$role %${vc.fn!!.regs[r].name} has type ${t.render()}, expected a class with an inline array")
        return -1
    }
    return ci
}

private fun checkMutableArray(vc: VerifyContext, r: Int, arr: IrType, role: String): Boolean {
    if (verifyArrayKind(arr) == ArrayKind.Mutable) return true
    vc.error("$role %${vc.fn!!.regs[r].name} has type ${arr.render()}, expected a mutable array")
    return false
}

private fun verifyHeapTypes(vc: VerifyContext, ins: ImgInstr) {
    val fn = vc.fn!!
    val op = ins.op
    when (op) {
        Opcode.ArrayNew -> {
            val arr = checkArrayReg(vc, ins.dst, "destination")
            if (arr != null) {
                checkMutableArray(vc, ins.dst, arr, "destination")
                checkStorage(vc, verifyArrayElem(arr), "array element")
            }
        }
        Opcode.ArrayFreeze -> {
            val from = checkArrayReg(vc, ins.a, "operand")
            if (from == null || !checkMutableArray(vc, ins.a, from, "operand")) return
            val result = verifyRefArray(verifyArrayElem(from), ArrayKind.Immutable)
            if (checkReg(vc, ins.dst, "destination") && !verifyTypeEquals(verifyNonNull(regType(vc, ins.dst)), result)) {
                vc.error("destination %${fn.regs[ins.dst].name} has type ${regType(vc, ins.dst).render()}, expected ${result.render()}")
            }
        }
        Opcode.ArrayLen -> {
            checkArrayReg(vc, ins.a, "operand")
        }
        Opcode.ArrayLoad, Opcode.ArrayStore -> {
            val arr = checkArrayReg(vc, ins.a, "array operand")
            if (arr == null) return
            if (op == Opcode.ArrayStore && !checkMutableArray(vc, ins.a, arr, "array operand")) return
            val elem = verifyArrayElem(arr)
            if (!checkStorage(vc, elem, "array element")) return
            if (op == Opcode.ArrayLoad) {
                if (checkReg(vc, ins.dst, "destination") && !verifyIsSubtype(vc, elem, regType(vc, ins.dst))) {
                    vc.error("destination %${fn.regs[ins.dst].name} has type ${regType(vc, ins.dst).render()}, expected ${elem.render()}")
                }
            } else {
                checkTyped(vc, ins.c, verifyStoredType(elem), "value operand")
            }
        }
        Opcode.NewInline -> {
            inlineClassOf(vc, ins.dst, "destination")
        }
        Opcode.FieldArrayLen -> {
            inlineClassOf(vc, ins.a, "operand")
        }
        Opcode.FieldArrayLoad, Opcode.FieldArrayStore -> {
            val ci = inlineClassOf(vc, ins.a, "object operand")
            if (ci < 0) return
            val c = vc.img.classes[ci]
            val f = c.fields[inlineFieldIndex(c)]
            val elem = verifyArrayElem(f.type)
            if (!checkStorage(vc, elem, "inline array element")) return
            if (op == Opcode.FieldArrayLoad) {
                if (checkReg(vc, ins.dst, "destination") && !verifyIsSubtype(vc, elem, regType(vc, ins.dst))) {
                    vc.error("destination %${fn.regs[ins.dst].name} has type ${regType(vc, ins.dst).render()}, expected ${elem.render()}")
                }
            } else {
                checkTyped(vc, ins.c, verifyStoredType(elem), "value operand")
                // An ImmutableArray is written only while its object is constructed, like a readonly field.
                if (verifyArrayKind(f.type) != ArrayKind.Mutable) checkReadonlyStore(vc, ins, ci, f)
            }
        }
        Opcode.StringLen, Opcode.Print -> {
            if (op == Opcode.StringLen || ins.mod == TypeKind.Ref) {
                if (ins.a in 0..<fn.regs.size() && verifyIsRef(regType(vc, ins.a))) {
                    checkTyped(vc, ins.a, verifyOrNull(verifyRefString()), "operand")
                }
            }
        }
        else -> {}
    }
}

private fun instantiateType(vc: VerifyContext, t: IrType, args: ArrayList<IrType>, tps: ArrayList<IrTypeParam>): IrType? {
    val r = verifyTypeSubst(t, args, tps)
    if (r == null) vc.error("type ${t.render()} is not valid for these type arguments")
    return r
}

private fun verifyCallT(vc: VerifyContext, ins: ImgInstr, ci: ImgCall, calleeIdx: Int, slotIdx: Int) {
    val eq = ci.method == "equals"
    if (ci.callee != "Any" || (!eq && ci.method != "hashCode") || !ci.typeArgs.isEmpty()) {
        vc.error("'call.t' supports only Any::equals and Any::hashCode")
        return
    }
    if (calleeIdx !in 0..<vc.img.classes.size() ||
        slotIdx !in 0..<vc.classInfos[calleeIdx].vtable.size()) {
        vc.error("unresolved virtual method 'Any.${ci.method}'")
        return
    }
    val vm = vc.classInfos[calleeIdx].vtable[slotIdx]
    if (vm.fallible) vc.error("'call.t' cannot call the fallible 'Any.${ci.method}'")
    val ret = if (eq) IrNamed("bool", false) else IrNamed("u64", false)
    val wantParams = if (eq) 1 else 0
    if (vm.params.size() != wantParams || !verifyTypeEquals(vm.ret, ret)) {
        vc.error("'Any.${ci.method}' does not have the signature 'call.t' needs")
        return
    }
    val wantArgs = if (eq) 2 else 1
    if (ci.args.size() != wantArgs) {
        vc.error("'call.t Any::${ci.method}' expects $wantArgs argument(s)")
        return
    }
    for (r in ci.args) {
        if (!checkReg(vc, r, "argument")) return
        val t = regType(vc, r)
        if (!verifyIsParam(t) && !verifyIsStruct(t) && !verifyIsStructFieldType(t) && !verifyIsOptValue(t) && !verifyIsRef(t)) {
            vc.error("'call.t' arguments must have a type parameter, primitive, struct or reference type")
            return
        }
    }
    val a0 = regType(vc, ci.args[0])
    val bothParams = verifyIsParam(a0) && verifyKnownRef(vc.ctx, a0)
    if (eq && !(if (bothParams) verifyTypeEquals(verifyNonNull(a0), verifyNonNull(regType(vc, ci.args[1])))
        else verifyTypeEquals(a0, regType(vc, ci.args[1])))) {
        vc.error("'call.t Any::equals' arguments must have the same type")
        return
    }
    checkTyped(vc, ins.dst, ret, "destination")
}

private fun verifyCall(vc: VerifyContext, ins: ImgInstr) {
    val fn = vc.fn!!
    if (ins.imm !in 0..<fn.calls.size()) {
        vc.error("call side-table index out of range")
        return
    }
    val ci = fn.calls[ins.imm]
    val fInfo = vc.fnInfos[vc.fnIndex]
    val calleeIdx = fInfo.callCalleeIndices[ins.imm]
    val slotIdx = fInfo.callSlotIndices[ins.imm]
    val kind = plainCall(ins.op)
    checkErrorEdges(vc, ins, ci)

    for (ta in ci.typeArgs) {
        if (!verifyIsRegisterType(ta) || verifyIsByref(ta)) {
            vc.error("type argument ${ta.render()} is not a register type")
            return
        }
        if (!checkTypeWf(vc, ta, "type argument")) return
    }

    if (kind == Opcode.Call) {
        if (!ci.method.isEmpty()) {
            vc.error("direct 'call' cannot name a virtual method")
            return
        }
        if (calleeIdx !in 0..<vc.img.functions.size() || vc.img.functions[calleeIdx].name != ci.callee) {
            vc.error("unresolved call to '${ci.callee}'")
            return
        }
        val callee = vc.img.functions[calleeIdx]
        checkCallFallibility(vc, ins, callee.fallible, "'${callee.name}'")
        val calleeSig = verifyFnSig(callee)
        if (!ci.sig.isEmpty() && calleeSig != ci.sig) {
            vc.error("call to '${ci.callee}${ci.sig}' resolved to '${callee.name}$calleeSig'")
            return
        }
        if (!callee.captures.isEmpty()) {
            vc.error("cannot directly call capturing closure '${callee.name}' (use 'closure.new')")
            return
        }
        if (ci.typeArgs.size() != callee.typeParams.size()) {
            vc.error("'${callee.name}' takes ${callee.typeParams.size()} type argument(s), got ${ci.typeArgs.size()}")
            return
        }
        for (i in 0 until ci.typeArgs.size()) {
            val bound = callee.typeParams[i].bound
            if (bound == null || verifyIsVoid(bound)) continue
            val b = instantiateType(vc, bound, ci.typeArgs, callee.typeParams)
            if (b != null && !verifyIsSubtype(vc, ci.typeArgs[i], b)) {
                vc.error("type argument ${verifyElementSpelling(ci.typeArgs[i])} for '${callee.typeParams[i].name}' is not within its bound ${b.render()}")
            }
        }
        if (ci.args.size() != callee.numParams) {
            vc.error("'${callee.name}' expects ${callee.numParams} argument(s), got ${ci.args.size()}")
        } else {
            var i = 0
            while (i < ci.args.size() && i < callee.regs.size()) {
                val pt = instantiateType(vc, callee.regs[i].type, ci.typeArgs, callee.typeParams)
                if (pt != null) checkTyped(vc, ci.args[i], pt, "argument ${i + 1}")
                i++
            }
        }
        if (ins.dst != kImgNoReg) {
            val ret = instantiateType(vc, callee.ret, ci.typeArgs, callee.typeParams)
            if (verifyIsVoid(callee.ret)) {
                vc.error("'${callee.name}' returns void; cannot assign its result")
            } else if (ret != null && checkReg(vc, ins.dst, "call result") && !verifyIsSubtype(vc, ret, regType(vc, ins.dst))) {
                vc.error("call result %${fn.regs[ins.dst].name} has type ${regType(vc, ins.dst).render()}, expected ${ret.render()}")
            }
        }
        return
    }

    if (ins.op == Opcode.CallT) {
        verifyCallT(vc, ins, ci, calleeIdx, slotIdx)
        return
    }

    // CallIface.
    if (ci.method.isEmpty() || calleeIdx !in 0..<vc.img.classes.size() || vc.img.classes[calleeIdx].name != ci.callee) {
        vc.error("unresolved virtual call to '${ci.callee}.${ci.method}'")
        return
    }
    val cls = vc.img.classes[calleeIdx]
    val clsInfo = vc.classInfos[calleeIdx]
    if (!cls.isInterface) {
        vc.error("'call.iface' cannot target class '${cls.name}'")
        return
    }
    if (slotIdx !in 0..<clsInfo.vtable.size() || clsInfo.vtable[slotIdx].name != ci.method ||
        (!ci.sig.isEmpty() && verifySignatureSuffix(clsInfo.vtable[slotIdx].params,
            vmethodScope(cls.typeParams, clsInfo.vtable[slotIdx].typeParams)) != ci.sig)) {
        vc.error("unresolved virtual method '${ci.callee}.${ci.method}${ci.sig}'")
        return
    }
    val vm = clsInfo.vtable[slotIdx]
    checkCallFallibility(vc, ins, vm.fallible, "'${cls.name}.${vm.name}'")
    // A generic method's call names the class's type arguments and then the method's.
    var classArgs = ci.typeArgs
    val scope = vmethodScope(cls.typeParams, vm.typeParams)
    if (!vm.typeParams.isEmpty()) {
        if (ci.typeArgs.size() != scope.size()) {
            vc.error("'${cls.name}.${vm.name}' takes ${scope.size()} type argument(s), got ${ci.typeArgs.size()}")
            return
        }
        classArgs = ArrayList<IrType>()
        for (i in 0 until cls.typeParams.size()) classArgs.add(ci.typeArgs[i])
        for (i in cls.typeParams.size() until scope.size()) {
            val bound = scope[i].bound
            if (bound == null || verifyIsVoid(bound)) continue
            val b = instantiateType(vc, bound, ci.typeArgs, scope)
            if (b != null && !verifyIsSubtype(vc, ci.typeArgs[i], b)) {
                vc.error("type argument ${verifyElementSpelling(ci.typeArgs[i])} for type parameter ${i - cls.typeParams.size() + 1} of '${cls.name}.${vm.name}' is not within its bound ${b.render()}")
            }
        }
    }
    val owner = verifyOrNull(verifyRefClass(cls.name, classArgs))
    if (!checkTypeWf(vc, owner, "call target")) return
    if (ci.args.size() != 1 + vm.params.size()) {
        vc.error("'${cls.name}.${vm.name}' expects ${1 + vm.params.size()} argument(s) (including receiver), got ${ci.args.size()}")
    } else {
        checkTyped(vc, ci.args[0], owner, "receiver")
        for (i in 0 until vm.params.size()) {
            val pt = instantiateType(vc, vm.params[i], ci.typeArgs, scope)
            if (pt != null) checkTyped(vc, ci.args[1 + i], pt, "argument ${i + 2}")
        }
    }
    if (ins.dst != kImgNoReg) {
        val ret = instantiateType(vc, vm.ret, ci.typeArgs, scope)
        if (verifyIsVoid(vm.ret)) {
            vc.error("'${cls.name}.${vm.name}' returns void; cannot assign its result")
        } else if (ret != null && checkReg(vc, ins.dst, "call result") && !verifyIsSubtype(vc, ret, regType(vc, ins.dst))) {
            vc.error("call result %${fn.regs[ins.dst].name} has type ${regType(vc, ins.dst).render()}, expected ${ret.render()}")
        }
    }
}

private fun verifyClosureNew(vc: VerifyContext, ins: ImgInstr) {
    val fn = vc.fn!!
    if (ins.imm !in 0..<fn.calls.size()) {
        vc.error("call side-table index out of range")
        return
    }
    val ci = fn.calls[ins.imm]
    val calleeIdx = vc.fnInfos[vc.fnIndex].callCalleeIndices[ins.imm]
    for (ta in ci.typeArgs) {
        if (!verifyIsRegisterType(ta) || verifyIsByref(ta)) {
            vc.error("type argument ${ta.render()} is not a register type")
            return
        }
        if (!checkTypeWf(vc, ta, "type argument")) return
    }
    checkErrorEdges(vc, ins, ci)
    if (!ci.method.isEmpty()) {
        vc.error("'closure.new' cannot name a virtual method")
        return
    }
    if (calleeIdx !in 0..<vc.img.functions.size() || vc.img.functions[calleeIdx].name != ci.callee) {
        vc.error("unresolved closure body '${ci.callee}'")
        return
    }
    val callee = vc.img.functions[calleeIdx]
    if (callee.isExtern) {
        vc.error("extern function '${callee.name}' cannot be wrapped in a closure")
        return
    }
    if (callee.numThisTparams != 0) {
        vc.error("closure body '${callee.name}' cannot have 'this' type parameters")
        return
    }
    if (callee.numParams == 0 || callee.regs.isEmpty() || !verifyIsUntypedRef(callee.regs[0].type)) {
        vc.error("closure body '${callee.name}' must take 'ref' as its first parameter")
        return
    }
    if (ci.typeArgs.size() != callee.typeParams.size()) {
        vc.error("'${callee.name}' takes ${callee.typeParams.size()} type argument(s), got ${ci.typeArgs.size()}")
        return
    }
    for (i in 0 until ci.typeArgs.size()) {
        val bound = callee.typeParams[i].bound
        if (bound == null || verifyIsVoid(bound)) continue
        val b = instantiateType(vc, bound, ci.typeArgs, callee.typeParams)
        if (b != null && !verifyIsSubtype(vc, ci.typeArgs[i], b)) {
            vc.error("type argument ${verifyElementSpelling(ci.typeArgs[i])} for '${callee.typeParams[i].name}' is not within its bound ${b.render()}")
        }
    }
    if (ci.args.size() != callee.captures.size()) {
        vc.error("'closure.new ${callee.name}' expects ${callee.captures.size()} capture(s), got ${ci.args.size()}")
    } else {
        for (i in 0 until ci.args.size()) {
            val ct = instantiateType(vc, callee.captures[i], ci.typeArgs, callee.typeParams)
            if (ct != null) checkTyped(vc, ci.args[i], ct, "capture $i")
        }
    }
    val params = ArrayList<IrType>()
    var i = 1
    while (i < callee.numParams && i < callee.regs.size()) {
        val pt = instantiateType(vc, callee.regs[i].type, ci.typeArgs, callee.typeParams)
        if (pt == null) return
        params.add(pt)
        i++
    }
    val ret = instantiateType(vc, callee.ret, ci.typeArgs, callee.typeParams)
    if (ret == null) return
    val fnTy = verifyRefFunc(params, ret, callee.fallible)
    if (checkReg(vc, ins.dst, "destination") && !verifyIsSubtype(vc, fnTy, regType(vc, ins.dst))) {
        vc.error("destination %${fn.regs[ins.dst].name} has type ${regType(vc, ins.dst).render()}, expected ${fnTy.render()}")
    }
}

private fun verifyClosureCap(vc: VerifyContext, ins: ImgInstr) {
    val fn = vc.fn!!
    if (fn.captures.isEmpty()) {
        vc.error("'closure.cap' used in non-capturing function")
        return
    }
    if (!checkReg(vc, ins.a, "closure operand")) return
    if (ins.a != 0) vc.error("'closure.cap' must read from parameter 0 (%env)")
    if (ins.imm !in 0..<fn.captures.size()) {
        vc.error("closure capture index ${ins.imm} out of range (function has ${fn.captures.size()})")
        return
    }
    val ct = fn.captures[ins.imm]
    if (checkReg(vc, ins.dst, "destination") && !verifyIsSubtype(vc, ct, regType(vc, ins.dst))) {
        vc.error("destination %${fn.regs[ins.dst].name} has type ${regType(vc, ins.dst).render()}, expected ${ct.render()}")
    }
}

private fun verifyClosureCall(vc: VerifyContext, ins: ImgInstr) {
    val fn = vc.fn!!
    if (ins.imm !in 0..<fn.calls.size()) {
        vc.error("call side-table index out of range")
        return
    }
    val ci = fn.calls[ins.imm]
    checkErrorEdges(vc, ins, ci)
    if (!ci.callee.isEmpty() || !ci.method.isEmpty() || !ci.typeArgs.isEmpty()) {
        vc.error("'closure.call' must not have a static callee, method, or type arguments")
        return
    }
    if (!checkKind(vc, ins.a, TypeKind.Ref, "closure operand", false)) return
    val fnT = regType(vc, ins.a)
    if (!(fnT is IrRefType)) {
        vc.error("closure operand %${fn.regs[ins.a].name} has type ${fnT.render()}, expected a function type")
        return
    }
    val ft = fnT.inner
    if (!(ft is IrFuncType)) {
        vc.error("closure operand %${fn.regs[ins.a].name} has type ${fnT.render()}, expected a function type")
        return
    }
    checkCallFallibility(vc, ins, ft.fallible, "the closure %${fn.regs[ins.a].name}")
    if (ci.args.size() != ft.params.size()) {
        vc.error("closure call expects ${ft.params.size()} argument(s), got ${ci.args.size()}")
    } else {
        for (i in 0 until ci.args.size()) {
            checkTyped(vc, ci.args[i], ft.params[i], "argument ${i + 1}")
        }
    }
    val ret = ft.ret
    if (ins.dst != kImgNoReg) {
        if (verifyIsVoid(ret)) {
            vc.error("closure returns void; cannot assign its result")
        } else if (checkReg(vc, ins.dst, "call result") && !verifyIsSubtype(vc, ret, regType(vc, ins.dst))) {
            vc.error("call result %${fn.regs[ins.dst].name} has type ${regType(vc, ins.dst).render()}, expected ${ret.render()}")
        }
    }
}
