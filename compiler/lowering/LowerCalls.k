// Direct, virtual and interface calls.

// Calls of declared functions and methods, including dispatch.
internal class CallLowering(private val lowerer: FnLowerer, private val out: FnEmitter) {
    private val prog: Program = lowerer.prog
    private val fnSym: FunSym? = lowerer.fnSym

    // Re-types nullable arguments that go to non-null parameters (Sema proved
    // them non-null). A receiver before the declared parameters is the
    // non-null `this` of a direct method call.
    private fun coerceArgs(fn: FunSym, regs: ArrayList<String>, receiverMayBeNull: Boolean) {
        val off = regs.size() - fn.params.size()
        for (i in 0 until regs.size()) {
            if (!out.isNullableReg(regs[i])) continue
            if (i < off) {
                if (!receiverMayBeNull) regs[i] = out.asNonNull(regs[i])
            } else if (!fn.params[i - off].type.nullable) {
                regs[i] = out.asNonNull(regs[i])
            }
        }
    }

    internal fun emitCall(fn: FunSym, dst: String, regs: ArrayList<String>) {
        val rIr = irTypeOf(fn.ret!!)
        val d = if (rIr != "void") dst else ""
        coerceArgs(fn, regs, false)
        lowerer.errors.emitDispatch(d, "call", irCallTarget(fn), regs, fn.isFallible(), canReturnError(prog.types, fn))
        if (fn.ret!!.isNothing()) {
            out.emitNoReturn()
        }
    }

    // The interface listing `fn`'s slot; others may use the same slot name for
    // other parameter types.
    private fun findIfaceSlotOwner(iface: ClassSym, fn: FunSym): ClassSym {
        val own = iface.vtableByName[fn.slotName]
        if (own != null && sameParams(own.decl, fn)) return iface
        for (si in iface.allInterfaces) {
            val s = si.vtableByName[fn.slotName]
            if (s != null && sameParams(s.decl, fn)) return si
        }
        return iface
    }

    // Where the generic slots of `c` are listed: an instance may have none of its own.
    private fun slotTable(c: ClassSym): ClassSym {
        val def = c.genericDef
        return if (def != null) def else c
    }

    // The interface that declares the slot of a generic method: an override in a sub-interface has none of its own.
    private fun findGenericSlotOwner(iface: ClassSym, slotName: String): ClassSym {
        if (slotTable(iface).vtableByName.containsKey(slotName)) return iface
        for (si in iface.allInterfaces) if (slotTable(si).vtableByName.containsKey(slotName)) return si
        return iface
    }

    internal fun emitMethodCall(
        dispatchCls: ClassSym?, fn: FunSym, isSuper: Boolean,
        dst: String, regs: ArrayList<String>
    ) {
        if (isSuper || dispatchCls == null) {
            emitCall(fn, dst, regs)
            return
        }
        val rIr = irTypeOf(fn.ret!!)
        val d = if (rIr != "void") dst else ""
        // A `final` method of a trait cannot be overridden: it has no slot, and runs with the receiver as `this`.
        if (fn.isFinal && fn.owner!!.isInterface) {
            emitCall(fn, dst, regs)
            return
        }
        // An interface has Any's methods without listing them (when Any is a class).
        val any = prog.anyClass
        if (dispatchCls.isInterface && any != null && !any.isInterface && fn.owner === any) {
            emitMethodCall(any, fn, isSuper, dst, regs)
            return
        }
        // A class has no slot for a method it only gets from an interface; a subclass may still override it.
        val owner = fn.owner!!
        val generic = !fn.definition().ownTypeParams.isEmpty()
        if (generic && !fn.isGenericVirtual()) {
            emitCall(fn, dst, regs)
            return
        }
        val slotName = if (generic) fn.definition().slotName else fn.slotName
        if (dispatchCls.isInterface || owner.isInterface) {
            val from = if (dispatchCls.isInterface) dispatchCls else owner
            val slotOwner = if (generic) findGenericSlotOwner(from, slotName) else findIfaceSlotOwner(from, fn)
            coerceArgs(fn, regs, true)
            val target = irVirtualTarget(classIrRef(slotOwner), fn, fn)
            lowerer.errors.emitDispatch(d, "call.iface", target, regs, fn.isFallible(), canReturnError(prog.types, fn))
            if (fn.ret!!.isNothing()) out.emitNoReturn()
            return
        }
        val slot = (if (generic) slotTable(dispatchCls) else dispatchCls).vtableByName[slotName]
        if (slot != null) {
            if (dispatchCls.isInheritable()) {
                coerceArgs(fn, regs, true)
                val at = classIrRef(declaringAncestor(dispatchCls, slot.decl))
                val target = irVirtualTarget(at, slot.decl, fn)
                lowerer.errors.emitDispatch(d, "call.virt", target, regs, fn.isFallible(),
                    canReturnError(prog.types, fn))
                if (fn.ret!!.isNothing()) out.emitNoReturn()
                return
            }
            // (`fn` is the most derived declaration seen from a final class, and has the call's type arguments.)
            emitCall(if (generic) fn else slot.impl, dst, regs)
            return
        }
        emitCall(fn, dst, regs)
    }

    internal fun genCall(c: CallExpr, dst: String) {
        if (lowerer.anyNothing(c.args)) {
            lowerer.genUntilNothing(c.args)
            return
        }
        if (c.closureVar != null || c.closureProp != null || c.closureGlobal != null) {
            lowerer.closures.genNamedClosureCall(c, dst)
            return
        }
        if (c.builtin != Builtin.None) {
            lowerer.builtins.genBuiltinCall(c, dst)
            return
        }
        val fn = c.fn!!
        if (c.implicitThis) {
            val regs = ArrayList<String>()
            regs.add(lowerer.thisReg())
            val aRegs = lowerer.lowerArgs(c.args, fn)
            regs.addAll(aRegs)
            emitMethodCall(fnSym!!.owner, fn, false, dst, regs)
        } else {
            val regs = lowerer.lowerArgs(c.args, fn)
            emitCall(fn, dst, regs)
        }
    }
}
