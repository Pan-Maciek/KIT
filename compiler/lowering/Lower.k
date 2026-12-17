// AST -> kit IR lowering for the self-hosted compiler.

import kit.collection.*

import kit.core.*

private fun isLateinitRead(e: Expr): Boolean {
    var p: PropSym? = null
    if (e is NameExpr) p = e.prop
    else if (e is MemberExpr) p = e.prop
    return p != null && (p.isLateinit() || p.isAccessor())
}

class SuffixCounter(var next: Int)

val kNoResultTrap = "unreachable: no result"

// Whether a global of type `t` lives in a cell: it does not fit a global's slot.
internal fun inGlobalCell(t: SemType): Boolean = t.kind == SemTypeKind.Struct || t.isValueOptional()

// Lowers one function body. It owns the variables in scope, evaluates operands
// in order and dispatches each expression and statement to the class for its
// kind; the IR function itself belongs to `out`.
class FnLowerer(
    val prog: Program,
    val fnSym: FunSym?,
    fnName: String,
    retIr: IrType,
    val lamBase: String,
    val lamCounter: SuffixCounter,
    val extraFns: ArrayList<IrFunction>,
    val enclosingTps: ArrayList<TypeParamSym>
) {
    private val out: FnEmitter = FnEmitter(fnName, retIr)
    private val vars: HashMap<VarSym, String> = HashMap<VarSym, String>()
    // The immortal class whose initializer this lowers (not in its lambdas, which run when called): there the object
    // is `this`, and enum entries are elements of `%entries`.
    private var immortalSelf: ClassSym? = null
    private var entriesReg: String = ""

    internal val places: PlaceLowering = PlaceLowering(this, out)
    internal val assign: AssignLowering = AssignLowering(this, out)
    internal val calls: CallLowering = CallLowering(this, out)
    internal val closures: ClosureLowering = ClosureLowering(this, out)
    internal val builtins: BuiltinLowering = BuiltinLowering(this, out)
    internal val access: AccessLowering = AccessLowering(this, out)
    internal val exprs: ExprLowering = ExprLowering(this, out)
    internal val flow: ControlFlowLowering = ControlFlowLowering(this, out)
    internal val errors: ErrorLowering = ErrorLowering(this, out)
    private val exceptions: ExceptionLowering = ExceptionLowering(this, out)
    internal val adapt: AdaptLowering = AdaptLowering(this, out)
    internal val objects: ObjectLowering = ObjectLowering(this, out)

    internal fun varReg(v: VarSym): String {
        val t = if (v.boxed) places.cellIrType(v.type) else if (v.isRef) byrefIr(v.type) else irTypeOf(v.type)
        if (t.isVoid()) return ""
        val r = out.addLocalReg(v.name, t, true)
        vars[v] = r
        return r
    }

    internal fun lookupVar(v: VarSym): String = vars[v] ?: ""

    internal fun bindVar(v: VarSym, r: String) {
        vars[v] = r
    }

    // `dst` = local `sym` read at type `t` (its declared type or a narrowing of it).
    internal fun genLocalRead(sym: VarSym, t: SemType, dst: String) {
        if (sym.isRef) {
            out.emit(IrUnary(dst, irOp(Opcode.RefLoad, TypeKind.Param), lookupVar(sym)))
        } else if (sym.boxed) {
            val cr = lookupVar(sym)
            val nt = irTypeOf(t)
            val st = irTypeOf(sym.type)
            if (nt == st) {
                places.emitCellLoad(dst, cr, sym.type)
            } else {
                val tmp = out.temp(st)
                places.emitCellLoad(tmp, cr, sym.type)
                if (nt == st.nonNull()) out.eMov(dst, tmp)
                else out.emitNarrowCast(dst, tmp, irTypeValueOf(t))
            }
        } else {
            val r = lookupVar(sym)
            val nt = irTypeOf(t)
            val st = irTypeOf(sym.type)
            if (nt == st || nt == st.nonNull()) out.eMov(dst, r)
            else out.emitNarrowCast(dst, r, irTypeValueOf(t))
        }
    }

    internal fun thisReg(): String = lookupVar(fnSym!!.thisVar!!)

    // If `e` names an `inline` property: the register of the object that holds it (what the
    // `field.array.*` instructions take), else null. `laterMutates`: a later operand may assign what it names.
    internal fun inlineOwner(e: Expr, laterMutates: Boolean): String? {
        if (e is NameExpr) {
            val p = e.prop
            return if (p != null && p.isInline()) thisReg() else null
        }
        if (e is MemberExpr) {
            val p = e.prop
            if (p == null || !p.isInline()) return null
            val r = places.lowerReceiver(e.receiver, false)
            if (!laterMutates || !out.isVar(r)) return r
            val c = out.temp(e.receiver.type)
            out.eMov(c, r)
            return c
        }
        return null
    }

    // --- Public entry points ---

    fun runInit(globals: ArrayList<GlobalSym>): IrFunction {
        out.beginEntry()
        for (g in globals) {
            val mark = out.mark()
            out.enterLoc(g.loc)
            val initE = g.decl!!.init
            if (initE.type.isNothing()) {
                gen(initE, "")
            } else {
                val v = lower(initE, irTypeOf(g.type!!))
                places.emitGlobalInit(g, v)
            }
            out.release(mark)
        }
        if (out.isOpen()) out.emitRet("")
        return out.finalize()
    }

    // `C::__init` of an immortal class (docs/internals/ir.md "Immortal classes"): an object's takes the object, an
    // enum's with several entries takes the array of them and builds each in turn.
    fun runImmortalInit(): IrFunction {
        val fn = fnSym!!
        val c = fn.owner!!
        out.enterLoc(c.decl.loc)
        val count = c.immortalCount()
        immortalSelf = c
        if (count == 1) {
            val self = out.addParam("this", irTypeOf(c.type))
            vars[fn.thisVar!!] = self
            out.beginEntry()
            if (c.isEnum) {
                for (p in fn.params) vars[p] = out.addLocalReg(p.name, irTypeOf(p.type), true)
                val name = out.addLocalReg("name", IrPrim.string(), true)
                genEnumArgs(c, 0, name)
                if (out.isOpen()) {
                    storeEnumHeader(c, self, name, out.constI32(0))
                    lowerInitBody(self)
                }
            } else {
                lowerInitBody(self)
            }
            if (out.isOpen()) out.emitRet("")
            return out.finalize()
        }
        entriesReg = out.addParam("entries", irTypeOf(prog.types.arrayOfKind(c.type, ArrayKind.Immutable)))
        out.beginEntry()
        val self = out.addLocalReg("this", irTypeOf(c.type), true)
        vars[fn.thisVar!!] = self
        for (p in fn.params) vars[p] = out.addLocalReg(p.name, irTypeOf(p.type), true)
        val name = out.addLocalReg("name", IrPrim.string(), true)
        val k = out.addLocalReg("k", IrPrim.I32, true)
        out.emit(IrConst(k, irOp(Opcode.ConstI32), IrIntImm(0L)))
        val loop = out.newBlock("entry.loop")
        out.switchTo(loop)
        out.emitArrayLoad(self, entriesReg, k, null, c.type)
        val bad = out.newBlock("entry.bad")
        val body = out.newBlock("entry.body")
        val done = out.newBlock("entry.done")
        val blocks = ArrayList<IrBlock>()
        val cases = ArrayList<IrSwitchCase>()
        for (i in 0 until count) {
            val b = out.newBlock("entry.args")
            blocks.add(b)
            cases.add(IrSwitchCase(i, b.label))
        }
        out.emitTerm(IrSwitch(k, bad.label, cases))
        for (i in 0 until count) {
            out.at(blocks[i])
            val mark = out.mark()
            genEnumArgs(c, i, name)
            if (out.isOpen()) out.emitJmp(body)
            out.release(mark)
        }
        out.at(body)
        storeEnumHeader(c, self, name, k)
        lowerInitBody(self)
        if (out.isOpen()) {
            out.eBinaryImm(irOp(Opcode.Add, TypeKind.I32), k, k, IrIntImm(1L))
            val more = out.temp(IrPrim.Bool)
            out.eBinaryImm(irOp(Opcode.Lt, TypeKind.I32), more, k, IrIntImm(count.toLong()))
            out.emitBr(more, loop, done)
        }
        out.at(done)
        out.emitRet("")
        out.at(bad)
        out.emitTrap("unreachable: no such enum entry")
        return out.finalize()
    }

    // The name of entry `i` into `name`, and its arguments into the registers of the parameters.
    private fun genEnumArgs(c: ClassSym, i: Int, name: String) {
        val fn = fnSym!!
        val entry = c.decl.enumEntries[i]
        out.emit(IrConst(name, irOp(Opcode.ConstStr), IrStrImm(entry.name)))
        if (anyNothing(entry.args)) {
            genUntilNothing(entry.args)
            return
        }
        val regs = lowerArgs(entry.args, fn.owner!!.ctor!!)
        for (j in 0 until regs.size()) out.eMov(lookupVar(fn.params[j]), regs[j])
    }

    private fun storeEnumHeader(c: ClassSym, self: String, name: String, ordinal: String) {
        places.emitFieldStore(self, c.propsByName["name"]!!, name)
        places.emitFieldStore(self, c.propsByName["ordinal"]!!, ordinal)
    }

    // The instance of object `c`.
    internal fun genObject(c: ClassSym, dst: String) {
        if (immortalSelf === c) out.eMov(dst, lookupVar(fnSym!!.thisVar!!))
        else out.emit(IrConstObj(dst, LowerNames.ofClass(c), 0))
    }

    // `E.entry` or `E.entries`.
    internal fun genEnumRef(ref: EnumRef, dst: String) {
        val c = ref.owner
        if (immortalSelf === c && !ref.isEntries()) {  // an earlier entry, in an argument of a later one
            out.emitArrayLoad(dst, entriesReg, "", IrIntImm(ref.ordinal.toLong()), c.type)
        } else if (!ref.isEntries()) {
            out.emit(IrConstObj(dst, LowerNames.ofClass(c), ref.ordinal))
        } else if (c.isImmortal()) {
            out.emit(IrConstEntries(dst, LowerNames.ofClass(c)))
        } else {  // no entries: nothing immortal to hold them
            val arr = out.temp(prog.types.arrayOf(c.type))
            out.emit(IrUnary(arr, irOp(Opcode.ArrayNew, TypeKind.Ref), out.constI32(0)).withSite(out.site()))
            out.eUnary(irOp(Opcode.ArrayFreeze), dst, arr)
        }
    }

    // The entry point of a fallible `main` (`body`): the runtime cannot call one,
    // so this does, and traps on an error.
    fun runEntry(body: FunSym): IrFunction {
        out.enterLoc(body.decl!!.loc)
        val regs = ArrayList<String>()
        for (p in body.params) regs.add(out.addParam(p.name, irTypeOf(p.type)))
        out.beginEntry()
        val result = if (out.retIrType.isVoid()) "" else out.temp(out.retIrType)
        val failed = out.newBlock("failed")
        val ok = out.newBlock("ok")
        val err = out.addLocalReg("err", irTypeOf(prog.errorClass!!.type), false)
        val d = if (result.isEmpty()) null else result
        out.emitTry(IrCall.tryCall(d, irOp(Opcode.CallTry), irCallTarget(body), IrArgs.regs(regs), ok.label, err, failed.label)
            .withSite(out.site()), ok)
        out.emitRet(result)
        out.at(failed)
        out.emitTrap(kUnhandledErrorTrap)
        return out.finalize()
    }

    fun run(): IrFunction {
        val fn = fnSym!!
        // What no expression of the body covers, or all of a generated method, is at the declaration.
        val decl = fn.decl
        val owner = fn.owner
        if (decl != null) out.enterLoc(decl.loc)
        else if (owner != null) out.enterLoc(owner.decl.loc)
        if (!fn.isCtor && fn.isFallible()) out.setFallible()
        val tv = fn.thisVar
        if (tv != null && !fn.isCtor) {
            vars[tv] = out.addParam("this", if (tv.type.isStruct()) byrefIr(tv.type) else irTypeOf(tv.type))
        }
        for (p in fn.params) {
            vars[p] = out.addParam(p.name, irTypeOf(p.type))
        }
        out.beginEntry()

        if (fn.isCtor) {
            lowerCtor()
        } else if (fn.accessorProp != null) {
            lowerGeneratedAccessor(fn)
        } else if (fn.delegateProp != null) {
            lowerDelegateForward(fn)
        } else if (fn.traitRole != 0) {
            lowerTraitRole(fn)
        } else {
            val decl = fn.decl!!
            if (decl.exprBody) {
                val mark = out.mark()
                if (decl.body!!.isErrorReturn) {
                    errors.emitErrorReturn(decl.body!!)
                } else if (!out.retIrType.isVoid()) {
                    val r = lower(decl.body!!, out.retIrType)
                    out.emitRet(r)
                } else {
                    gen(decl.body!!, "")
                    out.emitRet("")
                }
                out.release(mark)
            } else {
                genBlock(decl.body as BlockExpr, "")
                if (out.isOpen()) out.emitNoReturn()
            }
        }
        return out.finalize()
    }

    // `get$x` or `set$x` of a class, for the slot of a trait's property that its stored property `x` implements.
    private fun lowerGeneratedAccessor(fn: FunSym) {
        val p = fn.accessorProp!!
        if (fn.params.isEmpty()) {
            val v = out.temp(p.type!!)
            places.emitFieldLoad(v, thisReg(), p)
            out.emitRet(v)
        } else {
            places.emitFieldStore(thisReg(), p, lookupVar(fn.params[0]))
            out.emitRet("")
        }
    }

    // A method of a class that delegates a trait (`: T by inner`): `this.inner.m(args)`, by the trait's slot.
    private fun lowerDelegateForward(fn: FunSym) {
        val p = fn.delegateProp!!
        val target = fn.delegateTarget!!
        val recv = out.temp(p.type!!)
        places.emitFieldLoad(recv, thisReg(), p)
        val regs = ArrayList<String>()
        regs.add(recv)
        for (a in fn.params) regs.add(lookupVar(a))
        val rt = fn.ret!!
        if (irTypeOf(rt).isVoid()) {
            calls.emitMethodCall(target.owner, target, "", regs)
            if (out.isOpen()) out.emitRet("")
        } else {
            val v = out.temp(rt)
            calls.emitMethodCall(target.owner, target, v, regs)
            if (out.isOpen()) out.emitRet(v)
        }
    }

    // `T::$fields(this, params)` stores each field's initial value through its setter slot; `T::$init(this, params)`
    // runs the `init` blocks.
    private fun lowerTraitRole(fn: FunSym) {
        val c = fn.owner!!
        for (m in c.decl.members) {
            if (fn.traitRole == 1 && m.kind == ClassMemberKind.Property) {
                val pd = m.prop!!
                val init = pd.init ?: continue
                val tp = c.propsByName[pd.name]!!
                val mark = out.mark()
                if (init.type.isNothing()) {
                    gen(init, "")
                } else {
                    val v = lower(init, irTypeOf(tp.type!!))
                    places.emitFieldStore(thisReg(), tp, v)
                }
                out.release(mark)
            } else if (fn.traitRole == 2 && m.kind == ClassMemberKind.Init) {
                genBlock(m.initBlock!!, "")
            }
        }
        if (out.isOpen()) out.emitRet("")
    }

    fun runLambda(lam: LambdaExpr): IrFunction {
        out.enterLoc(lam.loc)
        out.setTypeParams(irTypeParams(enclosingTps, 0))
        if ((lam.type as FuncType).errors != null) out.setFallible()
        val envReg = out.addParam("env", IrPrim.Ref)
        for (p in lam.paramSyms) {
            val pname = if (p.name == "_") "p" else p.name
            vars[p] = out.addParam(pname, irTypeOf(p.type))
        }
        val capRegs = ArrayList<String>()
        for (i in 0 until lam.captures.size()) {
            val cap = lam.captures[i]
            val capIr = if (cap.boxed) places.cellIrType(cap.type) else irTypeOf(cap.type)
            out.addCapture(capIr)
            val r = out.addLocalReg(cap.name, capIr, true)
            vars[cap] = r
            capRegs.add(r)
        }
        out.beginEntry()
        for (i in 0 until capRegs.size()) {
            out.emit(IrClosureCap(capRegs[i], envReg, i))
        }
        var errorLast = false
        if (!lam.body.stmts.isEmpty()) {
            val last = lam.body.stmts.last()
            errorLast = last is ExprStmt && last.expr.isErrorReturn
        }
        if (out.retIrType.isVoid() || errorLast) {
            genBlock(lam.body, "")
            if (out.isOpen()) out.emitRet("")
        } else {
            val r = lower(lam.body, out.retIrType)
            if (out.isOpen()) {
                if (r.isEmpty()) out.emitTrap(kNoResultTrap)
                else out.emitRet(r)
            }
        }
        return out.finalize()
    }

    // --- Expressions ---

    internal fun lower(e: Expr): String {
        val previous = out.enterLoc(e.loc)
        val r = lowerHere(e)
        out.loc = previous
        return r
    }

    private fun lowerHere(e: Expr): String {
        if (!e.type.hasValue()) {
            gen(e, "")
            return ""
        }
        if (e is NameExpr && e.unboxed == null && e.adaptFrom == null) {
            val sym = e.sym
            if (sym != null && !sym.boxed && !sym.isRef) {
                val r = lookupVar(sym)
                val nt = irTypeOf(e.type)
                val st = irTypeOf(sym.type)
                if (nt == st) return r
                if (nt == st.nonNull()) return out.asNonNull(r)  // smart cast T? -> T
                val t = out.temp(nt)
                out.emitNarrowCast(t, r, irTypeValueOf(e.type))
                return t
            }
        }
        if (e is ThisExpr && !e.type.isStruct() && e.unboxed == null && e.adaptFrom == null) return lookupVar(e.sym!!)
        if (e is NullLitExpr) return out.nullReg(IrPrim.RefNull)
        if (e is NotNullExpr && e.adaptFrom == null && isPlainNullableRef(e.operand)) {
            val v = lower(e.operand)
            return out.asNonNull(v)
        }
        val t = out.temp(e.type)
        gen(e, t)
        return t
    }

    internal fun lower(e: Expr, wantIr: IrType): String {
        val previous = out.enterLoc(e.loc)
        val r = lowerHere(e, wantIr)
        out.loc = previous
        return r
    }

    private fun lowerHere(e: Expr, wantIr: IrType): String {
        if (e.type.isKind(SemTypeKind.Null) &&
            (wantIr is IrRefType || wantIr.isParam() || wantIr.isOptional())) {
            if (e is NullLitExpr) return out.nullReg(wantIr)
            val t = out.temp(wantIr)
            gen(e, t)
            return t
        }
        return out.coerce(lower(e), wantIr)
    }

    internal fun lowerOperands(es: ArrayList<Expr>, want: ArrayList<IrType>?): ArrayList<String> {
        val n = es.size()
        val laterMut = Array<Boolean>(n)
        var i = n - 1
        while (i > 0) {
            laterMut[i - 1] = laterMut[i] || es[i].mutates
            i--
        }
        val regs = ArrayList<String>()
        for (k in 0 until n) {
            var r = if (want == null) lower(es[k]) else lower(es[k], want[k])
            if (laterMut[k] && out.isVar(r)) {
                val t = out.temp(es[k].type)
                out.eMov(t, r)
                r = t
            }
            regs.add(r)
        }
        return regs
    }

    internal fun lowerArgs(args: ArrayList<Expr>, fn: FunSym): ArrayList<String> {
        val want = ArrayList<IrType>()
        for (i in 0 until args.size()) want.add(irTypeOf(fn.params[i].type))
        return lowerOperands(args, want)
    }

    internal fun anyNothing(es: ArrayList<Expr>): Boolean {
        for (e in es) if (e.type.isNothing()) return true
        return false
    }

    internal fun genUntilNothing(es: ArrayList<Expr>) {
        for (e in es) {
            gen(e, "")
            if (e.type.isNothing()) return
        }
    }

    internal fun lowerLhs(lhs: Expr, rhs: Expr): String {
        var a = lower(lhs)
        if (rhs.mutates && out.isVar(a)) {
            val t = out.temp(lhs.type)
            out.eMov(t, a)
            a = t
        }
        return a
    }

    internal fun gen(e: Expr, dstIn: String) {
        val previous = out.enterLoc(e.loc)
        genHere(e, dstIn)
        out.loc = previous
    }

    private fun genHere(e: Expr, dstIn: String) {
        if (e.unboxed != null) {
            exprs.genBox(e, dstIn)
            return
        }
        if (e.adaptFrom != null) {
            adapt.genAdapt(e, dstIn)
            return
        }
        var dst = if (e.type.hasValue()) dstIn else ""
        if (!dst.isEmpty() && out.isOptionalReg(dst) && !e.type.nullable) {
            val v = out.temp(e.type)
            gen(e, v)
            out.eUnary(irOp(Opcode.OptLift), dst, v)
            return
        }
        if (!dst.isEmpty() && out.isOptionalReg(dst) && e.type.isKind(SemTypeKind.Null)) {
            if (e !is NullLitExpr) gen(e, out.temp(IrPrim.RefNull))
            out.emit(IrNullary(dst, irOp(Opcode.OptNone)))
            return
        }
        // A discarded `lateinit` read still checks.
        if (dst.isEmpty() && e.type.hasValue() && isLateinitRead(e)) dst = out.temp(e.type)
        when (e) {
            is IntLitExpr -> if (!dst.isEmpty()) {
                if (e.type.isKind(SemTypeKind.Double)) out.emit(IrConst(dst, irOp(Opcode.ConstF64), IrF64Imm(e.signedValue().toDouble())))
                else out.eConst(dst, e.type, e.signedValue())
            }
            is DoubleLitExpr -> if (!dst.isEmpty()) out.emit(IrConst(dst, irOp(Opcode.ConstF64), IrF64Imm(e.value)))
            is BoolLitExpr -> if (!dst.isEmpty()) out.eConst(dst, e.type, if (e.value) 1L else 0L)
            is CharLitExpr -> if (!dst.isEmpty()) out.eConst(dst, e.type, e.value.toLong())
            is StringLitExpr -> if (!dst.isEmpty()) out.emit(IrConst(dst, irOp(Opcode.ConstStr), IrStrImm(e.value)))
            is NullLitExpr -> if (!dst.isEmpty()) out.emit(IrNullary(dst, irOp(Opcode.ConstNull)))
            is TemplateExpr -> gen(e.concat!!, dst)
            is ThisExpr -> if (!dst.isEmpty()) {
                if (e.type.isStruct()) out.emit(IrUnary(dst, irOp(Opcode.RefLoad, TypeKind.Param), lookupVar(e.sym!!)))
                else out.eMov(dst, lookupVar(e.sym!!))
            }
            is NameExpr -> if (!dst.isEmpty()) {
                val sym = e.sym
                val prop = e.prop
                if (sym != null) {
                    genLocalRead(sym, e.type, dst)
                } else if (prop != null) {
                    places.emitFieldLoad(dst, thisReg(), prop)
                } else if (e.objectRef != null) {
                    genObject(e.objectRef!!, dst)
                } else {
                    places.emitGlobalLoad(dst, e.global!!)
                }
            }
            is LambdaExpr -> closures.genLambda(e, dst)
            is InvokeExpr -> {
                val op = e.opCall
                if (op != null) gen(op, dst) else closures.genInvoke(e, dst)
            }
            is TempExpr -> if (!dst.isEmpty()) {
                val source = e.source ?: e
                if (source.byRef) out.emit(IrUnary(dst, irOp(Opcode.RefLoad, TypeKind.Param), source.reg))
                else out.eMov(dst, source.reg)
            }
            is UnaryExpr -> exprs.genUnary(e, dst)
            is BinaryExpr -> exprs.genBinary(e, dst)
            is ChainExpr -> exprs.genChain(e, dst)
            is IncDecExpr -> assign.genIncDec(e, dst)
            is CallExpr -> calls.genCall(e, dst)
            is MemberCallExpr -> access.genMemberCall(e, dst)
            is ObjectLitExpr -> objects.genObjectLit(e, dst)
            is TypeRefExpr -> {}
            is MemberExpr -> access.genMember(e, dst)
            is TupleExpr -> gen(e.ctorCall!!, dst)
            is IndexExpr -> access.genIndex(e, dst)
            is NotNullExpr -> access.genNotNull(e, dst)
            is ElvisExpr -> access.genElvis(e, dst)
            is IsExpr -> exprs.genIs(e, dst)
            is CastExpr -> exprs.genCast(e, dst)
            is RangeExpr -> {}
            is IfExpr -> flow.genIf(e, dst)
            is WhenExpr -> flow.genWhen(e, dst)
            is BlockExpr -> genBlock(e, dst)
            is TryExpr -> errors.genTry(e, dst)
            is ThrowExpr -> exceptions.genThrow(e)
            is TryBlockExpr -> exceptions.genTryBlock(e, dst)
            is ReturnExpr -> {
                val rv = e.value
                if (rv != null && rv.isErrorReturn) {
                    errors.emitErrorReturn(rv)
                } else if (rv != null && !out.retIrType.isVoid()) {
                    val v = lower(rv, out.retIrType)
                    out.emitRet(v)
                } else {
                    if (rv != null) gen(rv, "")
                    out.emitRet("")
                }
            }
            is BreakExpr -> flow.genBreak()
            is ContinueExpr -> flow.genContinue()
        }
    }

    // --- Statements ---

    private fun genBlock(b: BlockExpr, dst: String) {
        val n = b.stmts.size()
        for (i in 0 until n) {
            val s = b.stmts[i]
            if (s is ExprStmt && s.expr.isErrorReturn) {  // the last value of a lambda
                errors.emitErrorReturn(s.expr)
            } else if (i + 1 == n && !dst.isEmpty() && s is ExprStmt) {
                val mark = out.mark()
                gen(s.expr, dst)
                out.release(mark)
            } else {
                lowerStmt(s)
            }
        }
    }

    private fun lowerStmt(s: Stmt) {
        val mark = out.mark()
        val previous = out.enterLoc(s.loc)
        when (s) {
            is ExprStmt -> gen(s.expr, "")
            is VarDeclStmt -> {
                val sym = s.sym!!
                if (sym.isRef) {
                    val a = places.structAddr(s.init, false)
                    out.eMov(varReg(sym), a)
                } else if (sym.boxed) {
                    if (s.init.type.isNothing()) {
                        gen(s.init, "")
                    } else {
                        val v = lower(s.init, irTypeOf(sym.type))
                        val r = varReg(sym)
                        places.emitCellNew(r, sym.type)
                        places.emitCellStore(r, sym.type, v)
                    }
                } else {
                    val r = varReg(sym)
                    gen(s.init, r)
                }
            }
            is DestructureStmt -> lowerDestructure(s)
            is AssignStmt -> assign.lowerAssign(s)
            is WhileStmt -> flow.lowerWhile(s)
            is DoWhileStmt -> flow.lowerDoWhile(s)
            is ForStmt -> flow.lowerFor(s)
        }
        out.loc = previous
        out.release(mark)
    }

    private fun lowerDestructure(s: DestructureStmt) {
        if (s.init.type.isNothing()) {
            gen(s.init, "")
            return
        }
        val tuple = lower(s.init)
        for (n in s.names) {
            val sym = n.sym ?: continue
            val r = varReg(sym)
            if (sym.boxed) {
                val v = out.temp(sym.type)
                places.emitFieldLoad(v, tuple, n.prop!!)
                places.emitCellNew(r, sym.type)
                places.emitCellStore(r, sym.type, v)
            } else {
                places.emitFieldLoad(r, tuple, n.prop!!)
            }
        }
    }

    // --- Constructors ---

    private fun lowerInitBody(self: String) {
        val fn = fnSym!!
        val c = fn.owner!!
        // The traits this class takes on, those they extend first: their fields get their initial values before the
        // class's own, and their `init` blocks run when it is built.
        val traits = ArrayList<ClassSym>()
        val traitRegs = ArrayList<ArrayList<String>>()
        var ti = c.allInterfaces.size() - 1
        while (ti >= 0) {
            val t = c.allInterfaces[ti]
            ti--
            if (c.isDelegated(t) || (t.traitFields == null && t.traitInit == null)) continue
            val regs = ArrayList<String>()
            regs.add(self)
            val targs = c.traitArgs[t]
            if (targs != null) {
                val mark = out.mark()
                val vals = lowerArgs(targs, t.traitFields ?: t.traitInit!!)
                for (k in 0 until vals.size()) {  // kept: the arguments are used again at the end
                    val keep = out.addLocalReg(t.traitParams[k].name, irTypeOf(t.traitParams[k].type), false)
                    out.eMov(keep, vals[k])
                    regs.add(keep)
                }
                out.release(mark)
            }
            traits.add(t)
            traitRegs.add(regs)
            val tf = t.traitFields
            if (tf != null) calls.emitCall(tf, "", regs)
        }
        val params = c.decl.params
        for (i in 0 until params.size()) {
            if (params[i].kind == CtorParamKind.Plain) continue
            val p = c.propsByName[params[i].name]!!
            places.emitFieldStore(self, p, lookupVar(fn.params[i]))
        }
        for (m in c.decl.members) {
            if (m.kind == ClassMemberKind.Property) {
                val pd = m.prop!!
                val p = c.propsByName[pd.name]!!
                val init = pd.init ?: continue  // lateinit: left null
                if (p.isInline()) {
                    lowerInlineFill(self, init as CallExpr, p)
                    continue
                }
                val mark = out.mark()
                if (init.type.isNothing()) {
                    gen(init, "")
                } else {
                    val v = lower(init, irTypeOf(p.type!!))
                    places.emitFieldStore(self, p, v)
                }
                out.release(mark)
            } else if (m.kind == ClassMemberKind.Init) {
                genBlock(m.initBlock!!, "")
            }
        }
        for (k in 0 until traits.size()) {
            val ti2 = traits[k].traitInit
            if (ti2 != null) calls.emitCall(ti2, "", traitRegs[k])
        }
    }

    // The `inline` property's `Array<T>(n)` allocates with the object (`new.inline`, in `lowerCtor`); here, at
    // its place among the members, a lambda fills it: `Array<T>(n) { i -> ... }`.
    private fun lowerInlineFill(self: String, init: CallExpr, p: PropSym) {
        if (init.builtinKind() != Builtin.ArrayInit) return
        val mark = out.mark()
        var fnReg = out.asNonNull(lower(init.args[1]))
        if (out.isVar(fnReg)) {
            val ft = out.temp(init.args[1].type)
            out.eMov(ft, fnReg)
            fnReg = ft
        }
        val elem = (p.type as ArrayType).elem
        val lenR = out.temp(IrPrim.I32)
        out.eUnary(irOp(Opcode.FieldArrayLen), lenR, self)
        val i = out.temp(IrPrim.I32)
        out.emit(IrConst(i, irOp(Opcode.ConstI32), IrIntImm(0L)))
        val test = out.newBlock("arrinit")
        val body = out.newBlock("arrbody")
        val exit = out.newBlock("arrend")
        out.switchTo(test)
        val cmp = out.temp(IrPrim.Bool)
        out.eBinary(irOp(Opcode.Lt, TypeKind.I32), cmp, i, lenR)
        out.emitBr(cmp, body, exit)
        out.switchTo(body)
        val valR = out.temp(irTypeOf(elem))
        out.emit(IrCall(valR, irOp(Opcode.ClosureCall), IrRegTarget(fnReg), IrArgs.of(i)).withSite(out.site()))
        out.emitFieldArrayStore(self, i, null, valR, elem)
        out.eBinaryImm(irOp(Opcode.Add, TypeKind.I32), i, i, IrIntImm(1L))
        out.emitJmp(test)
        out.switchTo(exit)
        out.release(mark)
    }

    private fun lowerCtor() {
        val fn = fnSym!!
        val c = fn.owner!!
        val self = out.addLocalReg("this", irTypeOf(c.type), true)
        if (c.isStruct()) {
            // Stores into a local struct; the fields are the parameters.
            val r = out.temp(byrefIr(c.type))
            out.eUnary(irOp(Opcode.RefLocal), r, self)
            val params = c.decl.params
            for (i in 0 until params.size()) places.emitFieldStore(r, c.propsByName[params[i].name]!!, lookupVar(fn.params[i]))
            out.emitRet(self)
            return
        }
        vars[fn.thisVar!!] = self
        var inlineProp: PropSym? = null
        for (p in c.props) if (p.isInline()) inlineProp = p
        if (inlineProp != null) {
            // The length comes first: the object is allocated with its array in one piece.
            val len = lower((inlineProp.decl!!.init as CallExpr).args[0], IrPrim.I32)
            out.emit(IrUnary(self, irOp(Opcode.NewInline), len).withSite(out.site()))
        } else {
            out.emit(IrNewOp(self, LowerNames.ofClass(c)).withSite(out.site()))
        }
        lowerInitBody(self)
        out.emitRet(self)
    }
}
