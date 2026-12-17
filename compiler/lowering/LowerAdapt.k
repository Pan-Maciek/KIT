// The conversions Sema leaves on an expression (`Expr.adaptFrom`): a function
// value to one that returns on the error channel or does not, and the set an
// error parameter's argument is stored as to its one error.

import kit.collection.*

import kit.core.*

internal class AdaptLowering(private val lowerer: FnLowerer, private val out: FnEmitter) {
    private val prog: Program = lowerer.prog

    internal fun genAdapt(e: Expr, dst: String) {
        val to = e.type
        val from = e.adaptFrom!!
        e.type = from
        e.adaptFrom = null
        var v = lowerer.lower(e)
        e.type = to
        e.adaptFrom = from
        if (dst.isEmpty()) return
        var end: IrBlock? = null
        if (from.nullable) {
            val absent = out.newBlock("adaptnull")
            val present = out.newBlock("adaptval")
            end = out.newBlock("adapted")
            out.emitNullTest(v, absent, present)
            out.at(absent)
            out.eConst(dst, to, 0L)
            out.emitJmp(end)
            out.at(present)
            v = out.asNonNull(v)
        }
        val target = prog.types.nonNull(to)
        val made = if (end == null) dst else out.temp(target)
        if (target is FuncType) emitThunk(made, v, prog.types.nonNull(from) as FuncType, target)
        else out.emitNarrowCast(made, v, irTypeValueOf(target))
        if (end != null) {
            out.eMov(dst, made)
            out.emitJmp(end)
            out.at(end)
        }
    }

    // `dst` = a function of type `to` that calls the function `v` of type `from`;
    // they differ only in whether they return on the error channel.
    private fun emitThunk(dst: String, v: String, from: FuncType, to: FuncType) {
        val id = lowerer.lamCounter.next
        lowerer.lamCounter.next++
        val name = "${lowerer.lamBase}.__lam$id"
        val tps = lowerer.enclosingTps
        val retIr = irTypeOf(to.ret)
        val fromIr = irTypeOf(from)

        val body = FnEmitter(name, retIr)
        body.loc = out.loc
        body.setTypeParams(irTypeParams(tps, 0))
        if (to.errors != null) body.setFallible()
        val env = body.addParam("env", IrPrim.Ref)
        val args = ArrayList<String>()
        val sig = ArrayList<IrType>()
        sig.add(IrRefType(null, false))  // the closure environment parameter
        for (i in 0 until to.params.size()) {
            args.add(body.addParam("p$i", irTypeOf(to.params[i])))
            sig.add(openIrTypeValue(to.params[i], tps))
        }
        body.addCapture(fromIr)
        val f = body.addLocalReg("f", fromIr, true)
        body.beginEntry()
        body.emit(IrClosureCap(f, env, 0))
        val result = if (retIr.isVoid()) "" else body.temp(retIr)
        val d = if (result.isEmpty()) null else result
        if (from.errors == null) {
            body.emit(IrCall(d, irOp(Opcode.ClosureCall), IrRegTarget(f), IrArgs.regs(args)).withSite(body.site()))
        } else {  // it has no errors to return
            val never = body.newBlock("never")
            val ok = body.newBlock("ok")
            val err = body.addLocalReg("err", irTypeOf(prog.errorClass!!.type), false)
            body.emitTry(IrCall.tryCall(d, irOp(Opcode.ClosureCallTry), IrRegTarget(f), IrArgs.regs(args), ok.label, err, never.label)
                .withSite(body.site()), ok)
            body.at(never)
            body.emitTrap(kNoErrorTrap)
            body.at(ok)
        }
        if (to.ret.isNothing()) body.emitTrap(kNoResultTrap)
        else body.emitRet(result)
        val fn = body.finalize()
        fn.meta = IrMeta(Visibility.Internal, GeneratedKind.Lambda, "", "")
        lowerer.extraFns.add(fn)

        val caps = ArrayList<String>()
        caps.add(v)
        out.emit(IrCall(dst, irOp(Opcode.ClosureNew), IrDeclTarget(LowerNames.closure(name, tps), IrSignature(sig)),
            IrArgs.regs(caps)).withSite(out.site()))
    }
}
