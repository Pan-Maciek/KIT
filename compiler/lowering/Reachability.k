// Find declarations reachable from the program roots before emitting IR.

import kit.collection.*
import kit.core.*

class Reachability(val prog: Program) {
    private val classes: HashSet<ClassSym> = HashSet<ClassSym>()
    private val funs: HashSet<FunSym> = HashSet<FunSym>()
    private val boxed: HashSet<ClassSym> = HashSet<ClassSym>()  // primitive classes
    private val globals: HashSet<GlobalSym> = HashSet<GlobalSym>()
    private val funQueue: ArrayList<FunSym> = ArrayList<FunSym>()
    private val globalQueue: ArrayList<GlobalSym> = ArrayList<GlobalSym>()

    var usesCell: Boolean = false

    fun has(c: ClassSym): Boolean = c in classes
    fun has(f: FunSym): Boolean = f in funs
    fun has(g: GlobalSym): Boolean = g in globals

    fun run() {
        if (prog.emitModule != null) {
            // One module of a separate compilation: every declaration is a
            // root.
            for (g in prog.globals) if (prog.emits(g.loc.fileId)) mark(g)
            for (c in prog.classes) {
                if (c.isInstance() || !prog.emits(c.fileId)) continue
                mark(c)
                val ct = c.ctor
                if (ct != null) mark(ct)
                for (m in c.methods) mark(m)
                for (m in c.ctorFuns) mark(m)
            }
            // Functions, and generic methods' definitions (not in `methods`).
            for (fn in prog.funs) {
                val own = fn.owner
                if (fn.isInstance || !prog.emits(fn.fileId)) continue
                if (own == null || !own.isInstance()) mark(fn)
            }
            for (c in prog.primitiveClassList) if (prog.emits(c.fileId)) markPrimitiveBox(c)
        }
        for (g in prog.globals) {
            if (prog.emitModule == null && !prog.isStdlib(g.loc.fileId)) mark(g)
        }
        for (c in prog.classes) {
            if (prog.emitModule == null && !prog.isStdlib(c.fileId)) {
                mark(c)
                val ct = c.ctor
                if (ct != null) mark(ct)
                for (m in c.methods) mark(m)
                for (m in c.ctorFuns) mark(m)
            }
        }
        for (fn in prog.funs) {
            if (prog.emitModule == null && fn.owner == null && !prog.isStdlib(fn.fileId)) mark(fn)
        }
        drain()
    }

    private fun drain() {
        while (!funQueue.isEmpty() || !globalQueue.isEmpty()) {
            while (!globalQueue.isEmpty()) {
                val g = globalQueue.pop()
                mark(g.type)
                val gd = g.decl
                if (gd != null) walk(gd.init)
            }
            while (!funQueue.isEmpty()) {
                val fn = funQueue.pop()
                mark(fn.ret)
                for (p in fn.params) mark(p.type)
                val errs = fn.errorSig()
                if (errs != null) {  // `err` registers are `ref<Error>`
                    mark(prog.errorClass!!)
                    mark(errs.declared)
                }
                val own = fn.owner
                if (own != null) mark(own)
                if (fn.isCtor) {
                    val o = own!!
                    for (e in o.decl.enumEntries) for (a in e.args) walk(a)
                    for (m in o.decl.members) {
                        val pd = m.prop
                        val init = if (pd != null) pd.init else null
                        if (init != null) walk(init)
                        if (m.kind == ClassMemberKind.Init) walk(m.initBlock!!)
                    }
                    for (t in o.allInterfaces) {  // the traits it takes on: their arguments and what they run
                        if (o.isDelegated(t)) continue  // its delegate does
                        val targs = o.traitArgs[t]
                        if (targs != null) for (a in targs) walk(a)
                        val tf = t.traitFields
                        if (tf != null) mark(tf)
                        val ti = t.traitInit
                        if (ti != null) mark(ti)
                    }
                } else if (fn.traitRole != 0) {
                    for (m in own!!.decl.members) {
                        val pd = m.prop
                        val init = if (pd != null) pd.init else null
                        if (init != null) walk(init)
                        if (m.kind == ClassMemberKind.Init) walk(m.initBlock!!)
                    }
                } else if (!fn.isExternal && !fn.isAbstract) {
                    val decl = fn.decl
                    val body = if (decl != null) decl.body else null
                    if (body != null) walk(body)
                }
            }
        }
    }

    private fun markEquality(q: Equality?) {
        if (q == null) return
        val fn = q.fn ?: prog.anyEqualsFn!!
        if (!fn.isAbstract) mark(fn)
    }

    // A class of std that code makes without naming it.
    private fun markThrown(c: ClassSym?) {
        if (c == null) return
        mark(c)
        val ct = c.ctor
        if (ct != null) mark(ct)
    }

    // What the runtime makes for a fault, where something could catch it.
    private fun markFaultClasses() {
        for (c in prog.faultClasses) markThrown(c)
    }

    // `call.t Any::...` names it.
    private fun markAny() {
        mark(prog.anyClass!!)
    }

    private fun mark(c: ClassSym) {
        if (!classes.add(c)) return
        // The initializer of an object or enum runs on first access.
        if (c.isImmortal()) mark(c.ctor!!)
        if (c.isStruct() && prog.anyClass != null) {
            // Its ValueType methods use `call.t Any::...`, and its own are
            // called by the generated equality functions.
            markAny()
            mark(prog.valueTypeClass!!)  // its box's parent
            mark(prog.types.stringT)     // `toString`
            val text = c.methodsByName["toString"]
            if (text != null) mark(text)
            val eq = c.methodsByName["__equals"]
            if (eq != null) mark(eq)
            val hash = c.methodsByName["hashCode"]
            if (hash != null) mark(hash)
        }
        if (c.isInstance()) {  // emitted as its definition
            mark(c.genericDef!!)
            for (a in c.typeArgs) mark(a)
            return
        }
        // Called by the generated equals(Any).
        val q = c.equality
        if (prog.anyClass != null && !c.isInterface && q != null) {
            mark(q.params[0].type)
            if (!q.isAbstract) mark(q)
        }
        for (iface in c.interfaces) mark(iface)
        for (iface in c.allInterfaces) mark(iface)
        for (p in c.props) mark(p.type)
        for (vs in c.vtable) {
            mark(vs.decl.ret)
            for (p in vs.decl.params) mark(p.type)
            if (!vs.impl.isAbstract) mark(vs.impl)  // an interface's: its default
        }
        if (!c.isInterface) {
            for (iface in c.allInterfaces) {
                for (ivs in iface.vtable) {
                    val imp = findIfaceImpl(c, ivs)
                    if (imp != null && !imp.isAbstract) mark(imp)
                }
            }
        }
    }

    private fun mark(f: FunSym) {
        if (!funs.add(f)) return
        if (f.synthetic) {  // generated with its struct
            mark(f.owner!!)
            return
        }
        if (f.isInstance) {  // a call of its definition
            mark(f.definition())
            val own = f.owner
            if (own != null) mark(own)
            for (a in f.ownTypeArgs) mark(a)
            return
        }
        funQueue.add(f)
    }

    // A property's class, and its accessors: a computed property of a class is read by a direct call (a trait's, by a
    // slot call that the classes that implement it are marked for).
    private fun markProp(p: PropSym) {
        mark(p.owner)
        val g = p.getter
        if (g != null && !g.isAbstract) mark(g)
        val st = p.setter
        if (st != null && !st.isAbstract) mark(st)
    }

    private fun mark(g: GlobalSym) {
        if (!globals.add(g)) return
        globalQueue.add(g)
    }

    private fun mark(tIn: SemType?) {
        val t = tIn ?: return
        when (t) {
            is ArrayType -> mark(t.elem)
            is ClassType -> {
                mark(t.cls)
                val es = t.errors
                if (es != null) for (m in es) mark(m)
            }
            is StructType -> mark(t.cls)
            is FuncType -> {
                for (p in t.params) mark(p)
                mark(t.ret)
                mark(t.errors)
            }
            is SimpleType -> {
                val sc = prog.stringClass
                if (sc != null && t.isKind(SemTypeKind.String)) mark(sc)
            }
            is RangeType, is ParamType -> {}
        }
    }

    private fun walk(s: Stmt) {
        when (s) {
            is ExprStmt -> walk(s.expr)
            is VarDeclStmt -> {
                val sym = s.sym
                if (sym != null) {
                    mark(sym.type)
                    if (sym.boxed) usesCell = true
                }
                walk(s.init)
            }
            is DestructureStmt -> {
                for (n in s.names) {
                    val sym = n.sym ?: continue
                    mark(sym.type)
                    if (sym.boxed) usesCell = true
                    mark(n.prop!!.owner)
                }
                walk(s.init)
            }
            is AssignStmt -> {
                walk(s.target)
                walk(s.value)
                val augCall = s.augCall
                if (augCall != null) walk(augCall)
                val combine = s.combine
                if (combine != null) walk(combine)
            }
            is WhileStmt -> {
                walk(s.cond)
                walk(s.body)
            }
            is DoWhileStmt -> {
                walk(s.body)
                walk(s.cond)
            }
            is ForStmt -> {
                val sym = s.sym
                if (sym != null) mark(sym.type)
                val sz = s.iterSizeFn
                if (sz != null && !sz.isAbstract) mark(sz)
                val gt = s.iterGetFn
                if (gt != null && !gt.isAbstract) mark(gt)
                val io = s.iterOwner
                if (io != null) mark(io)
                walk(s.iterable)
                walk(s.body)
            }
        }
    }

    private fun markBox(t: SemType?) {
        if (t != null && t.isPrimitiveKind()) markPrimitiveBox(prog.primitiveClasses[t.baseName()]!!)
    }

    private fun markPrimitiveBox(c: ClassSym) {
        if (!boxed.add(c)) return
        markAny()  // the box's parent
        mark(prog.types.stringT)  // `toString`
        for (m in c.methods) mark(m)
    }

    // Whether primitive class `c` needs its box.
    fun boxes(c: ClassSym): Boolean = c in boxed

    private fun markCallTarget(t: CallTarget, e: CallExpr) {
        when (t) {
            is CallOperator -> {}  // `walk` takes its `opCall` instead
            is CallDirect -> if (!t.fn.isAbstract) mark(t.fn)
            is CallBuiltin -> {
                val hf = t.hashFn
                if (hf != null && !hf.isAbstract) mark(hf)
                val ho = t.hashOwner
                if (ho != null) mark(ho)
                if (t.kind == Builtin.HashOf && e.args.size() == 1) {
                    val at = e.args[0].type
                    if (at.isParam() || (hf == null && at.isRef() && !at.isKind(SemTypeKind.Null))) markAny()
                }
                val printed = t.printed
                if (printed != null) walk(printed)
            }
            is CallLocalClosure -> {}
            is CallPropClosure -> mark(t.prop.owner)
            is CallGlobalClosure -> mark(t.global)
        }
    }

    private fun walk(e: Expr) {
        mark(e.type)
        markBox(e.unboxed)
        mark(e.adaptFrom)
        when (e) {
            is NameExpr -> {
                val g = e.global
                if (g != null) mark(g)
                val obj = e.objectRef
                if (obj != null) mark(obj)
                val p = e.prop
                if (p != null) markProp(p)
            }
            is TemplateExpr -> walk(e.concat!!)
            is TempExpr -> {}  // a register already holding an evaluated operand
            is UnaryExpr -> {
                val op = e.opCall
                if (op != null) walk(op) else walk(e.operand)
            }
            is ChainExpr -> {
                for (x in e.operands) walk(x)
                for (c in e.calls) if (c != null) walk(c)
            }
            is BinaryExpr -> {
                val op = e.opCall
                if (op != null) {
                    walk(e.lhs)
                    walk(op)
                    return
                }
                walk(e.lhs)
                walk(e.rhs)
                if (e.op == BinaryOp.Add && e.lhs.type.isKind(SemTypeKind.String)) {
                    val sp = prog.stringPlusFn
                    if (sp != null) mark(sp)
                }
                if ((e.op == BinaryOp.Eq || e.op == BinaryOp.Ne) &&
                    e.lhs.type.isKind(SemTypeKind.String) && e.rhs.type.isKind(SemTypeKind.String)) {
                    val se = prog.stringEqualsFn
                    if (se != null) mark(se)
                }
                if ((e.op == BinaryOp.Eq || e.op == BinaryOp.Ne) && e.lhs.type.isParam() && e.rhs.type.isParam())
                    markAny()
                markEquality(e.equality)
            }
            is IncDecExpr -> walk(e.target)
            is CallExpr -> {
                val t = e.target
                if (t is CallOperator) {
                    walk(t.opCall)
                    return
                }
                if (t != null) markCallTarget(t, e)
                for (a in e.args) walk(a)
            }
            is LambdaExpr -> {
                for (p in e.paramSyms) mark(p.type)
                for (c in e.captures) {
                    mark(c.type)
                    if (c.boxed) usesCell = true
                }
                walk(e.body)
            }
            is InvokeExpr -> {
                val op = e.opCall
                if (op != null) {
                    walk(op)
                    return
                }
                walk(e.target)
                for (a in e.args) walk(a)
            }
            is MemberCallExpr -> {
                val op = e.opCall
                if (op != null) {
                    walk(op)
                    return
                }
                val q = e.qualified
                if (q != null) {
                    walk(q)
                    return
                }
                if (!e.isStaticCall) walk(e.receiver)
                val fn = e.fn
                if (fn != null && !fn.isAbstract) mark(fn)
                val cp = e.prop
                if (cp != null) mark(cp.owner)
                val d = e.dispatchOwner
                if (d != null) mark(d)
                for (a in e.args) walk(a)
            }
            is TupleExpr -> {
                val call = e.ctorCall
                if (call != null) walk(call)
            }
            is ObjectLitExpr -> {
                val c = e.cls
                if (c != null) {
                    mark(c)
                    for (fi in e.fields) {
                        val x = fi.expr
                        val p = fi.prop
                        if (p != null) mark(p.owner)
                        if (x != null && fi !== e.inlineField) walk(x)
                    }
                    for (a in e.inlineArgs) walk(a)
                    for (d in e.defaultInits) walk(d)
                    for (p in e.defaultProps) mark(p.type)
                    for (t in c.allInterfaces) {
                        if (c.isDelegated(t)) continue
                        val ti = t.traitInit
                        if (ti != null) mark(ti)
                    }
                }
            }
            is MemberExpr -> {
                val q = e.qualified
                val eg = e.enumRef
                if (q != null) {
                    walk(q)
                } else if (eg != null) {
                    mark(eg.owner)
                } else {
                    walk(e.receiver)
                    val p = e.prop
                    if (p != null) markProp(p)
                }
            }
            is IndexExpr -> {
                walk(e.target)
                for (x in e.args) walk(x)
                val get = e.getCall
                if (get != null) walk(get)
                val set = e.setCall
                if (set != null) walk(set)
            }
            is NotNullExpr -> walk(e.operand)
            is ElvisExpr -> {
                walk(e.lhs)
                walk(e.rhs)
            }
            is IsExpr -> {
                walk(e.operand)
                mark(e.targetType)
                markBox(e.targetType)
            }
            is CastExpr -> {
                walk(e.operand)
                mark(e.targetType)
                markBox(e.targetType)
            }
            is RangeExpr -> {
                walk(e.start)
                walk(e.end)
                val st = e.step
                if (st != null) walk(st)
            }
            is IfExpr -> {
                walk(e.cond)
                walk(e.thenBranch)
                val eb = e.elseBranch
                if (eb != null) walk(eb)
            }
            is WhenExpr -> {
                var st: SemType? = null
                val sub = e.subject
                if (sub != null) {
                    walk(sub)
                    st = sub.type
                }
                val sv = e.subjectVar
                if (sv != null) {
                    walk(sv)
                    val vs = sv.sym
                    if (vs != null) st = vs.type
                }
                if (st != null && st.isKind(SemTypeKind.String)) {
                    val se = prog.stringEqualsFn
                    if (se != null) mark(se)
                }
                if (st != null && st.isParam()) markAny()  // value conditions use `call.t Any::equals`
                for (br in e.branches) {
                    for (c in br.conds) {
                        if (c.kind == WhenCondKind.Is || c.kind == WhenCondKind.NotIs) {
                            mark(c.resolvedType)
                        } else {
                            val ce = c.expr
                            val contains = c.opCall
                            if (contains != null) walk(contains)
                            else if (ce != null) walk(ce)
                        }
                        markEquality(c.equality)
                    }
                    walk(br.body)
                }
            }
            is BlockExpr -> for (s in e.stmts) walk(s)
            is ThrowExpr -> walk(e.value)
            is TryBlockExpr -> {
                markFaultClasses()
                walk(e.body)
                for (clause in e.catches) {
                    mark(clause.sym!!.type)
                    walk(clause.body)
                }
            }
            is TryExpr -> {
                mark(prog.errorClass!!)
                if (e.kind == TryKind.OrTrap) markThrown(prog.unhandledErrorClass)
                walk(e.operand)
                val ex = e.exSym
                if (ex != null) mark(ex.type)
                val h = e.handler
                if (h != null) walk(h)
            }
            is ReturnExpr -> {
                val rv = e.value
                if (rv != null) walk(rv)
            }
            // Leaves: the type marked above is all they use. (No catch-all: a new Expr kind must be listed.)
            is IntLitExpr, is DoubleLitExpr, is BoolLitExpr, is StringLitExpr, is CharLitExpr, is NullLitExpr -> {}
            is ThisExpr -> {}
            is BreakExpr, is ContinueExpr -> {}
            // Never lowered: only the receiver of a `constructor fun` call, which the checker resolves.
            is TypeRefExpr -> {}
        }
    }
}
