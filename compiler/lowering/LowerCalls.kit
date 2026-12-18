// Direct and trait calls.

// Calls of declared functions and methods, including dispatch.

import kit.collection.*
import kit.core.*

internal class CallLowering(private val lowerer: FnLowerer, private val out: FnEmitter) {
    private val prog: Program = lowerer.prog
    private val fnSym: FunSym? = lowerer.fnSym

    // Re-types nullable arguments that go to non-null parameters (Sema proved
    // them non-null). A receiver before the declared parameters is the
    // non-null `this` of a direct method call.
    private fun coerceArgs(fn: FunSym, regs: ArrayList<String>, receiverMayBeNull: Boolean) {
        val off = regs.size() - fn.params.size()
        for (i in 0..<regs.size()) {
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
        val d = if (!rIr.isVoid()) dst else ""
        coerceArgs(fn, regs, false)
        lowerer.errors.emitDispatch(d, irOp(Opcode.Call), irCallTarget(fn), regs, fn.isFallible(), canReturnError(prog.types, fn))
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
        if (slotName in slotTable(iface).vtableByName) return iface
        for (si in iface.allInterfaces) if (slotName in slotTable(si).vtableByName) return si
        return iface
    }

    internal fun emitMethodCall(dispatchCls: ClassSym?, fn: FunSym, dst: String, regs: ArrayList<String>) {
        if (dispatchCls == null) {
            emitCall(fn, dst, regs)
            return
        }
        val rIr = irTypeOf(fn.ret!!)
        val d = if (!rIr.isVoid()) dst else ""
        // A `final` method of a trait cannot be overridden: it has no slot, and runs with the receiver as `this`.
        if (fn.isFinal && fn.owner!!.isInterface) {
            emitCall(fn, dst, regs)
            return
        }
        val owner = fn.owner!!
        val generic = !fn.definition().ownTypeParams.isEmpty()
        if (generic && !fn.isGenericVirtual()) {
            emitCall(fn, dst, regs)
            return
        }
        if (dispatchCls.isInterface || owner.isInterface) {
            val slotName = if (generic) fn.definition().slotName else fn.slotName
            val from = if (dispatchCls.isInterface) dispatchCls else owner
            val slotOwner = if (generic) findGenericSlotOwner(from, slotName) else findIfaceSlotOwner(from, fn)
            coerceArgs(fn, regs, true)
            val target = irVirtualTarget(classIrRef(slotOwner), fn, fn)
            lowerer.errors.emitDispatch(d, irOp(Opcode.CallIface), target, regs, fn.isFallible(), canReturnError(prog.types, fn))
            if (fn.ret!!.isNothing()) out.emitNoReturn()
            return
        }
        // A method of a concrete class: every class is final, so the call is direct.
        emitCall(fn, dst, regs)
    }

    // `Foo.of(args)`: a `constructor fun` is a plain function; the type in front of the dot is not a value.
    internal fun genStaticCall(m: MemberCallExpr, dst: String) {
        if (lowerer.anyNothing(m.args)) {
            lowerer.genUntilNothing(m.args)
            return
        }
        val fn = m.fn!!
        if (m.name == "create" && m.args.size() == 2 && prog.isStdlib(fn.fileId) && fn.owner!!.name.endsWith("String")) {
            // `String.create(len) { i -> ... }`: the lambda runs in place when it can.
            // TODO: improve. This special-cases one std function by name (`create` / owner ending in "String").
            // Make it a general rule: a `constructor fun` (or an `inline fun`) with a function-typed parameter,
            // called with a literal lambda, is expanded in place, so `Array.create`, `List.create` etc. need no
            // compiler change and the name test goes away.
            val lam = lowerer.objects.inlinableLambda(m.args[1])
            if (lam != null) {
                lowerer.objects.genInlineCreate(m, lam, dst)
                return
            }
        }
        val regs = lowerer.lowerArgs(m.args, fn)
        emitCall(fn, dst, regs)
    }

    internal fun genCall(c: CallExpr, dst: String) {
        val t = c.target!!
        if (t is CallOperator) {
            lowerer.gen(t.opCall, dst)
            return
        }
        if (lowerer.anyNothing(c.args)) {
            lowerer.genUntilNothing(c.args)
            return
        }
        when (t) {
            is CallOperator -> {}  // lowered above
            is CallLocalClosure -> lowerer.closures.genLocalClosureCall(c, t, dst)
            is CallPropClosure -> lowerer.closures.genPropClosureCall(c, t, dst)
            is CallGlobalClosure -> lowerer.closures.genGlobalClosureCall(c, t, dst)
            is CallBuiltin -> lowerer.builtins.genBuiltinCall(c, t, dst)
            is CallDirect -> genDirectCall(c, t, dst)
        }
    }

    private fun genDirectCall(c: CallExpr, t: CallDirect, dst: String) {
        val fn = t.fn
        if (t.implicitThis) {
            val regs = ArrayList<String>()
            regs.add(lowerer.thisReg())
            val aRegs = lowerer.lowerArgs(c.args, fn)
            regs.addAll(aRegs)
            emitMethodCall(fnSym!!.owner, fn, dst, regs)
        } else {
            val regs = lowerer.lowerArgs(c.args, fn)
            emitCall(fn, dst, regs)
        }
    }
}
