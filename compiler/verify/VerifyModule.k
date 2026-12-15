// Module-level IR verification (entry, globals, structs, classes, vtables,
// interfaces, duplicates) and top-level `verifyImage`.

fun verifyImage(img: ImgImage): ArrayList<String> {
    val vc = VerifyContext(img)
    resolveImageForVerify(vc)

    if (!img.entry.isEmpty()) {
        val entry = vc.resolveFn(img.entry)
        if (entry < 0) vc.error("unknown entry function '${img.entry}'")
        else if (img.functions[entry].fallible) vc.error("entry function '${img.entry}' cannot be fallible")
    }

    val globalNames = HashSet<String>()
    for (g in img.globals) {
        if (!globalNames.add(g.name)) vc.error("duplicate global '${g.name}'")
        val what = "global '${g.name}'"
        if (!verifyIsStorageType(g.type) || verifyIsWide(g.type)) {
            vc.error("$what has type ${g.type.render()}")
        }
        if (verifyTypeHasParams(g.type)) {
            vc.error("$what has type ${g.type.render()}, which mentions a type parameter")
        } else {
            checkTypeWf(vc, g.type, what)
        }
        if (!g.init.isEmpty()) {
            val fIdx = vc.resolveFn(g.init)
            if (fIdx < 0) {
                vc.error("$what: unknown initializer function '${g.init}'")
            } else {
                val f = img.functions[fIdx]
                if (f.isExtern || f.fallible || f.numParams != 0 || !verifyIsVoid(f.ret) ||
                    !f.typeParams.isEmpty() || !f.captures.isEmpty()) {
                    vc.error("$what: initializer '${g.init}' must be a non-generic function with no parameters and no result")
                }
            }
        }
    }

    val structNames = HashSet<String>()
    for (si in 0 until img.structs.size()) {
        val st = img.structs[si]
        if (!structNames.add(st.name)) vc.error("duplicate struct '${st.name}'")
        verifyStruct(vc, st)
        verifyStructEquality(vc, si)
    }

    val classNames = HashSet<String>()
    val boxes = HashMap<String, String>()  // boxed type -> its box
    for (ci in 0 until img.classes.size()) {
        val c = img.classes[ci]
        if (structNames.contains(c.name)) vc.error("'${c.name}' names both a class and a struct")
        if (!classNames.add(c.name)) vc.error("duplicate class '${c.name}'")
        verifyClass(vc, ci)
        val bo = c.boxOf
        if (bo != null) {
            // One box per struct, generic or not (`Pair.__box<#A, #B>` boxes every `Pair<A, B>`).
            val key = if (bo is IrStructType) irClassText(bo.name).base else bo.render()
            val other = boxes[key]
            if (other != null) vc.error("${bo.render()} has two boxes, '$other' and '${c.name}'")
            else boxes[key] = c.name
            verifyBox(vc, c, bo, structNames)
        }
    }

    val fnSigKeys = HashSet<String>()
    for (fi in 0 until img.functions.size()) {
        val f = img.functions[fi]
        val sig = verifyFnSig(f)
        if (!fnSigKeys.add(f.name + sig)) {
            vc.error("duplicate function '${f.name}' with signature $sig")
        }
        verifyFunction(vc, fi)
    }

    return vc.errors
}

private fun resolveImageForVerify(vc: VerifyContext) {
    val img = vc.img
    for (i in 0 until img.globals.size()) {
        val name = img.globals[i].name
        if (vc.globalMap[name] == null) vc.globalMap[name] = VerifyIndex(i)
    }
    for (i in 0 until img.structs.size()) {
        val name = img.structs[i].name
        if (vc.structMap[name] == null) vc.structMap[name] = VerifyIndex(i)
    }
    for (i in 0 until img.classes.size()) {
        val name = img.classes[i].name
        if (vc.classMap[name] == null) vc.classMap[name] = VerifyIndex(i)
    }
    for (i in 0 until img.functions.size()) {
        val f = img.functions[i]
        if (vc.fnNames[f.name] == null) vc.fnNames[f.name] = VerifyIndex(i)
        else vc.fnOverloaded.add(f.name)
        val key = f.name + verifyFnSig(f)
        if (vc.fnKeys[key] == null) vc.fnKeys[key] = VerifyIndex(i)
    }

    for (st in img.structs) {
        vc.structEqualsIndices.add(if (st.equalsFn.isEmpty()) -1 else vc.resolveFn(st.equalsFn))
        vc.structHashIndices.add(if (st.hashFn.isEmpty()) -1 else vc.resolveFn(st.hashFn))
    }

    for (c in img.classes) {
        val pIdx = if (c.parent.isEmpty()) -1 else vc.findClass(c.parent)
        val siIndices = ArrayList<Int>()
        for (si in c.superInterfaces) siIndices.add(vc.findClass(si))
        val ovSlots = ArrayList<Int>()
        val ovImpls = ArrayList<Int>()
        for (ov in c.overrides) {
            ovSlots.add(-1)
            ovImpls.add(if (ov.impl.isEmpty()) -1 else vc.resolveFn(ov.impl))
        }
        val iiList = ArrayList<VerifyIfaceImpl>()
        for (ii in c.ifaceImpls) {
            iiList.add(VerifyIfaceImpl(ii.iface, vc.findClass(ii.iface), ii.ifaceArgs, ArrayList<String>(), ArrayList<Int>()))
        }
        vc.classInfos.add(VerifyClassInfo(pIdx, siIndices, ArrayList<VerifyVSlot>(), ovSlots, ovImpls, iiList))
    }

    // Build vtables (mirrors link_dispatch in src/ir/link.cpp).
    for (ci in 0 until img.classes.size()) {
        val c = img.classes[ci]
        if (c.isInterface) addDeclaredVerifySlots(vc, ci)
    }
    val state = ArrayList<Int>()
    for (i in 0 until img.classes.size()) state.add(0)
    for (ci in 0 until img.classes.size()) {
        buildVerifyVtable(vc, ci, state)
    }

    // Resolve call/member/global indices per function.
    for (f in img.functions) {
        val callCallee = ArrayList<Int>()
        val callSlot = ArrayList<Int>()
        for (ci in f.calls) {
            if (ci.callee.isEmpty() && ci.method.isEmpty()) {
                callCallee.add(-1)
                callSlot.add(-1)
            } else if (ci.method.isEmpty()) {
                callCallee.add(vc.resolveFn(ci.callee + ci.sig))
                callSlot.add(-1)
            } else {
                val clsIdx = vc.findClass(ci.callee)
                callCallee.add(clsIdx)
                callSlot.add(if (clsIdx < 0) -1 else findVMethodSlot(vc, clsIdx, ci.method, ci.sig))
            }
        }
        val memCls = ArrayList<Int>()
        val memSt = ArrayList<Int>()
        val memFld = ArrayList<Int>()
        for (mr in f.members) {
            val cIdx = vc.findClass(mr.cls)
            var sIdx = -1
            var fIdx = -1
            if (cIdx < 0) {
                sIdx = vc.findStruct(mr.cls)
            }
            if (!mr.field.isEmpty()) {
                if (sIdx >= 0) {
                    val fields = img.structs[sIdx].fields
                    for (k in 0 until fields.size()) {
                        if (fields[k].name == mr.field) {
                            fIdx = k
                            break
                        }
                    }
                } else if (cIdx >= 0) {
                    val fields = img.classes[cIdx].fields
                    for (k in 0 until fields.size()) {
                        if (fields[k].name == mr.field) {
                            fIdx = k
                            break
                        }
                    }
                }
            }
            memCls.add(cIdx)
            memSt.add(sIdx)
            memFld.add(fIdx)
        }
        val glbIndices = ArrayList<Int>()
        for (gn in f.globals) glbIndices.add(vc.findGlobal(gn))
        vc.fnInfos.add(VerifyFnInfo(callCallee, callSlot, memCls, memSt, memFld, glbIndices))
    }
}

// A method's parameter types, result and type parameters in the context `classArgs` puts its class's parameters in.
// The method's own are renamed `$j`, so that no class's can capture them. null: not valid there.
private class VerifyMethodView(val params: ArrayList<IrType>, val ret: IrType, val typeParams: ArrayList<IrTypeParam>)

private fun verifyMethodView(
    params: ArrayList<IrType>,
    ret: IrType,
    own: ArrayList<IrTypeParam>,
    classTps: ArrayList<IrTypeParam>,
    classArgs: ArrayList<IrType>
): VerifyMethodView? {
    val scope = vmethodScope(classTps, own)
    var args = classArgs
    if (!own.isEmpty()) {
        args = ArrayList<IrType>()
        args.addAll(classArgs)
        for (j in 0 until own.size()) args.add(IrParamType("\$$j", false))
    }
    val ps = ArrayList<IrType>()
    for (p in params) {
        val sub = verifyTypeSubst(p, args, scope)
        if (sub == null) return null
        ps.add(sub)
    }
    val r = verifyTypeSubst(ret, args, scope)
    if (r == null) return null
    val tps = ArrayList<IrTypeParam>()
    for (j in 0 until own.size()) {
        val b = own[j].bound
        var bound: IrType? = null
        if (b != null) {
            bound = verifyTypeSubst(b, args, scope)
            if (bound == null) return null
        }
        tps.add(IrTypeParam("\$$j", bound, false))
    }
    return VerifyMethodView(ps, r, tps)
}

private fun addDeclaredVerifySlots(vc: VerifyContext, ci: Int) {
    val c = vc.img.classes[ci]
    val info = vc.classInfos[ci]
    val n = c.vdecls.size()
    val indices = ArrayList<Int>()
    val sigs = ArrayList<String>()
    for (i in 0 until n) {
        indices.add(i)
        sigs.add(verifySignatureSuffix(c.vdecls[i].params, vmethodScope(c.typeParams, c.vdecls[i].typeParams)))
    }
    for (i in 1 until n) {
        val keyIdx = indices[i]
        val keyName = c.vdecls[keyIdx].name
        val keySig = sigs[keyIdx]
        var j = i - 1
        while (j >= 0) {
            val jIdx = indices[j]
            val jName = c.vdecls[jIdx].name
            val cmp = if (jName != keyName) jName.compareTo(keyName) else sigs[jIdx].compareTo(keySig)
            if (cmp <= 0) break
            indices[j + 1] = jIdx
            j--
        }
        indices[j + 1] = keyIdx
    }
    for (idx in indices) {
        val vd = c.vdecls[idx]
        val declSig = sigs[idx]
        var params = vd.params
        var ret = vd.ret
        var own = vd.typeParams
        if (!own.isEmpty()) {
            val classArgs = ArrayList<IrType>()
            for (tp in c.typeParams) classArgs.add(IrParamType(tp.name, false))
            // (One that is not valid is reported with the declaration.)
            val view = verifyMethodView(vd.params, vd.ret, vd.typeParams, c.typeParams, classArgs)
            if (view != null) {
                params = view.params
                ret = view.ret
                own = view.typeParams
            }
        }
        var dup = false
        var dupFallible = vd.fallible
        for (have in info.vtable) {
            if (have.name == vd.name && have.params.size() == params.size()) {
                var same = true
                for (k in 0 until params.size()) {
                    if (!verifyTypeEquals(have.params[k], params[k])) {
                        same = false
                        break
                    }
                }
                if (same) {
                    dup = true
                    dupFallible = have.fallible
                    break
                }
            }
        }
        if (dupFallible != vd.fallible) vc.error("virtual method ${c.name}.${vd.name} and the slot it repeats differ in fallibility")
        if (dup) continue
        val implIdx = if (vd.impl.isEmpty()) -1 else vc.resolveFn(vd.impl)
        info.vtable.add(VerifyVSlot(vd.name, vd.impl, implIdx, ret, params, ci, declSig, own, vd.fallible))
    }
}

private fun buildVerifyVtable(vc: VerifyContext, ci: Int, state: ArrayList<Int>) {
    val c = vc.img.classes[ci]
    if (c.isInterface || state[ci] != 0) return
    state[ci] = 1
    val info = vc.classInfos[ci]
    info.vtable.clear()

    val pIdx = info.parentIndex
    if (pIdx in 0..<vc.img.classes.size() && !vc.img.classes[pIdx].isInterface) {
        buildVerifyVtable(vc, pIdx, state)
        val parent = vc.img.classes[pIdx]
        val parentInfo = vc.classInfos[pIdx]
        if (c.parentArgs.size() == parent.typeParams.size()) {
            for (slot in parentInfo.vtable) {
                val view = verifyMethodView(slot.params, slot.ret, slot.typeParams, parent.typeParams, c.parentArgs)
                if (view != null) {
                    info.vtable.add(
                        VerifyVSlot(slot.name, slot.impl, slot.implIndex, view.ret, view.params, slot.declClass,
                            slot.declSig, view.typeParams, slot.fallible)
                    )
                }
            }
        }
    }

    for (oi in 0 until c.overrides.size()) {
        val ov = c.overrides[oi]
        val ovClsIdx = vc.findClass(ov.cls)
        if (ovClsIdx < 0) continue
        var ancestor = false
        var p = info.parentIndex
        var steps = 0
        while (p in 0..<vc.img.classes.size() && !ancestor && steps <= vc.img.classes.size()) {
            if (p == ovClsIdx) ancestor = true
            p = vc.classInfos[p].parentIndex
            steps++
        }
        if (!ancestor) continue
        var foundSlot = -1
        for (k in 0 until info.vtable.size()) {
            val slot = info.vtable[k]
            if (slot.declClass == ovClsIdx && slot.name == ov.name && slot.declSig == ov.sig) {
                foundSlot = k
                break
            }
        }
        if (foundSlot < 0) continue
        var twice = false
        for (prev in 0 until oi) {
            if (info.overrideSlots[prev] == foundSlot) {
                twice = true
                break
            }
        }
        if (twice) {
            vc.error("class '${c.name}': '${ov.cls}::${ov.name}${ov.sig}' is overridden twice")
            continue
        }
        info.overrideSlots[oi] = foundSlot
        info.vtable[foundSlot].impl = ov.impl
        info.vtable[foundSlot].implIndex = info.overrideImplIndices[oi]
    }

    addDeclaredVerifySlots(vc, ci)

    for (iii in 0 until c.ifaceImpls.size()) {
        val iiSrc = c.ifaceImpls[iii]
        val iiDst = info.ifaceImpls[iii]
        val ifaceIdx = iiDst.ifaceIndex
        if (ifaceIdx !in 0..<vc.img.classes.size()) continue
        val iface = vc.img.classes[ifaceIdx]
        if (!iface.isInterface) continue
        val ifaceInfo = vc.classInfos[ifaceIdx]
        val n = ifaceInfo.vtable.size()
        val explicit = ArrayList<Boolean>()
        for (k in 0 until n) {
            iiDst.impls.add("")
            iiDst.implIndices.add(-1)
            explicit.add(false)
        }
        for (e in iiSrc.entries) {
            var slot = -1
            for (k in 0 until n) {
                if (ifaceInfo.vtable[k].name == e.name && ifaceInfo.vtable[k].declSig == e.sig) {
                    slot = k
                    break
                }
            }
            if (slot < 0) {
                vc.error("class '${c.name}': interface '${iiSrc.iface}' declares no virtual method '${e.name}${e.sig}'")
                continue
            }
            if (explicit[slot]) {
                vc.error("class '${c.name}': '${iiSrc.iface}.${e.name}${e.sig}' is implemented twice")
                continue
            }
            explicit[slot] = true
            iiDst.impls[slot] = e.impl
            iiDst.implIndices[slot] = if (e.impl.isEmpty()) -1 else vc.resolveFn(e.impl)
        }

        var inherited: VerifyIfaceImpl? = null
        if (pIdx in 0..<vc.img.classes.size() && !vc.img.classes[pIdx].isInterface) {
            val parent = vc.img.classes[pIdx]
            val parentInfo = vc.classInfos[pIdx]
            val want = verifyRefClass(iiSrc.iface, iiSrc.ifaceArgs)
            for (pii in parentInfo.ifaceImpls) {
                val have = verifyTypeSubst(verifyRefClass(pii.iface, pii.ifaceArgs), c.parentArgs, parent.typeParams)
                if (pii.ifaceIndex == ifaceIdx && have != null && verifyTypeEquals(have, want) && pii.impls.size() == n) {
                    inherited = pii
                    break
                }
            }
        }
        for (k in 0 until n) {
            if (explicit[k]) continue
            if (inherited != null) {
                iiDst.impls[k] = inherited.impls[k]
                iiDst.implIndices[k] = inherited.implIndices[k]
            } else {
                iiDst.impls[k] = ifaceInfo.vtable[k].impl
                iiDst.implIndices[k] = ifaceInfo.vtable[k].implIndex
            }
        }
    }

    state[ci] = 2
}

private fun findVMethodSlot(vc: VerifyContext, clsIdx: Int, method: String, sig: String): Int {
    val c = vc.img.classes[clsIdx]
    val info = vc.classInfos[clsIdx]
    var match = -1
    for (i in 0 until info.vtable.size()) {
        val vm = info.vtable[i]
        if (vm.name != method) continue
        if (!sig.isEmpty() && verifySignatureSuffix(vm.params, vmethodScope(c.typeParams, vm.typeParams)) != sig) continue
        if (match >= 0) return -1
        match = i
    }
    return match
}

// Whether a value of struct type `name` (with its arguments, if any) contains struct `outer` by value: in a field,
// or as a struct type argument (conservatively: the argument may be stored inline).
private fun structContains(vc: VerifyContext, name: String, outer: String, seen: HashSet<String>): Boolean {
    val parts = irClassText(name)
    if (parts.base == outer) return true
    for (a in parts.args) {
        if (a is IrStructType && structContains(vc, a.name, outer, seen)) return true
    }
    val si = vc.findStruct(parts.base)
    if (si < 0) return false
    val st = vc.img.structs[si]
    if (!seen.add(st.name)) return false
    for (f in st.fields) {
        val ft = f.type
        if (ft is IrStructType && structContains(vc, ft.name, outer, seen)) return true
    }
    return false
}

// A closed struct type's layout: per field its type (arguments substituted), offset and size.
class VerifyValueLayout(val size: ULong, val align: ULong) {
    val types: ArrayList<IrType> = ArrayList<IrType>()
    val offsets: ArrayList<ULong> = ArrayList<ULong>()
    val sizes: ArrayList<ULong> = ArrayList<ULong>()
}

private class VerifySizeAlign(val size: ULong, val align: ULong)

// The layout of struct type `name` (`Point`, `Pair<i32, i64>`): as declared, or for an instantiation of a generic
// struct sequential, each field at the next multiple of its alignment (the runtime's TypeTable::make_value). null
// for an unknown struct, wrong or open type arguments, or nesting too deep (a containment cycle).
fun verifyValueLayout(vc: VerifyContext, name: String, depth: Int): VerifyValueLayout? {
    if (depth > 64) return null
    val si = vc.findStruct(name)
    if (si < 0) return null
    val st = vc.img.structs[si]
    val args = ArrayList<IrType>()
    for (a in irClassText(name).args) args.add(verifyWrapElem(a))
    if (args.size() != st.typeParams.size()) return null
    val generic = !st.typeParams.isEmpty()
    val types = ArrayList<IrType>()
    val sizes = ArrayList<ULong>()
    val offsets = ArrayList<ULong>()
    var at = 0uL
    var align = 1uL
    for (f in st.fields) {
        val ft = if (generic) verifyTypeSubst(f.type, args, st.typeParams) else f.type
        if (ft == null) return null
        val sa = fieldSizeAlign(vc, ft, depth + 1)
        if (sa == null) return null
        at = (at + sa.align - 1uL) / sa.align * sa.align
        types.add(ft)
        sizes.add(sa.size)
        offsets.add(if (generic) at else f.offset.toULong())
        at += sa.size
        if (sa.align > align) align = sa.align
    }
    val size = (at + align - 1uL) / align * align
    val l = if (generic) VerifyValueLayout(if (size == 0uL) 1uL else size, align)
        else VerifyValueLayout(st.size.toULong(), if (st.align == 0u) 1uL else st.align.toULong())
    l.types.addAll(types)
    l.sizes.addAll(sizes)
    l.offsets.addAll(offsets)
    return l
}

// The size and alignment a field of closed type `t` takes; null for an open or unknown type.
private fun fieldSizeAlign(vc: VerifyContext, t: IrType, depth: Int): VerifySizeAlign? {
    if (t is IrStructType) {
        val l = verifyValueLayout(vc, t.name, depth)
        if (l == null) return null
        return VerifySizeAlign(if (t.nullable) optLayoutSize(l) else l.size, l.align)
    }
    if (t is IrParamType) return null
    if (verifyIsOptValue(t)) {
        val s = verifyTypeSize(verifyNonNull(t)).toULong()
        return VerifySizeAlign(2uL * s, s)
    }
    if (verifyIsRef(t)) return VerifySizeAlign(8uL, 8uL)
    val s = verifyTypeSize(t).toULong()
    if (s == 0uL) return null
    return VerifySizeAlign(s, s)
}

// The size of `struct<S>?` for layout `l`: the struct, with a presence byte in the first byte no
// field covers, else after it (the runtime's opt_struct_layout).
private fun optLayoutSize(l: VerifyValueLayout): ULong {
    var free = 0uL
    var moved = true
    while (moved) {
        moved = false
        for (i in 0 until l.offsets.size()) {
            val at = l.offsets[i]
            if (at <= free && at + l.sizes[i] > free) {
                free = at + l.sizes[i]
                moved = true
            }
        }
    }
    if (free < l.size) return l.size
    return (l.size + l.align) / l.align * l.align
}

private fun verifyStructEquality(vc: VerifyContext, si: Int) {
    val st = vc.img.structs[si]
    verifyStructEqFn(vc, st, st.equalsFn, vc.structEqualsIndices[si], "equals", 2, IrNamed("bool", false))
    verifyStructEqFn(vc, st, st.hashFn, vc.structHashIndices[si], "hash", 1, IrNamed("u64", false))
    if (!st.typeParams.isEmpty()) {  // a type argument may be a reference
        if (st.equalsFn.isEmpty()) vc.error("generic struct '${st.name}' needs an 'equals' function")
        if (st.hashFn.isEmpty()) vc.error("generic struct '${st.name}' needs a 'hash' function")
    } else if (verifyStructHasRefs(vc, st.name)) {  // the runtime compares raw bytes, not references by `equals`
        if (st.equalsFn.isEmpty()) vc.error("struct '${st.name}' holds references, so it needs an 'equals' function")
        if (st.hashFn.isEmpty()) vc.error("struct '${st.name}' holds references, so it needs a 'hash' function")
    }

    for (f in st.fields) {
        val ft = f.type
        if (!(ft is IrStructType)) continue
        val innerIdx = vc.findStruct(ft.name)
        if (innerIdx < 0) continue
        val inner = vc.img.structs[innerIdx]
        if (st.equalsFn.isEmpty() && !inner.equalsFn.isEmpty()) {
            vc.error("struct '${st.name}' needs an 'equals' function, as its field ${f.name} has one")
        }
        if (st.hashFn.isEmpty() && !inner.hashFn.isEmpty()) {
            vc.error("struct '${st.name}' needs a 'hash' function, as its field ${f.name} has one")
        }
    }
}

// A struct's equality function takes the struct by value; a generic struct's is generic in the same parameters
// (unbounded) and takes `struct<S<#P0, ...>>` in its own.
private fun verifyStructEqFn(
    vc: VerifyContext,
    st: ImgStruct,
    fnName: String,
    fnIdx: Int,
    what: String,
    params: Int,
    ret: IrType
) {
    if (fnName.isEmpty()) return
    if (fnIdx < 0 || !vc.matchesFnRef(fnIdx, fnName)) {
        vc.error("struct '${st.name}': unresolved $what function '$fnName'")
        return
    }
    val f = vc.img.functions[fnIdx]
    var ok = !f.isExtern && !f.fallible && f.typeParams.size() == st.typeParams.size() && f.captures.isEmpty() &&
        f.numParams == params && verifyTypeEquals(f.ret, ret) && f.regs.size() >= params
    val selfArgs = ArrayList<IrType>()
    for (tp in f.typeParams) {
        val b = tp.bound
        if (tp.isThis || (b != null && !verifyIsVoid(b))) ok = false
        selfArgs.add(IrParamType(tp.name, false))
    }
    val self = IrStructType(IrQualName(st.name, selfArgs).render(), false)
    var i = 0
    while (ok && i < params) {
        ok = verifyTypeEquals(f.regs[i].type, self)
        i++
    }
    if (!ok) {
        vc.error("struct '${st.name}': '$fnName' does not have the signature of its $what function")
    }
}

private fun verifyStruct(vc: VerifyContext, st: ImgStruct) {
    if (verifyReservedTypeName(st.name) || st.name == "String" || st.name == "Any") {
        vc.error("struct name '${st.name}' is reserved")
    }
    if (!st.typeParams.isEmpty()) {
        verifyGenericStruct(vc, st)
        return
    }
    if (st.size == 0u || st.size > kVerifyMaxStructSize) {
        vc.error("struct '${st.name}' has size ${st.size}, it must be 1 to $kVerifyMaxStructSize")
    }
    if (st.align != 1u && st.align != 2u && st.align != 4u && st.align != 8u) {
        vc.error("struct '${st.name}' has alignment ${st.align}, it must be 1, 2, 4 or 8")
    } else if (st.size % st.align != 0u) {
        vc.error("struct '${st.name}': size ${st.size} is not a multiple of alignment ${st.align}")
    }
    val names = HashSet<String>()
    for (f in st.fields) {
        val what = "struct field ${st.name}.${f.name}"
        if (!names.add(f.name)) vc.error("duplicate $what")
        var fsize = 0uL
        val ft = f.type
        if (ft is IrStructType) {
            val innerIdx = vc.findStruct(ft.name)
            if (innerIdx < 0) {
                vc.error("$what names unknown struct '${ft.name}'")
                continue
            }
            if (!checkTypeWf(vc, ft, what)) continue
            val seen = HashSet<String>()
            if (structContains(vc, ft.name, st.name, seen)) {
                vc.error("$what: struct '${st.name}' cannot contain itself")
                continue
            }
            val sa = fieldSizeAlign(vc, ft, 0)
            if (sa == null) {
                vc.error("$what has type ${ft.render()}, which has no valid layout")
                continue
            }
            fsize = sa.size
        } else if (verifyIsOptValue(ft)) {
            fsize = 2uL * verifyTypeSize(verifyNonNull(ft)).toULong()
        } else if (verifyIsStructFieldType(ft)) {
            fsize = verifyTypeSize(ft).toULong()
        } else if (verifyIsRef(ft)) {  // a GC-scanned slot
            checkTypeWf(vc, ft, what)
            fsize = 8uL
            if (f.offset % 8u != 0u) vc.error("$what is a reference at offset ${f.offset}, which is not a multiple of 8")
        } else {
            vc.error("$what has type ${ft.render()}, only primitives, references and structs are allowed")
            continue
        }
        val end = f.offset.toULong() + fsize
        if (end > st.size.toULong()) {
            vc.error("$what ends at byte $end, past the size ${st.size}")
        }
    }
    // The GC reads every reference slot: no other field may overlap one.
    val refs = ArrayList<ULong>()
    structRefSlots(vc, st.name, 0uL, refs, 0)
    if (!refs.isEmpty() && st.align != 8u) vc.error("struct '${st.name}' holds references, so its alignment must be 8")
    if (refs.isEmpty()) return
    for (i in 0 until st.fields.size()) {
        val a = st.fields[i]
        val aAt = a.offset.toULong()
        val aEnd = aAt + verifyFieldSize(vc, a.type)
        for (k in i + 1 until st.fields.size()) {
            val b = st.fields[k]
            if (!fieldHoldsRefs(vc, a.type) && !fieldHoldsRefs(vc, b.type)) continue
            val bAt = b.offset.toULong()
            if (aAt < bAt + verifyFieldSize(vc, b.type) && bAt < aEnd) {
                vc.error("struct fields ${st.name}.${a.name} and ${b.name} overlap, and one of them holds a reference")
            }
        }
    }
}

// A generic struct is laid out per instantiation (sequentially), so it declares no size, alignment or offsets.
// Its fields may also have the types of its parameters.
private fun verifyGenericStruct(vc: VerifyContext, st: ImgStruct) {
    if (st.size != 0u || st.align != 0u) {
        vc.error("generic struct '${st.name}' must have size and alignment 0, it is laid out per instantiation")
    }
    checkTypeParams(vc, st.typeParams, "struct '${st.name}'")
    for (tp in st.typeParams) {
        val b = tp.bound
        if (tp.isThis || (b != null && !verifyIsVoid(b))) vc.error("struct '${st.name}': type parameter '${tp.name}' cannot have a bound")
    }
    val saved = vc.ctx
    vc.ctx = st.typeParams
    val names = HashSet<String>()
    for (f in st.fields) {
        val what = "struct field ${st.name}.${f.name}"
        if (!names.add(f.name)) vc.error("duplicate $what")
        if (f.offset != 0u) vc.error("$what has offset ${f.offset}, a generic struct's fields have offset 0")
        val ft = f.type
        if (!(ft is IrStructType) && !(ft is IrParamType) && !verifyIsOptValue(ft) && !verifyIsStructFieldType(ft) &&
            !verifyIsRef(ft)) {
            vc.error("$what has type ${ft.render()}, only primitives, references, structs and type parameters are allowed")
            continue
        }
        if (!checkTypeWf(vc, ft, what)) continue
        if (ft is IrStructType && structContains(vc, ft.name, st.name, HashSet<String>())) {
            vc.error("$what: struct '${st.name}' cannot contain itself")
        }
    }
    vc.ctx = saved
}

private fun fieldHoldsRefs(vc: VerifyContext, t: IrType): Boolean =
    verifyIsRef(t) || (t is IrStructType && verifyStructHasRefs(vc, t.name))

// The bytes a struct field of closed type `t` takes (0 for an unknown struct).
private fun verifyFieldSize(vc: VerifyContext, t: IrType): ULong {
    val sa = fieldSizeAlign(vc, t, 0)
    return if (sa == null) 0uL else sa.size
}

// Adds the byte offsets of the reference slots in a value of struct type `name` at `base` (nested structs included).
private fun structRefSlots(vc: VerifyContext, name: String, base: ULong, out: ArrayList<ULong>, depth: Int) {
    val l = verifyValueLayout(vc, name, depth)
    if (l == null) return  // unknown, open or a containment cycle, reported elsewhere
    for (i in 0 until l.types.size()) {
        val ft = l.types[i]
        if (verifyIsRef(ft)) out.add(base + l.offsets[i])
        else if (ft is IrStructType) structRefSlots(vc, ft.name, base + l.offsets[i], out, depth + 1)
    }
}

// Whether struct type `name` (with its arguments, if any) holds a reference, here or in a nested struct. An open
// instantiation of a generic struct may: a type argument may be one.
fun verifyStructHasRefs(vc: VerifyContext, name: String): Boolean {
    val idx = vc.findStruct(name)
    if (idx < 0) return false
    if (verifyValueLayout(vc, name, 0) == null) return !vc.img.structs[idx].typeParams.isEmpty()
    val refs = ArrayList<ULong>()
    structRefSlots(vc, name, 0uL, refs, 0)
    return !refs.isEmpty()
}

private fun interfaceExtends(vc: VerifyContext, subIdx: Int, targetIdx: Int, seen: HashSet<Int>): Boolean {
    if (subIdx == targetIdx) return true
    if (!seen.add(subIdx)) return false
    val info = vc.classInfos[subIdx]
    for (si in info.superInterfaceIndices) {
        if (si in 0..<vc.img.classes.size() && interfaceExtends(vc, si, targetIdx, seen)) return true
    }
    return false
}

private fun verifyVMethodImpl(
    vc: VerifyContext,
    ownerIdx: Int,
    label: String,
    slot: VerifyMethodView,
    implName: String,
    implIdx: Int,
    fallible: Boolean
) {
    val params = slot.params
    val ret = slot.ret
    val owner = vc.img.classes[ownerIdx]
    if (implIdx < 0 || !vc.matchesFnRef(implIdx, implName)) {
        vc.error("$label references unknown function '$implName'")
        return
    }
    val fn = vc.img.functions[implIdx]
    if (restrictedInitBody(vc, fn) >= 0) {
        vc.error("$label implementation '${fn.name}' initializes readonly fields and cannot be a method")
        return
    }
    if (fn.fallible != fallible) {
        vc.error("$label implementation '${fn.name}' is ${if (fn.fallible) "" else "not "}fallible, unlike the slot")
    }
    if (fn.numParams != 1 + params.size()) {
        vc.error("$label implementation '${fn.name}' expects ${fn.numParams} parameter(s), slot needs ${1 + params.size()}")
        return
    }
    val own = fn.typeParams.size() - fn.numThisTparams
    if (own != slot.typeParams.size()) {
        vc.error("$label implementation '${fn.name}' has $own type parameter(s) of its own, slot needs ${slot.typeParams.size()}")
        return
    }
    var view = ArrayList<IrType>()
    val self = verifyClassSelfType(owner)
    if (fn.numThisTparams > 0) {
        val v = verifyAsSuper(vc, self, verifyClassName(fn.regs[0].type), 0)
        if (v == null) {
            vc.error("$label implementation '${fn.name}' receiver type ${fn.regs[0].type.render()} is not compatible with ${self.render()}")
            return
        }
        view = verifyClassTypeArgs(v)
    }
    // The implementation's own type parameters stand for the slot's, in order.
    if (own > 0) {
        if (view.size() != fn.numThisTparams) return
        val both = ArrayList<IrType>()
        both.addAll(view)
        for (tp in slot.typeParams) both.add(IrParamType(tp.name, false))
        view = both
        for (j in 0 until own) {
            val have = fn.typeParams[fn.numThisTparams + j].bound
            val want = slot.typeParams[j].bound
            val seen = if (have == null) null else verifyTypeSubst(have, view, fn.typeParams)
            val same = if (seen == null) want == null && have == null else want != null && verifyTypeEquals(seen, want)
            if (!same) vc.error("$label implementation '${fn.name}' declares other bounds for its type parameters than the slot")
        }
    }
    val recvSeen = verifyTypeSubst(fn.regs[0].type, view, fn.typeParams)
    if (recvSeen == null || !verifyIsSubtype(vc, self, recvSeen)) {
        vc.error("$label implementation '${fn.name}' receiver type ${fn.regs[0].type.render()} is not compatible with ${self.render()}")
    }
    for (k in 0 until params.size()) {
        val pSeen = verifyTypeSubst(fn.regs[1 + k].type, view, fn.typeParams)
        if (pSeen == null || !verifyTypeEquals(pSeen, params[k])) {
            val pStr = if (pSeen != null) pSeen.render() else "void"
            vc.error("$label implementation '${fn.name}' parameter ${k + 2} has type $pStr, expected ${params[k].render()}")
        }
    }
    val rSeen = verifyTypeSubst(fn.ret, view, fn.typeParams)
    if (rSeen == null || !verifyTypeEquals(rSeen, ret)) {
        val rStr = if (rSeen != null) rSeen.render() else "void"
        vc.error("$label implementation '${fn.name}' returns $rStr, expected ${ret.render()}")
    }
}

// A box (docs/language/structs.md §4): a plain class holding one value of a struct
// or primitive type, under ValueType (a struct's box) or Any (a primitive's).
// Nothing extends it, so a lookalike or a subclass cannot pass for another
// value's box.
private fun verifyBox(vc: VerifyContext, c: ImgClass, bo: IrType, structNames: HashSet<String>) {
    val what = "box '${c.name}'"
    val isStruct = bo is IrStructType && !bo.nullable
    if (bo is IrStructType && !isStruct) vc.error("$what holds ${bo.render()}, not a value type")
    else if (isStruct && !structNames.contains(irClassText((bo as IrStructType).name).base)) vc.error("$what holds unknown ${bo.render()}")
    else if (!isStruct && (!verifyIsStructFieldType(bo) || verifyIsNullable(bo))) vc.error("$what holds ${bo.render()}, not a value type")
    // A generic struct's box is generic in the same (unbounded) parameters and holds `struct<S<#P0, ...>>` in its own.
    var generic = false
    if (isStruct) {
        val si = vc.findStruct((bo as IrStructType).name)
        if (si >= 0) generic = !vc.img.structs[si].typeParams.isEmpty()
        if (si >= 0 && generic) {
            val args = ArrayList<IrType>()
            for (tp in c.typeParams) args.add(IrParamType(tp.name, false))
            val want = IrStructType(IrQualName(vc.img.structs[si].name, args).render(), false)
            var ok = c.typeParams.size() == vc.img.structs[si].typeParams.size() && verifyTypeEquals(bo, want)
            for (tp in c.typeParams) {
                val b = tp.bound
                if (b != null && !verifyIsVoid(b)) ok = false
            }
            if (!ok) vc.error("$what holds ${bo.render()}: a generic struct's box takes its type parameters, unbounded")
        }
    }
    if (c.isInterface || c.isAbstract || (!generic && !c.typeParams.isEmpty())) {
        vc.error("$what must be a ${if (generic) "" else "non-generic "}concrete class")
    }
    // std's ValueType, module-qualified once linked; Any is never qualified.
    // With `Any` and `ValueType` as traits, boxes list them in `ifaceImpls` instead of `parent`.
    var hasValueType = false
    var hasAny = false
    for (ii in c.ifaceImpls) {
        if (ii.iface == "ValueType" || ii.iface == "[std]ValueType") hasValueType = true
        if (ii.iface == "Any") hasAny = true
    }
    val parentOk = if (isStruct) {
        (c.parent == "ValueType" || c.parent == "[std]ValueType") || (c.parent.isEmpty() && hasValueType && hasAny)
    } else {
        c.parent == "Any" || (c.parent.isEmpty() && hasAny)
    }
    if (!parentOk || !c.parentArgs.isEmpty()) {
        vc.error("$what must extend ${if (isStruct) "ValueType" else "Any"}, not '${c.parent}'")
    }
    if (c.fields.size() != 1 || c.fields[0].name != c.boxField || c.fields[0].readonly ||
        !verifyTypeEquals(c.fields[0].type, bo)) {
        vc.error("$what must have exactly one field, '${c.boxField}: ${bo.render()}'")
    }
}

private fun inlineFieldCount(c: ImgClass): Int {
    var n = 0
    for (f in c.fields) if (f.inlineArray) n++
    return n
}

// An inline array (docs/design/inline-fields.md) is a non-null `Array` or `ImmutableArray` of a primitive element,
// the tail of an exact class that is not generic: nothing else could size or lay out the object.
private fun verifyInlineField(vc: VerifyContext, c: ImgClass, f: ImgField, what: String) {
    if (c.isInterface || c.isAbstract) vc.error("$what: an interface or abstract class cannot have an inline array")
    if (!c.typeParams.isEmpty()) vc.error("$what: a generic class cannot have an inline array")
    val t = f.type
    if (!verifyIsArray(t) || verifyIsNullable(t) || verifyArrayKind(t) == ArrayKind.ReadOnly) {
        vc.error("$what is an inline array of type ${t.render()}, expected ref<Array<T>> or ref<ImmutableArray<T>>")
        return
    }
    val elem = verifyArrayElem(t)
    val kind = verifyStorageClass(vc.ctx, elem)
    when (kind) {
        TypeKind.I8, TypeKind.U8, TypeKind.I16, TypeKind.U16, TypeKind.I32, TypeKind.I64, TypeKind.F64, TypeKind.Bool -> {}
        else -> vc.error("$what is an inline array of ${elem.render()}: only primitive elements are supported")
    }
}

private fun verifyClass(vc: VerifyContext, ci: Int) {
    val c = vc.img.classes[ci]
    val info = vc.classInfos[ci]
    vc.ctx = c.typeParams

    if (verifyReservedTypeName(c.name)) vc.error("class name '${c.name}' is reserved")
    checkTypeParams(vc, c.typeParams, "class '${c.name}'")
    if (c.superInterfaceArgs.size() > c.superInterfaces.size()) {
        vc.error("interface '${c.name}' has more super-interface argument lists than super-interfaces")
    }
    var siArgIdx = 0
    while (siArgIdx < c.superInterfaces.size() && siArgIdx < c.superInterfaceArgs.size()) {
        checkTypeWf(vc, verifyRefClass(c.superInterfaces[siArgIdx], c.superInterfaceArgs[siArgIdx]), "interface '${c.name}': super-interface")
        siArgIdx++
    }

    if (c.isInterface) {
        if (!c.parent.isEmpty()) vc.error("interface '${c.name}' cannot have a parent class")
        if (!c.fields.isEmpty()) vc.error("interface '${c.name}' cannot have fields")
        if (!c.ifaceImpls.isEmpty()) vc.error("interface '${c.name}' cannot have iface impls")
        if (!c.overrides.isEmpty()) vc.error("interface '${c.name}' cannot have overrides")
        val seenSi = HashSet<Int>()
        for (i in 0 until c.superInterfaces.size()) {
            val si = if (i < info.superInterfaceIndices.size()) info.superInterfaceIndices[i] else -1
            if (si !in 0..<vc.img.classes.size() || vc.img.classes[si].name != c.superInterfaces[i]) {
                vc.error("interface '${c.name}' has unknown super-interface '${c.superInterfaces[i]}'")
            } else if (!vc.img.classes[si].isInterface) {
                vc.error("interface '${c.name}' cannot extend class '${c.superInterfaces[i]}'")
            } else {
                if (!seenSi.add(si)) {
                    vc.error("interface '${c.name}' lists super-interface '${c.superInterfaces[i]}' twice")
                }
                val cycleSeen = HashSet<Int>()
                if (interfaceExtends(vc, si, ci, cycleSeen)) {
                    vc.error("interface '${c.name}' has an inheritance cycle")
                }
            }
        }
    } else if (!c.superInterfaces.isEmpty()) {
        vc.error("class '${c.name}' cannot declare super_interfaces (use iface impls)")
    }

    if (!c.parent.isEmpty() && !c.isInterface) {
        val pIdx = info.parentIndex
        if (pIdx !in 0..<vc.img.classes.size() || vc.img.classes[pIdx].name != c.parent) {
            vc.error("class '${c.name}' has unknown parent '${c.parent}'")
        } else if (vc.img.classes[pIdx].isInterface) {
            vc.error("class '${c.name}' cannot extend interface '${c.parent}'")
        } else {
            val seen = HashSet<Int>()
            seen.add(ci)
            var cur = pIdx
            var cycle = false
            while (cur in 0..<vc.img.classes.size()) {
                if (!seen.add(cur)) {
                    cycle = true
                    break
                }
                cur = vc.classInfos[cur].parentIndex
            }
            if (vc.img.classes[pIdx].boxOf != null) vc.error("class '${c.name}' cannot extend box '${c.parent}'")
            if (cycle) vc.error("class '${c.name}' has an inheritance cycle")
            else checkTypeWf(vc, verifyRefClass(c.parent, c.parentArgs), "class '${c.name}': parent")
        }
    }

    val fields = HashSet<String>()
    for (f in c.fields) {
        val what = "field ${c.name}.${f.name}"
        if (!fields.add(f.name)) vc.error("duplicate $what")
        if (!verifyIsStorageType(f.type) || verifyIsByref(f.type)) vc.error("$what has type ${f.type.render()}")
        checkTypeWf(vc, f.type, what)
        if (f.inlineArray) verifyInlineField(vc, c, f, what)
    }
    if (inlineFieldCount(c) > 1) vc.error("class '${c.name}' has more than one inline array")
    if (!c.parent.isEmpty() && !c.isInterface) {
        val pIdx = info.parentIndex
        if (pIdx in 0..<vc.img.classes.size() && inlineFieldCount(vc.img.classes[pIdx]) > 0) {
            vc.error("class '${c.name}' cannot extend '${c.parent}', which has an inline array")
        }
    }

    val vnames = HashSet<String>()
    for (vm in c.vdecls) {
        val what = "virtual method ${c.name}.${vm.name}"
        val scope = vmethodScope(c.typeParams, vm.typeParams)
        val sig = verifySignatureSuffix(vm.params, scope)
        if (!vnames.add(vm.name + sig)) vc.error("duplicate $what$sig")
        vc.ctx = scope
        if (!vm.typeParams.isEmpty()) checkTypeParams(vc, scope, what)
        checkTypeWf(vc, vm.ret, what)
        if (verifyIsByref(vm.ret)) vc.error("$what returns a byref")
        for (pt in vm.params) {
            if (!verifyIsRegisterType(pt) || verifyIsByref(pt)) {
                vc.error("$what has invalid parameter type ${pt.render()}")
            }
            checkTypeWf(vc, pt, what)
        }
        if (!vm.impl.isEmpty()) {
            var view = VerifyMethodView(vm.params, vm.ret, vm.typeParams)
            for (slot in info.vtable) {
                if (slot.declClass == ci && slot.name == vm.name && slot.declSig == sig) {
                    view = VerifyMethodView(slot.params, slot.ret, slot.typeParams)
                }
            }
            vc.ctx = vmethodScope(c.typeParams, view.typeParams)
            verifyVMethodImpl(vc, ci, what, view, vm.impl, vc.resolveFn(vm.impl), vm.fallible)
        }
        vc.ctx = c.typeParams
    }

    for (oi in 0 until c.overrides.size()) {
        val ov = c.overrides[oi]
        val what = "override ${c.name}.${ov.cls}::${ov.name}"
        val slotIdx = info.overrideSlots[oi]
        if (slotIdx !in 0..<info.vtable.size()) {
            vc.error("$what names no inherited virtual method ${ov.sig}")
            continue
        }
        val slot = info.vtable[slotIdx]
        if (!ov.impl.isEmpty()) {
            vc.ctx = vmethodScope(c.typeParams, slot.typeParams)
            val view = VerifyMethodView(slot.params, slot.ret, slot.typeParams)
            verifyVMethodImpl(vc, ci, what, view, ov.impl, info.overrideImplIndices[oi], slot.fallible)
            vc.ctx = c.typeParams
        }
    }

    if (!c.isInterface && !c.isAbstract) {
        for (slot in info.vtable) {
            if (slot.impl.isEmpty()) {
                vc.error("concrete class '${c.name}' has abstract virtual method ${c.name}.${slot.name}")
            }
        }
    }

    val implementedIfaces = HashSet<Int>()
    val implementedIfaceList = ArrayList<Int>()
    for (ii in info.ifaceImpls) {
        val ifaceIdx = ii.ifaceIndex
        if (ifaceIdx !in 0..<vc.img.classes.size() || vc.img.classes[ifaceIdx].name != ii.iface) {
            vc.error("class '${c.name}' implements unknown interface '${ii.iface}'")
            continue
        }
        val iface = vc.img.classes[ifaceIdx]
        if (!iface.isInterface) {
            vc.error("class '${c.name}' iface entry '${ii.iface}' is not an interface")
            continue
        }
        if (!implementedIfaces.add(ifaceIdx)) {
            vc.error("class '${c.name}' lists interface '${ii.iface}' twice")
        } else {
            implementedIfaceList.add(ifaceIdx)
        }
        if (!checkTypeWf(vc, verifyRefClass(ii.iface, ii.ifaceArgs), "class '${c.name}': interface")) {
            continue
        }
        val ifaceInfo = vc.classInfos[ifaceIdx]
        if (ii.impls.size() != ifaceInfo.vtable.size()) {
            vc.error("class '${c.name}' impl for interface '${ii.iface}' has ${ii.impls.size()} slot(s), expected ${ifaceInfo.vtable.size()}")
            continue
        }
        for (j in 0 until ii.impls.size()) {
            val slot = ifaceInfo.vtable[j]
            val label = "class '${c.name}' iface '${ii.iface}.${slot.name}'"
            if (ii.impls[j].isEmpty()) {
                if (!c.isAbstract) vc.error("$label is unimplemented on concrete class")
            } else {
                val fnIdx = if (j < ii.implIndices.size()) ii.implIndices[j] else -1
                var view = verifyMethodView(slot.params, slot.ret, slot.typeParams, iface.typeParams, ii.ifaceArgs)
                if (view == null) {
                    val none = IrNamed("void", false)
                    val params = ArrayList<IrType>()
                    for (k in 0 until slot.params.size()) params.add(none)
                    view = VerifyMethodView(params, none, slot.typeParams)
                }
                vc.ctx = vmethodScope(c.typeParams, view.typeParams)
                verifyVMethodImpl(vc, ci, label, view, ii.impls[j], fnIdx, slot.fallible)
                vc.ctx = c.typeParams
            }
        }
    }

    for (ifaceIdx in implementedIfaceList) {
        for (si in vc.classInfos[ifaceIdx].superInterfaceIndices) {
            if (si in 0..<vc.img.classes.size() && !implementedIfaces.contains(si)) {
                vc.error("class '${c.name}' implements '${vc.img.classes[ifaceIdx].name}' but is missing its super-interface '${vc.img.classes[si].name}'")
            }
        }
    }

    // `Any` is the root of every object: a class, or (traits and composition, stage 2C) a trait the runtime shares
    // with arrays and closures (MethodTable adopt_any_vtable). Either way it has no parent, type parameters or fields.
    if (c.name == "Any" && (!c.parent.isEmpty() || !c.typeParams.isEmpty() || !c.fields.isEmpty())) {
        vc.error("'Any' cannot be generic, or have a parent or fields")
    }
    // The runtime calls `equals` and `hashCode` itself and has no error edge.
    if (c.name == "Any") {
        for (vm in c.vdecls) if (vm.fallible) vc.error("method 'Any.${vm.name}' cannot be fallible")
    }
    if (c.name == "String") {
        if (c.isInterface || c.isAbstract || (!c.parent.isEmpty() && c.parent != "Any") || !c.typeParams.isEmpty()) {
            vc.error("class 'String' cannot be an interface, abstract, generic, or have a parent other than 'Any'")
        }
        val expectedBytes = verifyRefArray(IrNamed("u8", false), ArrayKind.Immutable)
        // The one layout the runtime knows (StringObject): the bytes inline in the object, no other field.
        val inlineBytes = c.fields.size() == 1 && c.fields[0].inlineArray &&
            (verifyTypeEquals(c.fields[0].type, expectedBytes) ||
             verifyTypeEquals(c.fields[0].type, verifyRefArray(IrNamed("u8", false), ArrayKind.Mutable)))
        if (!inlineBytes) {
            vc.error("class 'String' must have a single inline ref<Array<u8>> or ref<ImmutableArray<u8>>")
        }
    }

    vc.ctx = null
}
