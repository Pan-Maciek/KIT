// Exceptions in the IR: `throw`, and `try` blocks as handler table entries
// (docs/design/errors.md §4.2). Entering a `try` block costs nothing.

import kit.core.*

internal class ExceptionLowering(private val lowerer: FnLowerer, private val out: FnEmitter) {
    internal fun genThrow(e: ThrowExpr) {
        if (e.value.type.isNothing()) {
            lowerer.gen(e.value, "")
            return
        }
        var r = out.asNonNull(lowerer.lower(e.value))
        if (e.castToException) {
            val ex = lowerer.prog.exceptionClass!!
            val c = out.temp(irTypeOf(ex.type))
            out.emit(IrTypeOp(c, irOp(Opcode.Cast), r, irTypeValueOf(ex.type)))
            r = c
        }
        out.emitTerm(IrThrow(r))
    }

    internal fun genTryBlock(e: TryBlockExpr, dstIn: String) {
        val dst = if (e.usedAsValue) dstIn else ""
        val start = out.newBlock("try")
        out.switchTo(start)
        lowerer.gen(e.body, dst)
        val last = out.lastBlock()
        val join = out.newBlock("caught")
        out.emitJmp(join)
        for (clause in e.catches) {
            val sym = clause.sym!!
            val handler = out.newBlock("catch")
            val reg = lowerer.varReg(sym)
            out.addHandler(classIrRef((sym.type as ClassType).cls), start, last, handler, reg)
            out.at(handler)
            lowerer.gen(clause.body, dst)
            out.emitJmp(join)
        }
        out.at(join)
    }
}
