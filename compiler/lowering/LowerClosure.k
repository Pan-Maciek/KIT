// Lambdas and calls of function values.

// Lifts lambdas into functions of their own and calls closures.

import kit.collection.*

import kit.core.*

internal class ClosureLowering(private val lowerer: FnLowerer, private val out: FnEmitter) {
    private val prog: Program = lowerer.prog
    private val fnSym: FunSym? = lowerer.fnSym
    private val lamBase: String = lowerer.lamBase
    private val lamCounter: SuffixCounter = lowerer.lamCounter
    private val extraFns: ArrayList<IrFunction> = lowerer.extraFns
    private val enclosingTps: ArrayList<TypeParamSym> = lowerer.enclosingTps

    internal fun genLambda(e: LambdaExpr, dst: String) {
        val id = lamCounter.next
        lamCounter.next++
        val lname = "$lamBase.__lam$id"
        val lamRetIr = irTypeOf((e.type as FuncType).ret)
        val child = FnLowerer(prog, fnSym, lname, lamRetIr, lamBase, lamCounter, extraFns, enclosingTps)
        val body = child.runLambda(e)
        body.meta = IrMeta(Visibility.Internal, GeneratedKind.Lambda, "", "")
        extraFns.add(body)
        if (dst.isEmpty()) return
        val capRegs = ArrayList<String>()
        for (cap in e.captures) capRegs.add(lowerer.lookupVar(cap))
        val sigParts = ArrayList<IrType>()
        sigParts.add(IrRefType(null, false))  // the closure environment parameter
        for (p in e.paramSyms) sigParts.add(openIrTypeValue(p.type, enclosingTps))
        out.emit(IrCall(dst, "closure.new", IrDeclTarget(IrQualName(lname, closureTypeArgs(enclosingTps)), IrSignature(sigParts)), irRegArgs(capRegs)).withSite(out.site()))
    }

    internal fun emitClosureCall(
        fnRegIn: String, fnType: SemType, args: ArrayList<Expr>, dst: String, isSafe: Boolean
    ) {
        val want = ArrayList<String>()
        val ft = fnType as FuncType
        val ps = ft.params
        for (i in 0 until ps.size()) want.add(irTypeOf(ps[i]))
        val aRegs = lowerer.lowerOperands(args, want)
        val fnReg = out.asNonNull(fnRegIn)
        val retT = ft.ret
        val rIr = irTypeOf(retT)
        val d = if (rIr != "void") dst else ""
        val es = ft.errors
        lowerer.errors.emitDispatch(d, "closure.call", IrRegTarget(fnReg), aRegs, es != null,
            es != null && !isEmptyErrorSet(es))
        if (retT.isNothing() && !isSafe) {
            out.emitNoReturn()
        }
    }

    internal fun genInvoke(e: InvokeExpr, dst: String) {
        if (e.target.type.isNothing()) {
            lowerer.gen(e.target, "")
            return
        }
        var fnReg = lowerer.lower(e.target)
        if (lowerer.anyNothing(e.args)) {
            lowerer.genUntilNothing(e.args)
            return
        }
        var argsMut = false
        for (a in e.args) if (a.mutates) argsMut = true
        if (argsMut && out.isVar(fnReg)) {
            val t = out.temp(e.target.type)
            out.eMov(t, fnReg)
            fnReg = t
        }
        emitClosureCall(fnReg, e.target.type, e.args, dst, false)
    }

    // A call of a local, property or global of function type.
    internal fun genNamedClosureCall(c: CallExpr, dst: String) {
        if (c.closureVar != null) {
            val cv = c.closureVar!!
            val ct = c.closureType!!
            var r = ""
            if (cv.boxed) {
                r = out.temp(ct)
                val cr = lowerer.lookupVar(cv)
                val nt = irTypeOf(ct)
                val st = irTypeOf(cv.type)
                if (nt == st) lowerer.places.emitCellLoad(r, cr, cv.type)
                else {
                    val raw = out.temp(st)
                    lowerer.places.emitCellLoad(raw, cr, cv.type)
                    if (nt == irNonNull(st)) out.eMov(r, raw)
                    else out.emitNarrowCast(r, raw, irTypeValueOf(ct))
                }
            } else {
                r = lowerer.lookupVar(cv)
                val nt = irTypeOf(ct)
                val st = irTypeOf(cv.type)
                if (nt != st) {
                    val t = out.temp(nt)
                    if (nt == irNonNull(st)) out.eMov(t, r)
                    else out.emitNarrowCast(t, r, irTypeValueOf(ct))
                    r = t
                }
            }
            var argsMut = false
            for (a in c.args) if (a.mutates) argsMut = true
            if (argsMut && out.isVar(r)) {
                val t = out.temp(ct)
                out.eMov(t, r)
                r = t
            }
            emitClosureCall(r, ct, c.args, dst, false)
            return
        }
        if (c.closureProp != null) {
            val ct = c.closureType!!
            val r = out.temp(ct)
            lowerer.places.emitFieldLoad(r, lowerer.thisReg(), c.closureProp!!)
            emitClosureCall(r, ct, c.args, dst, false)
            return
        }
        if (c.closureGlobal != null) {
            val ct = c.closureType!!
            val r = out.temp(ct)
            lowerer.places.emitGlobalLoad(r, c.closureGlobal!!)
            emitClosureCall(r, ct, c.args, dst, false)
        }
    }
}
