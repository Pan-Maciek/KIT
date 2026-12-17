// Binary module image linker (`.kimg`): merges module parts, checks module
// visibility and resolves references like `link_module` in `src/ir/link.cpp`.

// Why the parts of a program cannot be linked, as a message for the user.

import kit.collection.*
import kit.core.*

error class LinkError(val message: String)

private class LinkIndex(val at: Int)

private class LinkVSlot(
    val name: String,
    var impl: String,
    var ret: IrType,
    val params: ArrayList<IrType>,
    val meta: IrMeta,
    val declClass: Int,
    val declSig: String,
    // A generic method's own parameters, renamed `$j` here so that a subclass's cannot capture them.
    val typeParams: ArrayList<IrTypeParam>,
    // What a signature of this method can name: the declaring class's parameters, then the method's as declared.
    val sigScope: ArrayList<IrTypeParam>,
    val fallible: Boolean
)

private class LinkOverride(
    val cls: String,
    val name: String,
    var sig: String,
    var impl: String
)

private class LinkIfaceEntry(
    val name: String,
    var sig: String,
    var impl: String
)

private class LinkIfaceImpl(
    val iface: String,
    val ifaceArgs: ArrayList<IrType>,
    val entries: ArrayList<LinkIfaceEntry>,
    var ifaceIndex: Int
)

private class LinkClass(
    val name: String,
    val isInterface: Boolean,
    val isAbstract: Boolean,
    val parent: String,
    val superInterfaces: ArrayList<String>,
    val fields: ArrayList<ImgField>,
    val vdecls: ArrayList<ImgVMethod>,
    val vdeclsImpls: ArrayList<String>,
    val overrides: ArrayList<LinkOverride>,
    val ifaceImpls: ArrayList<LinkIfaceImpl>,
    val typeParams: ArrayList<IrTypeParam>,
    val parentArgs: ArrayList<IrType>,
    val superInterfaceArgs: ArrayList<ArrayList<IrType>>,
    val meta: IrMeta,
    var parentIndex: Int,
    val superInterfaceIndices: ArrayList<Int>,
    val vtable: ArrayList<LinkVSlot>
) {
    var boxOf: IrType? = null
    var boxField: String = ""
    var immortalCount: Int = 0
    var immortalInit: String = ""
}

private class LinkGlobal(
    val name: String,
    val type: IrType,
    var init: String,
    val meta: IrMeta
)

private class LinkStruct(
    val name: String,
    val size: UInt,
    val align: UInt,
    var equalsFn: String,
    var hashFn: String,
    val fields: ArrayList<ImgStructField>,
    val meta: IrMeta,
    val typeParams: ArrayList<IrTypeParam>
)

private class LinkCall(
    val refIndex: Int,
    val callee: String,
    val method: String,
    var sig: String,
    val args: ArrayList<Int>,
    val typeArgs: ArrayList<IrType>,
    var calleeIndex: Int,
    var slotIndex: Int,
    val errReg: Int?,
    val okBlock: Int,
    val errBlock: Int
)

private class LinkMember(
    val cls: String,
    val field: String,
    val typeArgs: ArrayList<IrType>,
    var classIndex: Int,
    var structIndex: Int,
    var fieldIndex: Int
)

private class LinkGlobalRef(
    val name: String,
    var globalIndex: Int
)

private class LinkFunction(
    val src: ImgFunction,
    val calls: ArrayList<LinkCall>,
    val members: ArrayList<LinkMember>,
    val globals: ArrayList<LinkGlobalRef>
)

fun linkImages(parts: ArrayList<ImgImage>): LinkError!ImgImage {
    val modSet = HashSet<String>()
    val glbSet = HashSet<String>()
    val stSet = HashSet<String>()
    val clsMap = HashMap<String, LinkIndex>()
    val cSymbols = HashMap<String, ImgFunction>()
    val fnMap = HashMap<String, LinkIndex>()

    val outModules = ArrayList<ImgModuleDef>()
    var outEntry = ""
    val outGlobals = ArrayList<LinkGlobal>()
    val outStructs = ArrayList<LinkStruct>()
    val outClasses = ArrayList<LinkClass>()
    val outFunctions = ArrayList<LinkFunction>()

    for (part in parts) {
        for (d in part.modules) {
            if (!modSet.add(d.name)) return LinkError("duplicate module '${d.name}'")
            outModules.add(d)
        }
        if (!part.entry.isEmpty()) {
            if (!outEntry.isEmpty() && outEntry != part.entry) {
                return LinkError("two entry functions, '$outEntry' and '${part.entry}'")
            }
            outEntry = part.entry
        }
        for (g in part.globals) {
            if (!glbSet.add(g.name)) return LinkError("duplicate global '${g.name}'")
            outGlobals.add(LinkGlobal(g.name, g.type, g.init, g.meta))
        }
        for (st in part.structs) {
            if (!stSet.add(st.name)) return LinkError("duplicate struct '${st.name}'")
            outStructs.add(LinkStruct(st.name, st.size, st.align, st.equalsFn, st.hashFn, st.fields, st.meta, st.typeParams))
        }
        for (c in part.classes) {
            val existing = clsMap[c.name]
            if (existing != null) {
                val other = outClasses[existing.at]
                if (c.meta.kind == GeneratedKind.Tuple && imgClassEquals(toImgClass(other), c)) continue
                return LinkError("duplicate class '${c.name}'")
            }
            clsMap[c.name] = LinkIndex(outClasses.size())
            outClasses.add(fromImgClass(c))
        }
        for (f in part.functions) {
            if (f.bindingKind == BindingKind.C) {
                val prior = cSymbols[f.bindingName]
                if (prior != null && !sameExternSig(f, prior))
                    return LinkError("conflicting signatures for C symbol '${f.bindingName}'")
                cSymbols[f.bindingName] = f
            }
            val sig = imgFunctionSig(f)
            val key = f.name + sig
            val existing = fnMap[key]
            if (existing != null) {
                val other = outFunctions[existing.at].src
                if (f.isExtern && f.bindingKind == other.bindingKind &&
                    f.binding() == other.binding() && sameExternSig(f, other)) {
                    continue
                }
                if (f.meta.kind == GeneratedKind.Tuple && imgFunctionEquals(other, f)) continue
                return LinkError("duplicate function '${f.name}' with signature $sig")
            }
            fnMap[key] = LinkIndex(outFunctions.size())
            outFunctions.add(fromImgFunction(f))
        }
    }

    try linkProgram(outModules, outGlobals, outStructs, outClasses, outFunctions)
    try checkModules(outModules, outGlobals, outStructs, outClasses, outFunctions)

    if (!outEntry.isEmpty() && resolveFnRef(outEntry, outFunctions) == null) {
        return LinkError("unknown entry function '$outEntry'")
    }

    val finalGlobals = ArrayList<ImgGlobal>()
    for (g in outGlobals) finalGlobals.add(ImgGlobal(g.name, g.type, g.init, g.meta))

    val finalStructs = ArrayList<ImgStruct>()
    for (st in outStructs) {
        val out = ImgStruct(st.name, st.size, st.align, st.equalsFn, st.hashFn, st.fields, st.meta)
        out.typeParams = st.typeParams
        finalStructs.add(out)
    }

    val finalClasses = ArrayList<ImgClass>()
    for (c in outClasses) finalClasses.add(toImgClass(c))

    val finalFunctions = ArrayList<ImgFunction>()
    for (fn in outFunctions) finalFunctions.add(toImgFunction(fn))

    return ImgImage(
        kFormatVersion,
        0u,
        0uL,
        true,
        ArrayList<ImgSectionEntry>(),
        ArrayList<String>(),
        ArrayList<IrType>(),
        ArrayList<ImgMethodRef>(),
        outModules,
        finalGlobals,
        outEntry,
        finalClasses,
        finalStructs,
        finalFunctions
    )
}

private fun fromImgClass(c: ImgClass): LinkClass {
    val vdImpls = ArrayList<String>()
    for (vd in c.vdecls) vdImpls.add(vd.impl)
    val ovs = ArrayList<LinkOverride>()
    for (ov in c.overrides) ovs.add(LinkOverride(ov.cls, ov.name, ov.sig, ov.impl))
    val iis = ArrayList<LinkIfaceImpl>()
    for (ii in c.ifaceImpls) {
        val es = ArrayList<LinkIfaceEntry>()
        for (e in ii.entries) es.add(LinkIfaceEntry(e.name, e.sig, e.impl))
        iis.add(LinkIfaceImpl(ii.iface, ii.ifaceArgs, es, -1))
    }
    val lc = LinkClass(
        c.name, c.isInterface, c.isAbstract, c.parent, c.superInterfaces,
        c.fields, c.vdecls, vdImpls, ovs, iis,
        c.typeParams, c.parentArgs, c.superInterfaceArgs, c.meta,
        -1, ArrayList<Int>(), ArrayList<LinkVSlot>()
    )
    lc.boxOf = c.boxOf
    lc.boxField = c.boxField
    lc.immortalCount = c.immortalCount
    lc.immortalInit = c.immortalInit
    return lc
}

private fun toImgClass(c: LinkClass): ImgClass {
    val vds = ArrayList<ImgVMethod>()
    for (i in 0 until c.vdecls.size()) {
        val vd = c.vdecls[i]
        vds.add(ImgVMethod(vd.name, c.vdeclsImpls[i], vd.ret, vd.params, vd.meta, vd.typeParams, vd.fallible))
    }
    val ovs = ArrayList<ImgOverride>()
    for (ov in c.overrides) ovs.add(ImgOverride(ov.cls, ov.name, ov.sig, ov.impl))
    val iis = ArrayList<ImgIfaceImpl>()
    for (ii in c.ifaceImpls) {
        val es = ArrayList<ImgIfaceEntry>()
        for (e in ii.entries) es.add(ImgIfaceEntry(e.name, e.sig, e.impl))
        iis.add(ImgIfaceImpl(ii.iface, ii.ifaceArgs, es))
    }
    val ic = ImgClass(
        c.name, c.isInterface, c.isAbstract, c.parent, c.superInterfaces,
        c.fields, vds, ovs, iis, c.typeParams, c.parentArgs, c.superInterfaceArgs, c.meta
    )
    ic.boxOf = c.boxOf
    ic.boxField = c.boxField
    ic.immortalCount = c.immortalCount
    ic.immortalInit = c.immortalInit
    return ic
}

private fun fromImgFunction(f: ImgFunction): LinkFunction {
    val calls = ArrayList<LinkCall>()
    for (c in f.calls) {
        calls.add(LinkCall(c.refIndex, c.callee, c.method, c.sig, c.args, c.typeArgs, -1, -1,
            c.errReg, c.okBlock, c.errBlock))
    }
    val members = ArrayList<LinkMember>()
    for (m in f.members) members.add(LinkMember(m.cls, m.field, m.typeArgs, -1, -1, -1))
    val globals = ArrayList<LinkGlobalRef>()
    for (g in f.globals) globals.add(LinkGlobalRef(g, -1))
    return LinkFunction(f, calls, members, globals)
}

private fun toImgFunction(f: LinkFunction): ImgFunction {
    val s = f.src
    val calls = ArrayList<ImgCall>()
    for (c in f.calls) {
        calls.add(ImgCall(c.refIndex, c.callee, c.method, c.sig, c.args, c.typeArgs, c.errReg, c.okBlock, c.errBlock))
    }
    return ImgFunction(
        s.name, s.ret, s.numParams, s.bindingKind, s.fallible, s.numThisTparams,
        s.typeParams, s.captures, s.regs, s.strings, s.bindingName, s.meta,
        calls, s.members, s.globals, s.typeOps, s.consts, s.switches, s.handlers, s.blocks, s.sources
    )
}

private fun linkProgram(
    modules: ArrayList<ImgModuleDef>,
    globals: ArrayList<LinkGlobal>,
    structs: ArrayList<LinkStruct>,
    classes: ArrayList<LinkClass>,
    functions: ArrayList<LinkFunction>
): LinkError!Unit {
    canonicalizeDeclSigs(globals, structs, classes, functions)

    val fnNames = HashMap<String, LinkIndex>()
    val overloaded = HashSet<String>()
    val fnKeys = HashMap<String, LinkIndex>()
    for (i in 0 until functions.size()) {
        val f = functions[i].src
        if (f.name in fnNames) overloaded.add(f.name)
        else fnNames[f.name] = LinkIndex(i)
        val key = f.name + imgFunctionSig(f)
        if (key !in fnKeys) fnKeys[key] = LinkIndex(i)
    }

    val clsMap = HashMap<String, LinkIndex>()
    for (i in 0 until classes.size()) {
        val name = classes[i].name
        if (name !in clsMap) clsMap[name] = LinkIndex(i)
    }

    val glsMap = HashMap<String, LinkIndex>()
    for (i in 0 until globals.size()) {
        val name = globals[i].name
        if (name !in glsMap) glsMap[name] = LinkIndex(i)
    }

    val stsMap = HashMap<String, LinkIndex>()
    for (i in 0 until structs.size()) {
        val name = structs[i].name
        if (name !in stsMap) stsMap[name] = LinkIndex(i)
    }

    for (g in globals) {
        if (g.init.isEmpty()) continue
        if (lookupFn(g.init, fnNames, overloaded, fnKeys) < 0) {
            return LinkError("global '${g.name}': unknown initializer function '${g.init}'")
        }
    }

    for (st in structs) {
        if (!st.equalsFn.isEmpty() && lookupFn(st.equalsFn, fnNames, overloaded, fnKeys) < 0) {
            return LinkError("struct '${st.name}': unknown function '${st.equalsFn}'")
        }
        if (!st.hashFn.isEmpty() && lookupFn(st.hashFn, fnNames, overloaded, fnKeys) < 0) {
            return LinkError("struct '${st.name}': unknown function '${st.hashFn}'")
        }
    }

    for (c in classes) {
        if (!c.immortalInit.isEmpty() && lookupFn(c.immortalInit, fnNames, overloaded, fnKeys) < 0) {
            return LinkError("class '${c.name}': unknown initializer function '${c.immortalInit}'")
        }
        c.parentIndex = -1
        if (!c.parent.isEmpty()) {
            val pi = clsMap[c.parent]
            if (pi == null) return LinkError("class '${c.name}': unknown parent class '${c.parent}'")
            c.parentIndex = pi.at
        }
        for (si in c.superInterfaces) {
            val idx = clsMap[si]
            if (idx == null) return LinkError("interface '${c.name}': unknown super-interface '$si'")
            c.superInterfaceIndices.add(idx.at)
        }
        for (ii in c.ifaceImpls) {
            val idx = clsMap[ii.iface]
            if (idx == null) return LinkError("class '${c.name}': unknown interface '${ii.iface}'")
            ii.ifaceIndex = idx.at
        }
    }

    try linkDispatch(classes, functions, clsMap, fnNames, overloaded, fnKeys)

    canonicalizeCallSigs(classes, functions, clsMap)

    for (fn in functions) {
        val fName = fn.src.name
        for (ci in fn.calls) {
            ci.slotIndex = -1
            if (ci.callee.isEmpty() && ci.method.isEmpty()) continue
            if (ci.method.isEmpty()) {
                ci.calleeIndex = lookupFn(ci.callee + ci.sig, fnNames, overloaded, fnKeys)
                if (ci.calleeIndex < 0) {
                    val kind = if (ci.callee in fnNames) "unknown or ambiguous" else "unknown"
                    return LinkError("function '$fName': call to $kind function '${ci.callee}${ci.sig}'")
                }
            } else {
                val cIdx = clsMap[ci.callee]
                if (cIdx == null) return LinkError("function '$fName': virtual call on unknown type '${ci.callee}'")
                ci.calleeIndex = cIdx.at
                ci.slotIndex = vmethodIndex(classes[ci.calleeIndex], ci.method, ci.sig)
                if (ci.slotIndex < 0) {
                    return LinkError("function '$fName': type '${ci.callee}' has no (unambiguous) virtual method '${ci.method}${ci.sig}'")
                }
            }
        }
        for (mr in fn.members) {
            val cIdx = clsMap[mr.cls]
            if (cIdx != null) {
                mr.classIndex = cIdx.at
            } else {
                val sIdx = stsMap[mr.cls]
                if (sIdx == null) return LinkError("function '$fName': unknown class '${mr.cls}'")
                mr.structIndex = sIdx.at
            }
            if (mr.field.isEmpty()) continue
            if (mr.structIndex >= 0) {
                val st = structs[mr.structIndex]
                mr.fieldIndex = structFieldIndex(st, mr.field)
                if (mr.fieldIndex < 0) return LinkError("function '$fName': struct '${mr.cls}' has no field '${mr.field}'")
            } else {
                val c = classes[mr.classIndex]
                mr.fieldIndex = classFieldIndex(c, mr.field)
                if (mr.fieldIndex < 0) return LinkError("function '$fName': class '${mr.cls}' has no field '${mr.field}'")
            }
        }
        for (gr in fn.globals) {
            val gIdx = glsMap[gr.name]
            if (gIdx == null) return LinkError("function '$fName': unknown global '${gr.name}'")
            gr.globalIndex = gIdx.at
        }
        for (h in fn.src.handlers) {
            val cIdx = clsMap[h.catchClass]
            if (cIdx == null) return LinkError("function '$fName': catch of unknown class '${h.catchClass}'")
        }
    }
}

private fun linkDispatch(
    classes: ArrayList<LinkClass>,
    functions: ArrayList<LinkFunction>,
    clsMap: HashMap<String, LinkIndex>,
    fnNames: HashMap<String, LinkIndex>,
    overloaded: HashSet<String>,
    fnKeys: HashMap<String, LinkIndex>
): LinkError!Unit {
    for (c in classes) {
        for (i in 0 until c.vdecls.size()) {
            val impl = c.vdeclsImpls[i]
            if (!impl.isEmpty() && lookupFn(impl, fnNames, overloaded, fnKeys) < 0) {
                return LinkError("class '${c.name}': virtual method '${c.vdecls[i].name}' references unknown function '$impl'")
            }
        }
        for (ov in c.overrides) {
            if (!ov.impl.isEmpty() && lookupFn(ov.impl, fnNames, overloaded, fnKeys) < 0) {
                return LinkError("class '${c.name}': override of '${ov.cls}::${ov.name}' references unknown function '${ov.impl}'")
            }
        }
        for (ii in c.ifaceImpls) {
            for (e in ii.entries) {
                if (!e.impl.isEmpty() && lookupFn(e.impl, fnNames, overloaded, fnKeys) < 0) {
                    return LinkError("class '${c.name}': interface '${ii.iface}' entry '${e.name}' references unknown function '${e.impl}'")
                }
            }
        }
    }

    for (i in 0 until classes.size()) {
        val c = classes[i]
        c.vtable.clear()
        if (c.isInterface) {
            try addDeclaredSlots(i, c)
        }
    }

    val state = ArrayList<Int>()
    for (i in 0 until classes.size()) state.add(0)

    for (i in 0 until classes.size()) {
        try buildClassVtable(i, classes, clsMap, state)
    }
}

private fun buildClassVtable(
    i: Int,
    classes: ArrayList<LinkClass>,
    clsMap: HashMap<String, LinkIndex>,
    state: ArrayList<Int>
): LinkError!Unit {
    val c = classes[i]
    if (c.isInterface || state[i] == 2) return
    if (state[i] == 1) return
    state[i] = 1
    c.vtable.clear()

    var parent: LinkClass? = null
    if (!c.parent.isEmpty()) {
        if (c.parentIndex !in 0..<classes.size() || classes[c.parentIndex].name != c.parent) {
            return LinkError("class '${c.name}': unknown parent class '${c.parent}'")
        }
        try buildClassVtable(c.parentIndex, classes, clsMap, state)
        if (!classes[c.parentIndex].isInterface) parent = classes[c.parentIndex]
    }

    if (parent != null) {
        if (c.parentArgs.size() != parent.typeParams.size()) {
            return LinkError("class '${c.name}': parent '${parent.name}' takes ${parent.typeParams.size()} type argument(s), got ${c.parentArgs.size()}")
        }
        for (slot in parent.vtable) {
            val scope = vmethodScope(parent.typeParams, slot.typeParams)
            val args = slotArgs(c.parentArgs, slot.typeParams.size())
            val bad = LinkError("class '${c.name}': inherited '${parent.name}.${slot.name}' is not valid for the parent's type arguments")
            val newParams = ArrayList<IrType>()
            for (p in slot.params) {
                val sub = typeSubst(p, args, scope)
                if (sub == null) return bad
                newParams.add(sub)
            }
            val newRet = typeSubst(slot.ret, args, scope)
            if (newRet == null) return bad
            val tps = ArrayList<IrTypeParam>()
            for (tp in slot.typeParams) {
                val b = tp.bound
                if (b == null) tps.add(tp)
                else {
                    val sub = typeSubst(b, args, scope)
                    if (sub == null) return bad
                    tps.add(IrTypeParam(tp.name, sub, false))
                }
            }
            c.vtable.add(LinkVSlot(slot.name, slot.impl, newRet, newParams, slot.meta, slot.declClass, slot.declSig,
                tps, slot.sigScope, slot.fallible))
        }
    }

    val ovSlots = ArrayList<Int>()
    for (ov in c.overrides) {
        val clsIdxObj = clsMap[ov.cls]
        if (clsIdxObj == null) return LinkError("class '${c.name}': override names unknown class '${ov.cls}'")
        val ovClsIdx = clsIdxObj.at
        var ancestor = false
        var p = c.parentIndex
        var steps = 0
        while (p in 0..<classes.size() && !ancestor && steps <= classes.size()) {
            if (p == ovClsIdx) ancestor = true
            p = classes[p].parentIndex
            steps++
        }
        if (!ancestor) {
            return LinkError("class '${c.name}': cannot override '${ov.cls}::${ov.name}${ov.sig}': '${ov.cls}' is not a superclass")
        }
        var foundSlot = -1
        for (k in 0 until c.vtable.size()) {
            val slot = c.vtable[k]
            if (slot.declClass == ovClsIdx && slot.name == ov.name && slot.declSig == ov.sig) {
                foundSlot = k
                break
            }
        }
        if (foundSlot < 0) {
            return LinkError("class '${c.name}': '${ov.cls}' declares no virtual method '${ov.name}${ov.sig}'")
        }
        for (prev in ovSlots) {
            if (prev == foundSlot) {
                return LinkError("class '${c.name}': '${ov.cls}::${ov.name}${ov.sig}' is overridden twice")
            }
        }
        ovSlots.add(foundSlot)
        c.vtable[foundSlot].impl = ov.impl
    }

    try addDeclaredSlots(i, c)

    for (ii in c.ifaceImpls) {
        if (ii.ifaceIndex !in 0..<classes.size() || classes[ii.ifaceIndex].name != ii.iface) {
            return LinkError("class '${c.name}': unknown interface '${ii.iface}'")
        }
        val iface = classes[ii.ifaceIndex]
        if (!iface.isInterface) continue
        val n = iface.vtable.size()
        val seenExplicit = ArrayList<Boolean>()
        for (k in 0 until n) seenExplicit.add(false)
        for (e in ii.entries) {
            var slot = -1
            for (k in 0 until n) {
                if (iface.vtable[k].name == e.name && iface.vtable[k].declSig == e.sig) {
                    slot = k
                    break
                }
            }
            if (slot < 0) {
                return LinkError("class '${c.name}': interface '${ii.iface}' declares no virtual method '${e.name}${e.sig}'")
            }
            if (seenExplicit[slot]) {
                return LinkError("class '${c.name}': '${ii.iface}.${e.name}${e.sig}' is implemented twice")
            }
            seenExplicit[slot] = true
        }
    }

    state[i] = 2
}

// What replaces a method's scope (class parameters, then its own) in a slot: `classArgs`, then `$0`, `$1`, ...
private fun slotArgs(classArgs: ArrayList<IrType>, own: Int): ArrayList<IrType> {
    if (own == 0) return classArgs
    val out = ArrayList<IrType>()
    out.addAll(classArgs)
    for (j in 0 until own) out.add(IrParamType("\$$j", false))
    return out
}

private fun addDeclaredSlots(owner: Int, c: LinkClass): LinkError!Unit {
    val indices = ArrayList<Int>()
    for (i in 0 until c.vdecls.size()) indices.add(i)
    // Stable insertion sort by (name, sig).
    val sigs = ArrayList<String>()
    for (vd in c.vdecls) sigs.add(signatureSuffix(vd.params, vmethodScope(c.typeParams, vd.typeParams)))
    for (i in 1 until indices.size()) {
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
        val scope = vmethodScope(c.typeParams, vd.typeParams)
        var params = vd.params
        var ret = vd.ret
        val own = ArrayList<IrTypeParam>()
        if (!vd.typeParams.isEmpty()) {
            val classArgs = ArrayList<IrType>()
            for (tp in c.typeParams) classArgs.add(IrParamType(tp.name, false))
            val args = slotArgs(classArgs, vd.typeParams.size())
            val bad = LinkError("class '${c.name}': virtual method '${vd.name}' has invalid type parameters")
            params = ArrayList<IrType>()
            for (p in vd.params) {
                val sub = typeSubst(p, args, scope)
                if (sub == null) return bad
                params.add(sub)
            }
            val r = typeSubst(vd.ret, args, scope)
            if (r == null) return bad
            ret = r
            for (j in 0 until vd.typeParams.size()) {
                val b = vd.typeParams[j].bound
                var bound: IrType? = null
                if (b != null) {
                    bound = typeSubst(b, args, scope)
                    if (bound == null) return bad
                }
                own.add(IrTypeParam("\$$j", bound, false))
            }
        }
        for (have in c.vtable) {
            if (have.name == vd.name && imgTypeListEquals(have.params, params)) {
                val kind = if (c.isInterface) "interface" else "class"
                return LinkError("$kind '${c.name}' declares virtual method '${vd.name}$declSig' twice or redeclares an inherited one (use 'override')")
            }
        }
        c.vtable.add(LinkVSlot(vd.name, c.vdeclsImpls[idx], ret, params, vd.meta, owner, declSig, own, scope,
            vd.fallible))
    }
}

private fun checkModules(
    modules: ArrayList<ImgModuleDef>,
    globals: ArrayList<LinkGlobal>,
    structs: ArrayList<LinkStruct>,
    classes: ArrayList<LinkClass>,
    functions: ArrayList<LinkFunction>
): LinkError!Unit {
    val defs = HashMap<String, ImgModuleDef>()
    var implicitMod = ""
    for (d in modules) {
        defs[d.name] = d
        if (d.implicit) implicitMod = d.name
    }
    for (d in modules) {
        for (dep in d.deps) {
            if (dep !in defs) return LinkError("module '${d.name}' depends on missing module '$dep'")
        }
    }

    val emptyMeta = IrMeta.source()
    for (fn in functions) {
        val f = fn.src
        for (ci in fn.calls) {
            if (ci.callee.isEmpty() && ci.method.isEmpty()) continue
            if (ci.method.isEmpty()) {
                val to = functions[ci.calleeIndex].src
                try checkUse(f.name, f.meta, to.name, to.meta, "", defs, implicitMod)
            } else {
                val c = classes[ci.calleeIndex]
                try checkUse(f.name, f.meta, c.name, c.meta, "", defs, implicitMod)
                if (c.meta.kind != GeneratedKind.Tuple) {
                    try checkUse(f.name, f.meta, c.name, c.vtable[ci.slotIndex].meta, ci.method, defs, implicitMod)
                }
            }
        }
        for (mr in fn.members) {
            if (mr.structIndex >= 0) {
                val st = structs[mr.structIndex]
                try checkUse(f.name, f.meta, st.name, st.meta, "", defs, implicitMod)
                if (mr.fieldIndex >= 0) {
                    try checkUse(f.name, f.meta, st.name, st.fields[mr.fieldIndex].meta, mr.field, defs, implicitMod)
                }
            } else {
                val c = classes[mr.classIndex]
                try checkUse(f.name, f.meta, c.name, c.meta, "", defs, implicitMod)
                if (mr.fieldIndex >= 0 && c.meta.kind != GeneratedKind.Tuple) {
                    try checkUse(f.name, f.meta, c.name, c.fields[mr.fieldIndex].meta, mr.field, defs, implicitMod)
                }
            }
        }
        for (gr in fn.globals) {
            val g = globals[gr.globalIndex]
            try checkUse(f.name, f.meta, g.name, g.meta, "", defs, implicitMod)
        }
        for (h in f.handlers) {
            for (c in classes) {
                if (c.name != h.catchClass) continue
                try checkUse(f.name, f.meta, c.name, c.meta, "", defs, implicitMod)
            }
        }
    }

    for (c in classes) {
        if (c.parentIndex >= 0) {
            val p = classes[c.parentIndex]
            try checkUse(c.name, emptyMeta, p.name, p.meta, "", defs, implicitMod)
        }
        for (idx in c.superInterfaceIndices) {
            val si = classes[idx]
            try checkUse(c.name, emptyMeta, si.name, si.meta, "", defs, implicitMod)
        }
        for (ii in c.ifaceImpls) {
            val iface = classes[ii.ifaceIndex]
            try checkUse(c.name, emptyMeta, iface.name, iface.meta, "", defs, implicitMod)
        }
    }
}

private fun moduleOfName(name: String, implicitMod: String): String {
    val sep = findSubstr(name, "::")
    val type = if (sep == null) name else name.substring(0, sep)
    if (type == "Any" || type == "String") return "std"
    if (name.isEmpty() || name.byteAt(0).toInt() != 91) return implicitMod
    val close = name.indexOf(']')
    return if (close < 0) "" else name.substring(1, close)
}

private fun moduleDepends(from: ImgModuleDef, to: String, defs: HashMap<String, ImgModuleDef>): Boolean {
    if (from.implicit || to == "std") return true
    val queue = ArrayList<ImgModuleDef>()
    queue.add(from)
    val seen = HashSet<String>()
    while (!queue.isEmpty()) {
        val last = queue.size() - 1
        val d = queue[last]
        queue.removeAt(last)
        for (dep in d.deps) {
            if (dep == to) return true
            if (seen.add(dep)) {
                val target = defs[dep]
                if (target != null) queue.add(target)
            }
        }
    }
    return false
}

private fun checkUse(
    from: String,
    fromMeta: IrMeta,
    to: String,
    toMeta: IrMeta,
    member: String,
    defs: HashMap<String, ImgModuleDef>,
    implicitMod: String
): LinkError!Unit {
    if (toMeta.kind == GeneratedKind.Tuple || fromMeta.kind == GeneratedKind.Tuple) return
    val a = moduleOfName(from, implicitMod)
    val b = moduleOfName(to, implicitMod)
    if (a == b) return
    val modA = defs[a] ?: return
    if (b !in defs) return
    val shown = if (member.isEmpty()) to else "$to::$member"
    if (toMeta.visibility != Visibility.Public) {
        var msg = "'$from' uses '$shown', which is ${toMeta.visibility.text} to module '$b'"
        if (!toMeta.file.isEmpty()) msg = "$msg (file '${toMeta.file}')"
        return LinkError(msg)
    }
    if (!moduleDepends(modA, b, defs)) {
        return LinkError("'$from' uses '$shown', but module '$a' does not depend on module '$b'")
    }
}

// --- Signature canonicalization and lookup ---

private fun canonicalizeDeclSigs(
    globals: ArrayList<LinkGlobal>,
    structs: ArrayList<LinkStruct>,
    classes: ArrayList<LinkClass>,
    functions: ArrayList<LinkFunction>
) {
    val fnsByName = HashMap<String, ArrayList<ImgFunction>>()
    for (fn in functions) {
        var list = fnsByName[fn.src.name]
        if (list == null) {
            list = ArrayList<ImgFunction>()
            fnsByName[fn.src.name] = list
        }
        list.add(fn.src)
    }
    val clsByName = HashMap<String, LinkClass>()
    for (c in classes) {
        if (c.name !in clsByName) clsByName[c.name] = c
    }

    for (g in globals) g.init = fixFnRef(g.init, fnsByName)
    for (st in structs) {
        st.equalsFn = fixFnRef(st.equalsFn, fnsByName)
        st.hashFn = fixFnRef(st.hashFn, fnsByName)
    }
    for (c in classes) {
        c.immortalInit = fixFnRef(c.immortalInit, fnsByName)
        for (i in 0 until c.vdeclsImpls.size()) {
            c.vdeclsImpls[i] = fixFnRef(c.vdeclsImpls[i], fnsByName)
        }
        for (ov in c.overrides) {
            ov.sig = fixDeclSig(ov.cls, ov.name, ov.sig, clsByName)
            ov.impl = fixFnRef(ov.impl, fnsByName)
        }
        for (ii in c.ifaceImpls) {
            for (e in ii.entries) {
                e.sig = fixDeclSig(ii.iface, e.name, e.sig, clsByName)
                e.impl = fixFnRef(e.impl, fnsByName)
            }
        }
    }
    for (fn in functions) {
        for (ci in fn.calls) {
            if (ci.method.isEmpty() && !ci.callee.isEmpty()) {
                ci.sig = fixFnSig(ci.callee, ci.sig, fnsByName)
            }
        }
    }
}

private fun canonicalizeCallSigs(
    classes: ArrayList<LinkClass>,
    functions: ArrayList<LinkFunction>,
    clsMap: HashMap<String, LinkIndex>
) {
    for (fn in functions) {
        for (ci in fn.calls) {
            if (ci.method.isEmpty() || !hasNamedSigParams(ci.sig)) continue
            val cIdx = clsMap[ci.callee] ?: continue
            val c = classes[cIdx.at]
            var i = c.vtable.size() - 1
            while (i >= 0) {
                val slot = c.vtable[i]
                if (slot.name == ci.method && slot.declClass in 0..<classes.size()) {
                    val r = resolveParamNames(ci.sig, slot.sigScope)
                    if (r != null && r == slot.declSig) {
                        ci.sig = r
                        break
                    }
                }
                i--
            }
        }
    }
}

private fun fixFnSig(name: String, sig: String, fnsByName: HashMap<String, ArrayList<ImgFunction>>): String {
    if (!hasNamedSigParams(sig)) return sig
    val list = fnsByName[name] ?: return sig
    for (f in list) {
        val r = resolveParamNames(sig, f.typeParams)
        if (r != null && r == imgFunctionSig(f)) return r
    }
    return sig
}

private fun fixFnRef(ref: String, fnsByName: HashMap<String, ArrayList<ImgFunction>>): String {
    if (ref.isEmpty()) return ref
    val split = splitFnRefPos(ref)
    if (split < 0) return ref
    val n = ref.substring(0, split)
    val s = ref.substring(split)
    if (!hasNamedSigParams(s)) return ref
    val sg = fixFnSig(n, s, fnsByName)
    return if (sg != s) n + sg else ref
}

private fun fixDeclSig(
    cls: String,
    method: String,
    sig: String,
    clsByName: HashMap<String, LinkClass>
): String {
    if (!hasNamedSigParams(sig)) return sig
    val c = clsByName[cls] ?: return sig
    for (vd in c.vdecls) {
        if (vd.name != method) continue
        val scope = vmethodScope(c.typeParams, vd.typeParams)
        val r = resolveParamNames(sig, scope)
        if (r != null && r == signatureSuffix(vd.params, scope)) return r
    }
    return sig
}

private fun isSigNameStart(c: Int): Boolean =
    (c in 97..122) || (c in 65..90) || c == 95

private fun isSigNameChar(c: Int): Boolean =
    isSigNameStart(c) || (c in 48..57)

private fun hasNamedSigParams(sig: String): Boolean {
    var i = 0
    while (i + 1 < sig.length) {
        if (sig.byteAt(i).toInt() == 35 && isSigNameStart(sig.byteAt(i + 1).toInt())) return true
        i++
    }
    return false
}

private fun resolveParamNames(sig: String, scope: ArrayList<IrTypeParam>): String? {
    val sb = StringBuilder()
    var i = 0
    while (i < sig.length) {
        val c = sig.byteAt(i).toInt()
        if (c != 35 || i + 1 >= sig.length || !isSigNameStart(sig.byteAt(i + 1).toInt())) {
            sb.append(sig.substring(i, i + 1))
            i++
            continue
        }
        var end = i + 1
        while (end < sig.length && isSigNameChar(sig.byteAt(end).toInt())) end++
        val name = sig.substring(i + 1, end)
        val k = paramNameIndex(name, scope)
        if (k == null) return null
        sb.append('#')
        sb.append(stringOf(k))
        i = end
    }
    return sb.toString()
}

private fun splitFnRefPos(ref: String): Int {
    var start = 0
    if (!ref.isEmpty() && ref.byteAt(0).toInt() == 91) {
        val close = ref.indexOf(']')
        start = if (close < 0) 0 else close + 1
    }
    var i = start
    while (i < ref.length) {
        if (ref.byteAt(i).toInt() == 91) return i
        i++
    }
    return -1
}

private fun lookupFn(
    ref: String,
    fnNames: HashMap<String, LinkIndex>,
    overloaded: HashSet<String>,
    fnKeys: HashMap<String, LinkIndex>
): Int {
    val split = splitFnRefPos(ref)
    if (split < 0) {
        if (ref in overloaded) return -1
        val idx = fnNames[ref]
        return if (idx == null) -1 else idx.at
    }
    val idx = fnKeys[ref]
    return if (idx == null) -1 else idx.at
}

// The index of the function `ref` names, or null when none or several match.
private fun resolveFnRef(ref: String, functions: ArrayList<LinkFunction>): Int? {
    val split = splitFnRefPos(ref)
    val name = if (split < 0) ref else ref.substring(0, split)
    val sig = if (split < 0) "" else ref.substring(split)
    var found: Int? = null
    for (i in 0 until functions.size()) {
        val f = functions[i].src
        if (f.name != name) continue
        if (!sig.isEmpty()) {
            if (imgFunctionSig(f) == sig) return i
            continue
        }
        if (found != null) return null
        found = i
    }
    return found
}

private fun vmethodIndex(c: LinkClass, name: String, sig: String): Int {
    var found = -1
    var i = c.vtable.size() - 1
    while (i >= 0) {
        val slot = c.vtable[i]
        if (slot.name == name) {
            if (!sig.isEmpty()) {
                if (slot.declSig == sig) return i
            } else {
                if (found >= 0) return -1
                found = i
            }
        }
        i--
    }
    return found
}

private fun classFieldIndex(c: LinkClass, field: String): Int {
    for (i in 0 until c.fields.size()) if (c.fields[i].name == field) return i
    return -1
}

private fun structFieldIndex(st: LinkStruct, field: String): Int {
    for (i in 0 until st.fields.size()) if (st.fields[i].name == field) return i
    return -1
}

private fun imgFunctionSig(f: ImgFunction): String {
    val params = ArrayList<IrType>()
    for (i in 0 until f.numParams) params.add(f.regs[i].type)
    return signatureSuffix(params, f.typeParams)
}

private fun signatureSuffix(params: ArrayList<IrType>, tps: ArrayList<IrTypeParam>): String {
    val sb = StringBuilder()
    sb.append('[')
    for (i in 0 until params.size()) {
        if (i > 0) sb.append(", ")
        sb.append(canonicalParamSpell(params[i], tps).render())
    }
    sb.append(']')
    return sb.toString()
}

private fun canonicalParamSpell(t: IrType, tps: ArrayList<IrTypeParam>): IrType = when (t) {
    is IrParamType -> {
        if (isDigits(t.name)) t
        else {
            val at = paramNameIndex(t.name, tps)
            if (at == null) t else IrParamType(stringOf(at), t.nullable)
        }
    }
    is IrRefType -> {
        val inner = t.inner
        if (inner == null) t else IrRefType(canonicalParamSpell(inner, tps), t.nullable)
    }
    is IrArrayType -> IrArrayType(t.name, canonicalParamSpell(t.elem, tps), t.nullable)
    is IrFuncType -> {
        val ps = ArrayList<IrType>()
        // The image reader keeps `ref<>` around a function type's elements;
        // call sites spell them without it.
        for (p in t.params) ps.add(imgUnwrapRef(canonicalParamSpell(p, tps)))
        IrFuncType(ps, imgUnwrapRef(canonicalParamSpell(t.ret, tps)), t.nullable, t.fallible)
    }
    is IrNamed -> {
        val parts = IrQualName.parse(t.text)
        if (parts.args.isEmpty()) t
        else {
            val args = ArrayList<IrType>()
            for (a in parts.args) args.add(canonicalParamSpell(a, tps))
            IrNamed(IrQualName(parts.base, args).render(), t.nullable)
        }
    }
    is IrByrefType -> IrByrefType(canonicalParamSpell(t.elem, tps))
    is IrStructType -> {
        val parts = IrQualName.parse(t.name)
        if (parts.args.isEmpty()) t
        else {
            val args = ArrayList<IrType>()
            for (a in parts.args) args.add(canonicalParamSpell(a, tps))
            IrStructType(IrQualName(parts.base, args).render(), t.nullable)
        }
    }
}

private fun typeSubst(t: IrType, args: ArrayList<IrType>, tps: ArrayList<IrTypeParam>): IrType? = when (t) {
    is IrParamType -> {
        val idx = if (isDigits(t.name)) try? parseInt(t.name) else paramNameIndex(t.name, tps)
        if (idx == null || idx !in 0..<args.size()) null
        else {
            val a = args[idx]
            if (!t.nullable) a
            else if (!isNullableSubstTarget(a)) null
            else imgSetNullable(a, true)
        }
    }
    is IrRefType -> {
        val inner = t.inner
        if (inner == null) t
        else {
            val s = typeSubst(inner, args, tps)
            if (s == null) null else IrRefType(s, t.nullable)
        }
    }
    is IrArrayType -> {
        val e = typeSubst(t.elem, args, tps)
        if (e == null) null else IrArrayType(t.name, e, t.nullable)
    }
    is IrFuncType -> {
        val ps = ArrayList<IrType>()
        for (p in t.params) {
            val s = typeSubst(p, args, tps)
            if (s == null) return null
            ps.add(s)
        }
        val r = typeSubst(t.ret, args, tps)
        if (r == null) null else IrFuncType(ps, r, t.nullable, t.fallible)
    }
    is IrNamed -> {
        val parts = IrQualName.parse(t.text)
        if (parts.args.isEmpty()) t
        else {
            val outArgs = ArrayList<IrType>()
            for (a in parts.args) {
                val s = typeSubst(a, args, tps)
                if (s == null) return null
                outArgs.add(s)
            }
            IrNamed(IrQualName(parts.base, outArgs).render(), t.nullable)
        }
    }
    is IrByrefType -> {
        val e = typeSubst(t.elem, args, tps)
        if (e == null) null else IrByrefType(e)
    }
    is IrStructType -> {
        val parts = IrQualName.parse(t.name)
        if (parts.args.isEmpty()) t
        else {
            val outArgs = ArrayList<IrType>()
            for (a in parts.args) {
                val s = typeSubst(a, args, tps)
                if (s == null) return null
                outArgs.add(s)
            }
            IrStructType(IrQualName(parts.base, outArgs).render(), t.nullable)
        }
    }
}

private fun isNullableSubstTarget(t: IrType): Boolean = when (t) {
    is IrRefType -> true
    is IrArrayType -> true
    is IrFuncType -> true
    is IrParamType -> true
    is IrNamed -> t.text != "void" && !isPrimitiveTypeName(t.text)
    else -> false
}

private fun isPrimitiveTypeName(text: String): Boolean = when (text) {
    "i8", "u8", "i16", "u16", "i32", "u32", "i64", "u64", "f64", "bool", "char" -> true
    else -> false
}

// The index of the first `sub` in `s`, or null.
private fun findSubstr(s: String, sub: String): Int? {
    if (sub.isEmpty()) return 0
    if (sub.length > s.length) return null
    var i = 0
    val limit = s.length - sub.length
    while (i <= limit) {
        if (s.substring(i, i + sub.length) == sub) return i
        i++
    }
    return null
}

// --- Structural equality for shared tuple shapes and extern natives ---

internal fun sameExternSig(a: ImgFunction, b: ImgFunction): Boolean {
    if (!imgTypeEquals(a.ret, b.ret)) return false
    if (a.numParams != b.numParams) return false
    for (i in 0 until a.numParams) {
        if (!imgTypeEquals(a.regs[i].type, b.regs[i].type)) return false
    }
    return true
}

private fun imgTypeEquals(a: IrType, b: IrType): Boolean {
    if (a is IrNamed && b is IrNamed) return a.text == b.text && a.nullable == b.nullable
    if (a is IrRefType && b is IrRefType) {
        if (a.nullable != b.nullable) return false
        val ai = a.inner
        val bi = b.inner
        if (ai == null && bi == null) return true
        if (ai == null || bi == null) return false
        return imgTypeEquals(ai, bi)
    }
    if (a is IrArrayType && b is IrArrayType) {
        return a.name == b.name && a.nullable == b.nullable && imgTypeEquals(a.elem, b.elem)
    }
    if (a is IrFuncType && b is IrFuncType) {
        return a.nullable == b.nullable && a.fallible == b.fallible && imgTypeEquals(a.ret, b.ret) &&
            imgTypeListEquals(a.params, b.params)
    }
    if (a is IrParamType && b is IrParamType) return a.name == b.name && a.nullable == b.nullable
    if (a is IrByrefType && b is IrByrefType) return imgTypeEquals(a.elem, b.elem)
    if (a is IrStructType && b is IrStructType) return a.name == b.name && a.nullable == b.nullable
    return false
}

private fun imgTypeListEquals(a: ArrayList<IrType>, b: ArrayList<IrType>): Boolean {
    if (a.size() != b.size()) return false
    for (i in 0 until a.size()) if (!imgTypeEquals(a[i], b[i])) return false
    return true
}

private fun imgMetaEquals(a: IrMeta, b: IrMeta): Boolean =
    a.visibility == b.visibility && a.kind == b.kind && a.owner == b.owner && a.file == b.file

private fun imgTypeParamsEquals(a: ArrayList<IrTypeParam>, b: ArrayList<IrTypeParam>): Boolean {
    if (a.size() != b.size()) return false
    for (i in 0 until a.size()) {
        val x = a[i]
        val y = b[i]
        if (x.name != y.name || x.isThis != y.isThis) return false
        val xb = x.bound
        val yb = y.bound
        if (xb == null && yb == null) continue
        if (xb == null || yb == null) return false
        if (!imgTypeEquals(xb, yb)) return false
    }
    return true
}

private fun imgStringListEquals(a: ArrayList<String>, b: ArrayList<String>): Boolean {
    if (a.size() != b.size()) return false
    for (i in 0 until a.size()) if (a[i] != b[i]) return false
    return true
}

private fun imgIntListEquals(a: ArrayList<Int>, b: ArrayList<Int>): Boolean {
    if (a.size() != b.size()) return false
    for (i in 0 until a.size()) if (a[i] != b[i]) return false
    return true
}

private fun imgClassEquals(a: ImgClass, b: ImgClass): Boolean {
    if (a.name != b.name || a.isInterface != b.isInterface || a.isAbstract != b.isAbstract || a.parent != b.parent) {
        return false
    }
    if (!imgStringListEquals(a.superInterfaces, b.superInterfaces)) return false
    val ab = a.boxOf
    val bb = b.boxOf
    if ((ab == null) != (bb == null) || a.boxField != b.boxField) return false
    if (a.immortalCount != b.immortalCount || a.immortalInit != b.immortalInit) return false
    if (ab != null && bb != null && !imgTypeEquals(ab, bb)) return false
    if (a.fields.size() != b.fields.size()) return false
    for (i in 0 until a.fields.size()) {
        val x = a.fields[i]
        val y = b.fields[i]
        if (x.name != y.name || x.readonly != y.readonly || x.inlineArray != y.inlineArray || !imgTypeEquals(x.type, y.type) || !imgMetaEquals(x.meta, y.meta)) {
            return false
        }
    }
    if (a.vdecls.size() != b.vdecls.size()) return false
    for (i in 0 until a.vdecls.size()) {
        val x = a.vdecls[i]
        val y = b.vdecls[i]
        if (x.name != y.name || x.impl != y.impl || x.fallible != y.fallible || !imgTypeEquals(x.ret, y.ret) ||
            !imgTypeListEquals(x.params, y.params) || !imgTypeParamsEquals(x.typeParams, y.typeParams) ||
            !imgMetaEquals(x.meta, y.meta)) {
            return false
        }
    }
    if (a.overrides.size() != b.overrides.size()) return false
    for (i in 0 until a.overrides.size()) {
        val x = a.overrides[i]
        val y = b.overrides[i]
        if (x.cls != y.cls || x.name != y.name || x.sig != y.sig || x.impl != y.impl) return false
    }
    if (a.ifaceImpls.size() != b.ifaceImpls.size()) return false
    for (i in 0 until a.ifaceImpls.size()) {
        val x = a.ifaceImpls[i]
        val y = b.ifaceImpls[i]
        if (x.iface != y.iface || !imgTypeListEquals(x.ifaceArgs, y.ifaceArgs) || x.entries.size() != y.entries.size()) {
            return false
        }
        for (j in 0 until x.entries.size()) {
            val xe = x.entries[j]
            val ye = y.entries[j]
            if (xe.name != ye.name || xe.sig != ye.sig || xe.impl != ye.impl) return false
        }
    }
    if (!imgTypeParamsEquals(a.typeParams, b.typeParams)) return false
    if (!imgTypeListEquals(a.parentArgs, b.parentArgs)) return false
    if (a.superInterfaceArgs.size() != b.superInterfaceArgs.size()) return false
    for (i in 0 until a.superInterfaceArgs.size()) {
        if (!imgTypeListEquals(a.superInterfaceArgs[i], b.superInterfaceArgs[i])) return false
    }
    return imgMetaEquals(a.meta, b.meta)
}

private fun imgFunctionEquals(a: ImgFunction, b: ImgFunction): Boolean {
    if (a.name != b.name || a.numParams != b.numParams || a.bindingKind != b.bindingKind ||
        a.numThisTparams != b.numThisTparams || a.bindingName != b.bindingName || a.fallible != b.fallible) {
        return false
    }
    if (!imgTypeEquals(a.ret, b.ret)) return false
    if (!imgTypeParamsEquals(a.typeParams, b.typeParams)) return false
    if (!imgTypeListEquals(a.captures, b.captures)) return false
    if (a.regs.size() != b.regs.size()) return false
    for (i in 0 until a.regs.size()) {
        if (a.regs[i].name != b.regs[i].name || !imgTypeEquals(a.regs[i].type, b.regs[i].type)) return false
    }
    if (!imgStringListEquals(a.strings, b.strings)) return false
    if (!imgMetaEquals(a.meta, b.meta)) return false
    if (a.calls.size() != b.calls.size()) return false
    for (i in 0 until a.calls.size()) {
        val x = a.calls[i]
        val y = b.calls[i]
        if (x.callee != y.callee || x.method != y.method || x.sig != y.sig ||
            x.errReg != y.errReg || x.okBlock != y.okBlock || x.errBlock != y.errBlock ||
            !imgIntListEquals(x.args, y.args) || !imgTypeListEquals(x.typeArgs, y.typeArgs)) {
            return false
        }
    }
    if (a.members.size() != b.members.size()) return false
    for (i in 0 until a.members.size()) {
        val x = a.members[i]
        val y = b.members[i]
        if (x.cls != y.cls || x.field != y.field || !imgTypeListEquals(x.typeArgs, y.typeArgs)) return false
    }
    if (!imgStringListEquals(a.globals, b.globals)) return false
    if (!imgTypeListEquals(a.typeOps, b.typeOps)) return false
    if (a.consts.size() != b.consts.size()) return false
    for (i in 0 until a.consts.size()) if (a.consts[i] != b.consts[i]) return false
    if (a.switches.size() != b.switches.size()) return false
    for (i in 0 until a.switches.size()) {
        val x = a.switches[i]
        val y = b.switches[i]
        if (x.defaultBlock != y.defaultBlock || x.cases.size() != y.cases.size()) return false
        for (j in 0 until x.cases.size()) {
            if (x.cases[j].value != y.cases[j].value || x.cases[j].target != y.cases[j].target) return false
        }
    }
    if (a.handlers.size() != b.handlers.size()) return false
    for (i in 0 until a.handlers.size()) {
        val x = a.handlers[i]
        val y = b.handlers[i]
        if (x.startBlock != y.startBlock || x.endBlock != y.endBlock || x.catchClass != y.catchClass ||
            x.handlerBlock != y.handlerBlock || x.exReg != y.exReg) {
            return false
        }
    }
    if (a.blocks.size() != b.blocks.size()) return false
    for (i in 0 until a.blocks.size()) {
        val x = a.blocks[i]
        val y = b.blocks[i]
        if (x.label != y.label || x.instrs.size() != y.instrs.size()) return false
        for (j in 0 until x.instrs.size()) {
            val xi = x.instrs[j]
            val yi = y.instrs[j]
            if (xi.op != yi.op || xi.mod != yi.mod || xi.dst != yi.dst || xi.a != yi.a ||
                xi.b != yi.b || xi.c != yi.c || xi.imm != yi.imm || xi.immB != yi.immB) {
                return false
            }
        }
    }
    return true
}
