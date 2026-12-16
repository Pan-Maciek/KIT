// Error values in the IR (docs/design/errors.md §4.1): fallible calls and the
// `try` forms that consume them, returns on the error channel, and type tests
// against errors.

import kit.collection.*

import kit.core.*

val kUnhandledErrorTrap = "unhandled error"
val kNoErrorTrap = "unreachable: empty error set"

// Where the errors of the call a `try` consumes go. Its register and block are
// made by that call, so both stay absent if it cannot fail after all.
internal class ErrorSink {
    var errReg: String = ""
    var target: IrBlock? = null
}

internal class ErrorLowering(private val lowerer: FnLowerer, private val out: FnEmitter) {
    private val prog: Program = lowerer.prog
    // The sink of the innermost `try` being lowered.
    private var sink: ErrorSink? = null

    // A call: a `.try` terminator if the callee is `fallible` (returns on the
    // error channel). Such a callee that cannot `fail` here (its errors are
    // those of error parameters that are `{}`) needs no `try`, so its error
    // edge is a trap.
    internal fun emitDispatch(
        dst: String, op: String, target: IrCallTarget, args: ArrayList<String>, fallible: Boolean, fails: Boolean
    ) {
        val d = if (dst.isEmpty()) null else dst
        if (!fallible) {
            out.emit(IrCall(d, op, target, irRegArgs(args)).withSite(out.site()))
            return
        }
        if (!fails) {
            val never = out.newBlock("never")
            val ok = out.newBlock("ok")
            val err = out.addLocalReg("err", irTypeOf(prog.errorClass!!.type), false)
            out.emitTry(irTryCall(d, "$op.try", target, irRegArgs(args), ok.label, err, never.label)
                .withSite(out.site()), ok)
            out.at(never)
            out.emitTrap(kNoErrorTrap)
            out.at(ok)
            return
        }
        val s = sink!!  // Sema: every call that can fail is under a `try`
        var failed = s.target
        if (failed == null) {
            failed = out.newBlock("failed")
            s.target = failed
            s.errReg = out.addLocalReg("err", irTypeOf(prog.errorClass!!.type), false)
        }
        val ok = out.newBlock("ok")
        out.emitTry(irTryCall(d, "$op.try", target, irRegArgs(args), ok.label, s.errReg, failed.label)
            .withSite(out.site()), ok)
    }

    internal fun genTry(e: TryExpr, dst: String) {
        val saved = sink
        val mine = ErrorSink()
        sink = mine
        if (e.kind == TryKind.OrNull && !dst.isEmpty()) {
            val v = lowerer.lower(e.operand)
            out.eMov(dst, v)
        } else {
            lowerer.gen(e.operand, dst)
        }
        sink = saved
        val failed = mine.target
        if (failed == null) return
        val join = out.newBlock("tried")
        out.emitJmp(join)
        out.at(failed)
        when (e.kind) {
            TryKind.Propagate -> {
                // Only a callee whose set is empty can be in a body that cannot fail.
                if (out.isFallible()) out.emitTerm(IrRetErr(mine.errReg))
                else out.emitTrap(kUnhandledErrorTrap)
            }
            TryKind.OrTrap -> throwUnhandled(mine.errReg)
            TryKind.OrNull -> {
                if (!dst.isEmpty()) out.emit(IrNullary(dst, if (out.isOptionalReg(dst)) "opt.none" else "const.null"))
                out.emitJmp(join)
            }
            TryKind.Catch -> {
                val ex = e.exSym!!
                if (irTypeOf(ex.type) == out.regType(mine.errReg)) {
                    lowerer.bindVar(ex, mine.errReg)
                } else {
                    out.emitNarrowCast(lowerer.varReg(ex), mine.errReg, irTypeValueOf(ex.type))
                }
                lowerer.flow.genWhen(e.handler!!, dst)
                out.emitJmp(join)
            }
        }
        out.at(join)
    }

    // `try!` got an error: an UnhandledErrorException holding it is thrown.
    private fun throwUnhandled(errReg: String) {
        val cls = prog.unhandledErrorClass
        if (cls == null) {
            out.emitTrap(kUnhandledErrorTrap)
            return
        }
        val obj = out.temp(cls.type)
        val args = ArrayList<String>()
        args.add(errReg)
        lowerer.calls.emitCall(cls.ctor!!, obj, args)
        out.emitTerm(IrThrow(obj))
    }

    // `v` leaves the function as its error.
    internal fun emitErrorReturn(v: Expr) {
        val r = lowerer.lower(v)
        out.emitTerm(IrRetErr(out.asNonNull(r)))
    }

    // Whether a test against `t` has to go member by member: a set of errors, or
    // one `error object`, which is compared with its singleton.
    internal fun testsMembers(t: SemType): Boolean =
        t is ClassType && (t.errors != null || t.cls.errorGlobal != null)

    // `dst` = whether `v` is one of the errors of `t`, or null if `t` is nullable.
    internal fun emitIsError(dst: String, v: String, t: SemType) {
        var empty = true
        if (t.nullable) {
            out.eBinary("eq.ref", dst, v, out.nullReg("ref?"))
            empty = false
        }
        for (m in errorMembers(t)) {
            val mark = out.mark()
            val hit = if (empty) dst else out.temp("bool")
            val g = m.errorGlobal
            if (g != null) {
                val obj = out.temp(m.type)
                lowerer.places.emitGlobalLoad(obj, g)
                out.eBinary("eq.ref", hit, v, obj)
            } else {
                out.emit(IrTypeOp(hit, "is.type", v, irNonNullValue(irTypeValueOf(m.type))))
            }
            if (!empty) out.eBinary("or.bool", dst, dst, hit)
            empty = false
            out.release(mark)
        }
    }
}
