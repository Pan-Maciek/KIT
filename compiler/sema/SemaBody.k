// Semantic analysis of function bodies and initializers.

private val kMaxInferDepth = 64

private fun conversionBuiltin(n: String): Builtin? = when (n) {
    "toByte" -> Builtin.ToByte
    "toUByte" -> Builtin.ToUByte
    "toShort" -> Builtin.ToShort
    "toUShort" -> Builtin.ToUShort
    "toInt" -> Builtin.ToInt
    "toUInt" -> Builtin.ToUInt
    "toLong" -> Builtin.ToLong
    "toULong" -> Builtin.ToULong
    "toDouble" -> Builtin.ToDouble
    else -> null
}

private fun isPlainIntLit(e: Expr): Boolean = e is IntLitExpr && !e.longSuffix

private type AssignTarget = (v: VarSym?, type: SemType?)

// The hidden class of `t` if it is a tuple type (nullable or not).
internal fun tupleClass(t: SemType?): ClassSym? =
    if (t is ClassType && t.cls.decl.tuple != null) t.cls else null

// Checks the code of function bodies and initializers: statements, expressions,
// calls and smart casts. Declarations, types and generics are Checker's.
class BodyChecker(val checker: Checker) {
    private val prog: Program = checker.prog
    private val tc: TypeContext = checker.prog.types
    private val overloads: OverloadResolution = OverloadResolution(checker)
    private val genericCall: GenericCall = GenericCall(checker, overloads, GenericTypeInference(checker))
    private val binaryRules: BinaryOpTypeRules = BinaryOpTypeRules(checker)
    private val overloadReturns: OverloadReturnCheck = OverloadReturnCheck(checker, overloads)
    private var cur: FnState? = null  // null outside function bodies and initializers
    private var inferDepth: Int = 0
    private var allowIntToDouble: Boolean = false

    private fun error(loc: SourceLoc, msg: String) {
        checker.error(loc, msg)
    }

    // The function being checked; only for code that runs inside one.
    private fun fnState(): FnState = cur!!

    private fun curClass(): ClassSym? {
        val st = cur ?: return null
        val fn = st.fn ?: return null
        return fn.owner
    }

    private fun checkMemberAccess(owner: ClassSym, isPrivate: Boolean, name: String, loc: SourceLoc) {
        if (!isPrivate) {
            val dm = prog.moduleOf(owner.fileId)
            if (dm != prog.moduleOf(loc.file) && checker.packageScope.internalMembers.contains((owner.decl.name, name))) {
                error(loc, "cannot access '$name': it is internal in module '${prog.moduleNames[dm]}'")
            }
            return
        }
        val cc = curClass()
        if (cc === owner) return
        if (cc != null && owner.genericTemplate != null && cc.genericTemplate === owner.genericTemplate) return
        error(loc, "cannot access '$name': it is private in '${owner.prettyName()}'")
    }

    // --- Bodies and initializers ---

    fun checkEnumEntries() {
        for (c in prog.classes) {
            if (!c.isEnum) continue
            val ctor = c.ctor!!
            for (entry in c.decl.enumEntries) {
                val st = FnState(null)
                val saved = cur
                cur = st
                pushScope()
                checkArgsList(entry.loc, entry.args, ctor.params, c.name, c.type)
                popScope()
                cur = saved
            }
        }
    }

    fun checkGlobal(g: GlobalSym) {
        g.state = CheckState.InProgress
        val savedSuppress = checker.suppress
        checker.suppress = 0
        val savedEnv = checker.typeEnv
        checker.typeEnv = HashMap<String, SemType>()
        val st = FnState(null)
        st.globalInitialized = g.index
        val saved = cur
        cur = st
        pushScope()
        val gd = g.decl!!
        val declared = if (gd.typeNode != null) g.type else null
        val t = checkExpr(gd.init, declared)
        if (declared != null) {
            require(gd.init, declared)
        } else {
            var inf = inferDeclType(t, gd.loc, "the type of property", gd.name)
            if (inf.isUnit() || inf.isNothing()) {
                if (inf.isUnit()) error(gd.loc, "properties of type Unit are not supported")
                inf = tc.errorT
            }
            g.type = inf
        }
        val final = g.type
        popScope()
        cur = saved
        checker.typeEnv = savedEnv
        checker.suppress = savedSuppress
        g.state = CheckState.Done
    }

    fun ensureType(g: GlobalSym, loc: SourceLoc): SemType {
        val gt = g.type
        if (gt != null) return gt
        if (g.state == CheckState.Pending && inferDepth < kMaxInferDepth) {
            inferDepth++
            val saved = allowIntToDouble
            allowIntToDouble = false
            checkGlobal(g)
            allowIntToDouble = saved
            inferDepth--
        }
        val gt2 = g.type
        if (gt2 != null) return gt2
        error(loc, "cannot infer the type of property '${g.name}'")
        return tc.errorT
    }

    fun checkFunction(fn: FunSym) {
        fn.state = CheckState.InProgress
        val savedSuppress = checker.suppress
        checker.suppress = 0
        val savedEnv = checker.typeEnv
        val own = fn.owner
        checker.typeEnv = if (!fn.typeEnv.isEmpty()) fn.typeEnv else if (own != null) own.typeEnv else HashMap<String, SemType>()
        val st = FnState(fn)
        val saved = cur
        cur = st
        pushScope()
        if (fn.isCtor) {
            val declParams = fn.owner!!.decl.params
            for (i in 0 until fn.params.size()) {
                if (declParams[i].kind == CtorParamKind.Plain) {
                    val sc = st.scopes.last()
                    if (!sc.containsKey(fn.params[i].name)) sc[fn.params[i].name] = fn.params[i]
                }
            }
            checkCtorBody(fn)
        } else {
            for (p in fn.params) declareLocal(p)
            val decl = fn.decl!!
            if (decl.exprBody) {
                val b = decl.body!!
                val t = checkExpr(b, fn.ret)
                val r = fn.ret
                if (r == null) fn.ret = inferDeclType(t, decl.loc, "the return type of", fn.name)
                else require(b, r)
            } else {
                val body = decl.body as BlockExpr
                val t = checkBlock(body, null, false, true)
                val r = fn.ret!!
                if (!r.isUnit() && !r.isError() && !t.isNothing()) {
                    error(body.rbrace, "missing 'return' in function '${fn.name}' with return type ${r.name()}")
                }
            }
        }
        popScope()
        cur = saved
        checker.typeEnv = savedEnv
        checker.suppress = savedSuppress
        fn.state = CheckState.Done
    }

    private fun inferDeclType(t: SemType, loc: SourceLoc, what: String, name: String): SemType {
        if (t.isKind(SemTypeKind.Range)) return tc.errorT
        if (t.isKind(SemTypeKind.Null)) {
            error(loc, "cannot infer $what '$name' from 'null'")
            return tc.errorT
        }
        return t
    }

    private fun checkCtorBody(fn: FunSym) {
        val c = fn.owner!!
        val par = c.parent
        val sargs = c.superArgs
        if (par != null && sargs != null) {
            val st = FnState(null)
            val saved = cur
            cur = st
            pushScope()
            val sc = st.scopes.last()
            for (p in fn.params) if (!sc.containsKey(p.name)) sc[p.name] = p
            checkArgsList(c.decl.loc, sargs, par.ctor!!.params, par.prettyName(), par.type)
            popScope()
            cur = saved
        }
        var initialized = 0
        while (initialized < c.props.size() && c.props[initialized].decl == null) initialized++
        fnState().ctorInitialized = initialized
        for (m in c.decl.members) {
            if (m.kind == ClassMemberKind.Property) {
                val pd = m.prop!!
                var prop: PropSym? = null
                for (p in c.props) if (p.decl === pd) prop = p
                val ps = prop!!
                val init = pd.init
                if (init != null) {
                    val declared = if (pd.typeNode != null) ps.type else null
                    val t = checkExpr(init, declared)
                    if (declared != null) {
                        require(init, declared)
                    } else {
                        var inf = inferDeclType(t, pd.loc, "the type of property", pd.name)
                        if (inf.isUnit() || inf.isNothing()) {
                            if (inf.isUnit()) error(pd.loc, "properties of type Unit are not supported")
                            inf = tc.errorT
                        }
                        ps.type = inf
                    }
                }
                fnState().ctorInitialized = ps.index + 1
            } else if (m.kind == ClassMemberKind.Init) {
                checkBlock(m.initBlock!!, null, false, true)
            }
        }
        for (p in c.props) if (p.type == null) p.type = tc.errorT
    }

    // --- Scopes ---

    private fun pushScope() {
        fnState().scopes.add(HashMap<String, VarSym>())
    }

    private fun popScope() {
        fnState().scopes.pop()
    }

    private fun declareLocal(v: VarSym) {
        val sc = fnState().scopes[fnState().scopes.size() - 1]
        if (sc.containsKey(v.name)) error(v.loc, "conflicting declarations: '${v.name}' is already declared in " +
            "this scope")
        else sc[v.name] = v
    }

    private fun recordCapture(v: VarSym, ownerState: FnState) {
        var s = cur
        while (s != null && s !== ownerState) {
            val lam = s.lambda
            if (lam != null) {
                var seen = false
                for (c in lam.captures) {
                    if (c === v) {
                        seen = true
                        break
                    }
                }
                if (!seen) {
                    lam.captures.add(v)
                    // A byref cannot be stored in a closure.
                    if (v.type.isStruct() && (v.isRef || v.name == "this")) error(v.loc,
                        "a lambda cannot capture '${v.name}': it refers to a struct stored elsewhere (copy it to a local)")
                }
            }
            s = s.parent
        }
        if (!v.isVal) {
            v.boxed = true
            var f = cur
            while (f != null) {
                f.facts.erase(v)
                if (f === ownerState) break
                f = f.parent
            }
        }
    }

    private fun captureThis() {
        var st = cur
        if (st == null || st.lambda == null) return
        val fn = st.fn ?: return
        val tv = fn.thisVar ?: return
        while (st != null && st.lambda != null) st = st.parent
        if (st != null) recordCapture(tv, st)
    }

    private fun enclosesLoop(): Boolean {
        var s = fnState().parent
        while (s != null) {
            if (!s.loops.isEmpty()) return true
            s = s.parent
        }
        return false
    }

    private fun peekLocal(name: String): VarSym? {
        var st = cur
        while (st != null) {
            var i = st.scopes.size() - 1
            while (i >= 0) {
                val found = st.scopes[i][name]
                if (found != null) return found
                i--
            }
            st = st.parent
        }
        return null
    }

    private fun lookupLocal(name: String): VarSym? {
        var st = cur
        while (st != null) {
            var i = st.scopes.size() - 1
            while (i >= 0) {
                val found = st.scopes[i][name]
                if (found != null) {
                    if (st !== cur) recordCapture(found, st)
                    return found
                }
                i--
            }
            st = st.parent
        }
        return null
    }

    // --- Helpers ---

    private fun require(e: Expr, want: SemType): Boolean {
        val t = e.type
        if (checker.assignable(t, want) || retarget(e, want)) return true
        if (checker.boxes(t, want)) {  // boxed where it is lowered
            e.unboxed = t
            e.type = if (t.nullable) want else tc.nonNull(want)
            return true
        }
        if (t.isKind(SemTypeKind.Null)) error(startOf(e), "null cannot be a value of the non-null type " +
            "${want.name()}")
        else error(startOf(e), "type mismatch: expected ${want.name()}, found ${t.name()}")
        return false
    }

    // Gives an unnamed tuple literal that was checked without an expected type
    // (as a generic argument) the named type `want`, if its elements fit.
    private fun retarget(e: Expr, want: SemType): Boolean {
        if (e !is TupleExpr || !e.names.isEmpty() || tupleClass(e.type) == null) return false
        val wc = tupleClass(want) ?: return false
        return buildTupleIfFits(e, wc)
    }

    private fun buildTupleIfFits(e: TupleExpr, c: ClassSym): Boolean {
        for (i in 0 until e.elems.size()) {
            if (c.typeArgs.size() != e.elems.size()) return false
            val x = e.elems[i]
            if (!checker.assignable(x.type, c.typeArgs[i]) && !retarget(x, c.typeArgs[i])) return false
        }
        buildTuple(e, c)
        return true
    }

    private fun buildTuple(e: TupleExpr, c: ClassSym) {
        val call = CallExpr(e.loc, c.decl.name, ArrayList<TypeNode>(), e.elems)
        call.fn = c.ctor
        call.type = c.type
        call.mutates = e.mutates
        e.ctorCall = call
        e.type = c.type
    }

    // A tuple takes its type from `expected` if that is a tuple of its size
    // (and names, if it has any), else from its elements.
    private fun checkTuple(e: TupleExpr, expected: SemType?): SemType {
        var want = tupleClass(expected)
        if (want != null) {
            val shape = want.decl.tuple!!
            if (shape.fields.size() != e.elems.size() ||
                (!e.names.isEmpty() && (!shape.named || shape.fields != e.names))) want = null
        }
        val types = ArrayList<SemType>()
        for (i in 0 until e.elems.size()) {
            val x = e.elems[i]
            types.add(checkExpr(x, if (want != null) want.typeArgs[i] else null))
            if (x.mutates) e.mutates = true
        }
        for (t in types) if (t.isError()) return tc.errorT
        for (t in types) if (t.isNothing()) return tc.nothingT
        if (want != null && buildTupleIfFits(e, want)) return want.type
        for (i in 0 until types.size()) {
            if (types[i].isKind(SemTypeKind.Null)) {
                error(startOf(e.elems[i]), "cannot infer the type of 'null' here; declare the tuple's type")
                return tc.errorT
            }
            if (!types[i].hasValue()) {
                error(startOf(e.elems[i]), "a tuple cannot hold a value of type ${types[i].name()}")
                return tc.errorT
            }
        }
        val named = !e.names.isEmpty()
        val fields = ArrayList<String>()
        if (named) fields.addAll(e.names)
        else for (i in 0 until e.elems.size()) fields.add("_$i")
        val tpl = checker.topLevel.genericClasses[tupleClassName(fields, named)]!!
        val c = checker.instantiateClass(tpl, types, e.loc) ?: return tc.errorT
        buildTuple(e, c)
        return c.type
    }

    private fun checkDestructure(s: DestructureStmt) {
        val t = checkExpr(s.init)
        var c = tupleClass(t)
        if (c != null && t.nullable) {
            error(startOf(s.init), "cannot destructure a value of the nullable type ${t.name()}")
            c = null
        } else if (c == null && !t.isError() && !t.isNothing()) {
            error(startOf(s.init), "only tuples can be destructured, found ${t.name()}")
        }
        if (c != null && c.typeArgs.size() != s.names.size()) {
            error(s.loc, "${t.name()} has ${c.typeArgs.size()} fields, but ${s.names.size()} names are declared")
            c = null
        }
        for (i in 0 until s.names.size()) {
            val n = s.names[i]
            if (n.name == "_") continue
            var type = tc.errorT
            if (c != null) {
                val prop = checker.findProp(c, c.decl.tuple!!.fields[i])!!
                n.prop = prop
                type = ensureType(prop, n.loc)
            }
            val sym = checker.newVar(n.name, type, s.isVal, n.loc)
            n.sym = sym
            declareLocal(sym)
        }
    }

    private fun checkCond(e: Expr) {
        checkExpr(e, tc.boolT)
        require(e, tc.boolT)
    }

    private fun localOf(e: Expr): VarSym? = if (e is NameExpr) e.sym else null

    private fun checkCondFlow(e: Expr): Flow {
        if (e is UnaryExpr && e.op == UnaryOp.Not) {
            val fl = checkCondFlow(e.operand)
            e.mutates = e.operand.mutates
            e.type = checkNotType(e)
            return (fl.f, fl.t)
        }
        if (e is BinaryExpr && (e.op == BinaryOp.AndAnd || e.op == BinaryOp.OrOr)) {
            val isAnd = e.op == BinaryOp.AndAnd
            val l = checkCondFlow(e.lhs)
            require(e.lhs, tc.boolT)
            fnState().facts = if (isAnd) l.t.copy() else l.f.copy()
            val r = checkCondFlow(e.rhs)
            require(e.rhs, tc.boolT)
            e.mutates = e.lhs.mutates || e.rhs.mutates
            e.type = logicType(e)
            return if (isAnd) (r.t, checker.intersectFacts(l.f, r.f))
                   else (checker.intersectFacts(l.t, r.t), r.f)
        }
        checkCond(e)
        val ft = fnState().facts.copy()
        val ff = fnState().facts.copy()
        if (e is BinaryExpr && isEquality(e.op)) {
            var other: Expr? = null
            if (e.rhs is NullLitExpr) other = e.lhs
            else if (e.lhs is NullLitExpr) other = e.rhs
            val v = if (other != null) localOf(other) else null
            if (v != null) {
                val eq = e.op == BinaryOp.Eq || e.op == BinaryOp.Identical
                checker.narrowNonNull(if (eq) ff else ft, v)
            }
        } else if (e is IsExpr) {
            val v = localOf(e.operand)
            val tt = e.targetType
            if (v != null && tt != null && !tt.isError() && !tt.nullable) {
                checker.narrowFact(if (e.negated) ff else ft, v, tt)
            }
        }
        return (ft, ff)
    }

    private fun checkNotType(u: UnaryExpr): SemType {
        val t = u.operand.type
        if (t.isError()) return tc.errorT
        if (t.isNothing()) return tc.nothingT
        if (!t.isKind(SemTypeKind.Boolean)) {
            error(u.loc, "operator '!' cannot be applied to ${t.name()}")
            return tc.errorT
        }
        return t
    }

    private fun logicType(b: BinaryExpr): SemType {
        val lt = b.lhs.type
        val rt = b.rhs.type
        if (lt.isError()) return tc.errorT
        if (lt.isNothing()) return tc.nothingT
        if (rt.isError()) return tc.errorT
        return tc.boolT
    }

    private fun checkLiteralOperand(e: Expr, other: SemType?): SemType {
        if (isPlainIntLit(e) && other != null && other.isKind(SemTypeKind.Double)) {
            allowIntToDouble = true
            val t = checkExpr(e, other)
            allowIntToDouble = false
            return t
        }
        val hint = if (other != null && (other.isNumeric() || other.isNarrowInt() ||
            (e is TupleExpr && tupleClass(other) != null))) other else null
        return checkExpr(e, hint)
    }

    private fun checkOperands(lhs: Expr, rhs: Expr): (lhs: SemType, rhs: SemType) {
        if (isPlainIntLit(lhs) && !isPlainIntLit(rhs)) {
            val rt = checkExpr(rhs)
            val lt = checkLiteralOperand(lhs, rt)
            return (lt, rt)
        }
        if (lhs is TupleExpr && rhs !is TupleExpr) {
            val rt = checkExpr(rhs)
            return (checkLiteralOperand(lhs, rt), rt)
        }
        val lt = checkExpr(lhs)
        val rt = checkLiteralOperand(rhs, lt)
        return (lt, rt)
    }

    private fun unify(a: SemType, b: SemType, loc: SourceLoc, what: String): SemType {
        val j = checker.join(a, b)
        if (j != null) {
            return j
        }
        error(loc, "incompatible types in $what branches: ${a.name()} and ${b.name()}")
        return tc.errorT
    }

    private fun nullableReceiverError(loc: SourceLoc, t: SemType) {
        error(loc, "only safe (?.) or non-null asserted (!!.) calls are allowed on a nullable receiver of type " +
            "${t.name()}")
    }

    // --- Expressions ---

    private fun checkExpr(e: Expr): SemType = checkExpr(e, null, true)

    private fun checkExpr(e: Expr, expected: SemType?): SemType = checkExpr(e, expected, true)

    private fun checkExpr(e: Expr, expected: SemType?, used: Boolean): SemType {
        e.unboxed = null
        val t = checkInner(e, expected, used)
        e.type = t
        return t
    }

    private fun checkInner(e: Expr, expected: SemType?, used: Boolean): SemType = when (e) {
        is IntLitExpr -> checkIntLit(e, expected)
        is DoubleLitExpr -> tc.doubleT
        is BoolLitExpr -> tc.boolT
        is StringLitExpr -> tc.stringT
        is CharLitExpr -> tc.charT
        is NullLitExpr -> tc.nullT
        is TemplateExpr -> checkTemplate(e)
        is ThisExpr -> {
            val fn = fnState().fn
            val tv = if (fn != null) fn.thisVar else null
            if (tv == null) {
                error(e.loc, "'this' is not defined in this context")
                tc.errorT
            } else {
                captureThis()
                e.sym = tv
                tv.type
            }
        }
        is SuperExpr -> {
            error(e.loc, "'super' can only be used to call a superclass method")
            tc.errorT
        }
        is LambdaExpr -> checkLambda(e, expected)
        is InvokeExpr -> checkInvoke(e)
        is NameExpr -> checkName(e)
        is UnaryExpr -> checkUnary(e, expected)
        is BinaryExpr -> checkBinary(e)
        is IncDecExpr -> checkIncDec(e)
        is CallExpr -> checkCall(e, expected)
        is MemberCallExpr -> checkMemberCall(e, expected)
        is MemberExpr -> checkMember(e)
        is TupleExpr -> checkTuple(e, expected)
        is IndexExpr -> checkIndex(e)
        is NotNullExpr -> checkNotNull(e, expected)
        is ElvisExpr -> checkElvis(e, expected)
        is IsExpr -> checkIs(e)
        is CastExpr -> checkCast(e)
        is RangeExpr -> {
            checkRange(e, true)
            error(e.loc, "ranges can only be used in 'for' loops and 'in' checks")
            tc.errorT
        }
        is IfExpr -> checkIf(e, expected, used)
        is WhenExpr -> checkWhen(e, expected, used)
        is BlockExpr -> checkBlock(e, expected, used, true)
        is ReturnExpr -> checkReturn(e)
        is BreakExpr -> {
            val st = fnState()
            if (st.loops.isEmpty()) {
                if (enclosesLoop()) error(e.loc, "'break' cannot cross a lambda boundary")
                else error(e.loc, "'break' is not allowed outside a loop")
            } else {
                st.loops.last().hasBreak = true
            }
            tc.nothingT
        }
        is ContinueExpr -> {
            val st = fnState()
            if (st.loops.isEmpty()) {
                if (enclosesLoop()) error(e.loc, "'continue' cannot cross a lambda boundary")
                else error(e.loc, "'continue' is not allowed outside a loop")
            } else {
                st.loops.last().hasContinue = true
            }
            tc.nothingT
        }
    }

    private fun checkIntLit(lit: IntLitExpr, nullableExpected: SemType?): SemType {
        val mag = lit.magnitude
        val expected = if (nullableExpected != null) tc.nonNull(nullableExpected) else null
        val limit32 = if (lit.negative) 2147483648L else 2147483647L
        val limit64 = if (lit.negative) -9223372036854775807L - 1L else 9223372036854775807L
        if (lit.unsignedSuffix) {
            if (lit.negative) {
                error(lit.loc, "unary operator cannot be applied to an unsigned literal")
                return tc.errorT
            }
            if (lit.longSuffix) return tc.ulongT
            if (expected != null && !expected.nullable && expected.isUnsigned()) return sizedIntLit(lit, expected)
            return if (mag.toULong() > 4294967295uL) tc.ulongT else tc.uintT
        }
        if (lit.longSuffix) {
            if (mag.toULong() > limit64.toULong()) {
                error(lit.loc, "integer literal ${intLitText(lit)} is out of range for Long")
                return tc.errorT
            }
            return tc.longT
        }
        if (expected != null && expected.isKind(SemTypeKind.Double) && allowIntToDouble) return tc.doubleT
        if (expected != null && !expected.nullable && (expected.isNarrowInt() || expected.isUnsigned()))
            return sizedIntLit(lit, expected)
        val wantLong = expected != null && expected.isKind(SemTypeKind.Long)
        val wantInt = expected != null && expected.isKind(SemTypeKind.Int)
        if (!wantLong && mag.toULong() <= limit32.toULong()) return tc.intT
        if (wantInt) {
            error(lit.loc, "integer literal ${intLitText(lit)} is out of range for Int")
            return tc.errorT
        }
        if (mag.toULong() > limit64.toULong()) {
            error(lit.loc, "integer literal ${intLitText(lit)} is out of range for Long")
            return tc.errorT
        }
        return tc.longT
    }

    // A literal where a narrow or unsigned integer type is expected.
    private fun sizedIntLit(lit: IntLitExpr, expected: SemType): SemType {
        // The largest magnitude, as an unsigned value, of each sign.
        val max = when (expected.kind) {
            SemTypeKind.Byte -> if (lit.negative) 128L else 127L
            SemTypeKind.Short -> if (lit.negative) 32768L else 32767L
            SemTypeKind.UByte -> if (lit.negative) 0L else 255L
            SemTypeKind.UShort -> if (lit.negative) 0L else 65535L
            SemTypeKind.UInt -> if (lit.negative) 0L else 4294967295L
            else -> if (lit.negative) 0L else -1L
        }
        if (lit.magnitude.toULong() > max.toULong()) {
            error(lit.loc, "integer literal ${intLitText(lit)} is out of range for ${expected.name()}")
            return tc.errorT
        }
        return expected
    }

    private fun checkInitialized(p: PropSym, loc: SourceLoc) {
        val fn = fnState().fn
        if (p.isLateinit()) return  // checked at run time
        if (fn != null && fn.isCtor && p.owner === fn.owner && p.index >= fnState().ctorInitialized) {
            error(loc, "property '${p.name}' must be initialized before it is used")
        }
    }

    private fun checkInitialized(g: GlobalSym, loc: SourceLoc) {
        // Globals are initialized lazily per file: only a later property of
        // the same file is certainly unset here (other files run their own
        // initializer on first use; a cycle is a runtime error).
        if (fnState().fn == null && g.enumOwner == null && g.loc.file == loc.file && g.index >= fnState().globalInitialized) {
            error(loc, "property '${g.name}' must be initialized before it is used")
        }
    }

    fun ensureType(p: PropSym, loc: SourceLoc): SemType {
        val pt = p.type
        if (pt != null) return pt
        if (p.owner.isInstance()) {
            val dp = p.owner.genericDef!!.propsByName[p.name] ?: return tc.errorT
            val t = checker.substFor(p.owner, ensureType(dp, loc), loc)
            p.type = t
            return t
        }
        val ctor = p.owner.ctor!!
        if (ctor.state == CheckState.Pending && inferDepth < kMaxInferDepth) {
            inferDepth++
            val saved = allowIntToDouble
            allowIntToDouble = false
            checkFunction(ctor)
            allowIntToDouble = saved
            inferDepth--
        }
        val pt2 = p.type
        if (pt2 != null) return pt2
        error(loc, "cannot infer the type of property '${p.name}'")
        return tc.errorT
    }

    private fun checkName(n: NameExpr): SemType {
        val v = lookupLocal(n.name)
        if (v != null) {
            n.sym = v
            val narrowed = fnState().facts.find(v)
            return if (narrowed != null) narrowed else v.type
        }
        val cc = curClass()
        if (cc != null) {
            val prop = checker.findProp(cc, n.name)
            if (prop != null) {
                captureThis()
                n.prop = prop
                checkMemberAccess(prop.owner, prop.isPrivate, prop.name, n.loc)
                checkInitialized(prop, n.loc)
                return ensureType(prop, n.loc)
            }
        }
        val nKey = checker.topKey(n.name, n.loc)
        val g = checker.topLevel.globals[nKey]
        if (g != null) {
            n.global = g
            checker.checkTopAccess(g.loc.file, g.isPrivate, g.name, n.loc)
            checkInitialized(g, n.loc)
            return ensureType(g, n.loc)
        }
        val cc2 = curClass()
        val ct = checker.topLevel.classes[nKey]
        val gct = checker.topLevel.genericClasses[nKey]
        if (checker.topLevel.funs.containsKey(nKey) || checker.topLevel.genericFuns.containsKey(nKey) ||
            (cc2 != null && (checker.findMethod(cc2, n.name) != null || cc2.genericMethods.containsKey(n.name)))) {
            error(n.loc, "function '${n.name}' cannot be used as a value (call it with '()')")
        } else if (ct != null) {
            if (ct.isEnum)
                error(n.loc, "enum class '${n.name}' cannot be used as a value (access an entry like " +
                    "'${n.name}.Entry')")
            else if (ct.isInterface)
                error(n.loc, "interface '${n.name}' cannot be used as a value")
            else
                error(n.loc, "class '${n.name}' cannot be used as a value (call its constructor with '()')")
        } else if (gct != null) {
            if (gct.isInterface)
                error(n.loc, "interface '${n.name}' cannot be used as a value")
            else
                error(n.loc, "class '${n.name}' cannot be used as a value (call its constructor with '()')")
        } else {
            error(n.loc, "unresolved reference '${n.name}'")
        }
        return tc.errorT
    }

    private fun checkUnary(u: UnaryExpr, expected: SemType?): SemType {
        if (u.op == UnaryOp.Not) {
            checkExpr(u.operand, tc.boolT)
            u.mutates = u.operand.mutates
            return checkNotType(u)
        }
        val t = checkExpr(u.operand, expected)
        u.mutates = u.operand.mutates
        if (t.isError()) return tc.errorT
        if (t.isNothing()) return tc.nothingT
        if (!t.isNumeric() || (u.op == UnaryOp.Neg && t.isUnsigned())) {
            error(u.loc, "unary operator cannot be applied to ${t.name()}")
            return tc.errorT
        }
        return t
    }

    private fun checkBinary(b: BinaryExpr): SemType {
        if (b.op == BinaryOp.AndAnd || b.op == BinaryOp.OrOr) {
            val fl = checkCondFlow(b)
            fnState().facts = checker.intersectFacts(fl.t, fl.f)
            return b.type
        }
        if (b.op == BinaryOp.In || b.op == BinaryOp.NotIn) {
            val r = b.rhs
            if (r !is RangeExpr) {
                checkExpr(b.lhs)
                checkExpr(b.rhs)
                error(startOf(b.rhs), "the right side of '${binOpText(b.op)}' must be a range")
                return tc.errorT
            }
            val lt = checkExpr(b.lhs)
            val elem = checkRange(r, false)
            b.mutates = b.lhs.mutates || b.rhs.mutates
            val p = binaryRules.poisonedPair(lt, elem)
            if (p != null) return p
            if (lt !== elem) {
                error(b.loc, "operator '${binOpText(b.op)}' cannot be applied to ${lt.name()} and " +
                    "${r.type.name()}")
                return tc.errorT
            }
            return tc.boolT
        }

        val (lt, rt) = checkOperands(b.lhs, b.rhs)
        b.mutates = b.lhs.mutates || b.rhs.mutates
        return binaryRules.resultType(b, lt, rt)
    }


    // --- String templates ---

    private fun checkTemplate(e: TemplateExpr): SemType {
        var concat: Expr? = null
        var bad = false
        for (p in e.parts) {
            checkExpr(p)
            if (p.mutates) e.mutates = true
            val s = templateString(p, "used in a string template")
            if (s == null) {
                bad = true
                continue
            }
            val lhs = concat
            if (lhs == null) {
                concat = s
            } else {
                val add = BinaryExpr(s.loc, BinaryOp.Add, lhs, s)
                add.type = if (lhs.type.isNothing() || s.type.isNothing()) tc.nothingT else tc.stringT
                add.mutates = lhs.mutates || s.mutates
                concat = add
            }
        }
        if (bad || concat == null) return tc.errorT
        e.concat = concat
        return concat.type
    }

    // The checked template part `p` as a String expression ("null" if null),
    // or null (after reporting) if its type has no string form.
    private fun templateString(p: Expr, use: String): Expr? {
        val t = p.type
        if (t.isError()) return null
        if (t.isNothing()) return p
        if (t.isKind(SemTypeKind.Null)) return orNullText(p)
        val base = tc.nonNull(t)
        if (base.isKind(SemTypeKind.String)) return if (t.nullable) orNullText(p) else p
        if (t.isPrimitiveKind()) return conversionCall(p)  // std has `stringOf(Int?)` too
        // Arrays and function values have `Any`'s.
        val c = checker.classOf(base) ?: if (base is ArrayType || base is FuncType) prog.anyClass else null
        if (c != null) {
            val fn = checker.findByArity(c, "toString", 0)
            if (fn != null) return toStringCall(p, c, fn)
        }
        error(startOf(p), "a value of type ${t.name()} cannot be $use: it has no " +
            "'toString()' method")
        return null
    }

    private fun orNullText(p: Expr): Expr {
        val text = StringLitExpr(p.loc, "null")
        text.type = tc.stringT
        val or = ElvisExpr(p.loc, p, text)
        or.type = tc.stringT
        or.mutates = p.mutates
        return or
    }

    // `stringOf(p)`: std overloads it for every primitive type.
    private fun conversionCall(p: Expr): Expr? {
        var fn: FunSym? = null
        val set = checker.topLevel.overloads["stringOf"]
        if (set != null) {
            for (f in set) if (prog.isStdlib(f.fileId) && f.params[0].type === p.type) fn = f
        }
        if (fn == null) {
            error(startOf(p), "string templates need 'stringOf(${p.type.name()})' from std")
            return null
        }
        val args = ArrayList<Expr>()
        args.add(p)
        val call = CallExpr(p.loc, "stringOf", ArrayList<TypeNode>(), args)
        call.fn = fn
        call.type = tc.stringT
        call.mutates = p.mutates
        return call
    }

    private fun toStringCall(p: Expr, c: ClassSym, fn: FunSym): Expr? {
        checkMemberAccess(fn.owner!!, fn.isPrivate, fn.name, p.loc)
        val ret = ensureReturnType(fn, p.loc)
        if (ret.isError()) return null
        if (!fn.params.isEmpty() || !ret.isKind(SemTypeKind.String) || ret.nullable) {
            error(startOf(p), "'toString' of ${c.prettyName()} must take no parameters and return String")
            return null
        }
        val nullable = p.type.nullable
        val call = MemberCallExpr(p.loc, p, "toString", p.loc, ArrayList<TypeNode>(), ArrayList<Expr>(), false, nullable)
        call.fn = fn
        call.dispatchOwner = c
        return safeString(call, nullable, true)
    }

    // A synthesized String member access, with "null" for a null receiver.
    private fun safeString(access: Expr, safe: Boolean, mutates: Boolean): Expr {
        access.mutates = mutates
        if (!safe) {
            access.type = tc.stringT
            return access
        }
        access.type = tc.nullable(tc.stringT)
        return orNullText(access)
    }

    // Whether the struct value `e` is stored somewhere it can be written
    // through: a `var` or `ref var` local, `this` in a struct method, a `var`
    // property, an element of an Array, or a byte view; also the struct inside a
    // `P?` stored in one of those (a smart cast or `!!`). Anything else is a copy,
    // including a local smart-cast from a box (`Any`, `ValueType`, `T`): its
    // slot holds a reference, and the struct read from it is a temporary.
    private fun isMutablePlace(e: Expr): Boolean {
        if (e is NameExpr) {
            val sym = e.sym
            if (sym != null) return !sym.isVal && tc.nonNull(sym.type).isStruct()
            val prop = e.prop
            if (prop != null) return !prop.isVal
            val g = e.global
            return g != null && !g.isVal
        }
        if (e is ThisExpr) return true
        if (e is NotNullExpr) return e.type.isStruct() && isMutablePlace(e.operand)
        if (e is MemberExpr) {
            val q = e.qualified
            if (q != null) return isMutablePlace(q)
            val prop = e.prop
            // A field of a struct is stored wherever its struct is.
            return prop != null && !prop.isVal && !e.safe && (!prop.owner.isStruct() || isMutablePlace(e.receiver))
        }
        if (e is IndexExpr) {
            val t = e.target.type
            return t is ArrayType && t.arrayKind == ArrayKind.Mutable
        }
        return e is MemberCallExpr && e.builtin == Builtin.StructView
    }

    // The struct held by a `P?` itself. No `ref var` to it: a whole store could
    // overwrite the presence byte, which may be in the struct's padding.
    private fun isOptionalPayload(e: Expr): Boolean {
        if (e is NameExpr) {
            val sym = e.sym
            if (sym != null) return sym.type.isValueOptional()
            val g = e.global
            return g != null && g.type!!.isValueOptional()
        }
        return e is NotNullExpr && (e.operand.type.isValueOptional() || isOptionalPayload(e.operand))
    }

    // `bytes.asRef<S>(offset)`: the struct `S` stored in `bytes` at `offset`.
    private fun checkStructView(m: MemberCallExpr, rt: SemType, base: ArrayType): SemType {
        for (a in m.args) {
            checkExpr(a, tc.intT)
            if (a.mutates) m.mutates = true
        }
        if (rt.nullable) {
            nullableReceiverError(m.nameLoc, rt)
            return tc.errorT
        }
        if (base.arrayKind != ArrayKind.Mutable || base.elem !== tc.ubyteT) {
            error(m.nameLoc, "'asRef' needs an Array<UByte>, not ${base.name()}")
            return tc.errorT
        }
        if (m.typeArgs.size() != 1 || m.args.size() != 1) {
            error(m.nameLoc, "expected 'asRef<Struct>(offset)'")
            return tc.errorT
        }
        val t = checker.resolveType(m.typeArgs[0])
        if (t.isError()) return t
        if (!t.isStruct()) {
            error(m.typeArgs[0].loc, "'asRef' needs a struct type, not ${t.name()}")
            return tc.errorT
        }
        if ((t as StructType).cls.structHasRefs) {  // bytes are never references
            error(m.typeArgs[0].loc, "'asRef' cannot view bytes as ${t.name()}, which holds references")
            return tc.errorT
        }
        if (!require(m.args[0], tc.intT)) return tc.errorT
        m.builtin = Builtin.StructView
        return t
    }

    private fun checkAssignTarget(target: Expr, what: String, needsRead: Boolean): AssignTarget {
        if (target is NameExpr) {
            val v = lookupLocal(target.name)
            if (v != null) {
                target.sym = v
                target.type = v.type
                if (v.type.isError()) return (null, null)
                if (v.isVal) {
                    error(target.loc, "'${target.name}' is a val and cannot be reassigned")
                    return (null, null)
                }
                // `x += 1` and `x++` work on the value a smart cast shows.
                if (needsRead && v.type.isValueOptional()) target.type = fnState().facts.find(v) ?: v.type
                return (v, target.type)
            }
            val cc = curClass()
            if (cc != null) {
                val prop = checker.findProp(cc, target.name)
                if (prop != null) {
                    captureThis()
                    target.prop = prop
                    checkMemberAccess(prop.owner, prop.isPrivate, prop.name, target.loc)
                    checkInitialized(prop, target.loc)
                    val pt = ensureType(prop, target.loc)
                    target.type = pt
                    if (prop.isVal) {
                        error(target.loc, "'${target.name}' is a val and cannot be reassigned")
                        return (null, null)
                    }
                    return (null, if (pt.isError()) null else pt)
                }
            }
            val g = checker.topLevel.globals[checker.topKey(target.name, target.loc)]
            if (g != null) {
                target.global = g
                checker.checkTopAccess(g.loc.file, g.isPrivate, g.name, target.loc)
                checkInitialized(g, target.loc)
                val gt = ensureType(g, target.loc)
                target.type = gt
                if (g.isVal) {
                    error(target.loc, "'${target.name}' is a val and cannot be reassigned")
                    return (null, null)
                }
                return (null, if (gt.isError()) null else gt)
            }
            checkExpr(target)
            return (null, null)
        }
        if (target is MemberExpr && !target.safe && isPackageRef(target.receiver)) {
            val q = NameExpr(target.nameLoc, "${dottedPath(target.receiver)}.${target.name}")
            target.qualified = q
            val r = checkAssignTarget(q, what, needsRead)
            target.type = q.type
            return r
        }
        if (target is MemberExpr) {
            val ec = resolveEnumReceiver(target.receiver)
            if (ec != null) {
                checker.checkTopAccess(ec.fileId, ec.isPrivate, ec.name, target.receiver.loc)
                target.type = tc.errorT
                if (target.name == "entries" || ec.enumEntriesByName.containsKey(target.name))
                    error(target.nameLoc, "'${target.name}' is a val and cannot be reassigned")
                else
                    error(target.nameLoc, "unresolved enum entry '${target.name}' on '${ec.name}'")
                return (null, null)
            }
            val rt = checkExpr(target.receiver)
            target.mutates = target.receiver.mutates
            if (rt.isNothing()) {
                target.type = tc.nothingT
                return (null, tc.nothingT)
            }
            target.type = tc.errorT
            if (rt.isError()) return (null, null)
            if (target.safe) {
                error(target.nameLoc, "$what through '?.' is not supported yet")
                return (null, null)
            }
            if (rt.nullable) {
                nullableReceiverError(target.nameLoc, rt)
                return (null, null)
            }
            val c = checker.classOf(rt)
            if (c != null) {
                val prop = checker.findProp(c, target.name)
                if (prop == null) {
                    error(target.nameLoc, "unresolved reference '${target.name}' on ${rt.name()}")
                    return (null, null)
                }
                target.prop = prop
                checkMemberAccess(prop.owner, prop.isPrivate, prop.name, target.nameLoc)
                if (target.receiver is ThisExpr) checkInitialized(prop, target.nameLoc)
                val pt = ensureType(prop, target.nameLoc)
                target.type = pt
                if (prop.isVal) {
                    error(target.nameLoc, "'${target.name}' is a val and cannot be reassigned")
                    return (null, null)
                }
                if (rt.isStruct() && !isMutablePlace(target.receiver)) {
                    error(target.nameLoc, "cannot assign to '${target.name}': the struct is a copy or held by a " +
                        "'val' (use a 'var' or 'ref var')")
                    return (null, null)
                }
                return (null, if (pt.isError()) null else pt)
            }
            if ((rt.isKind(SemTypeKind.String) && target.name == "length") ||
                (rt.isKind(SemTypeKind.Array) && (target.name == "size" || target.name == "lastIndex"))) {
                error(target.nameLoc, "'${target.name}' is a val and cannot be reassigned")
                return (null, null)
            }
            error(target.nameLoc, "unresolved reference '${target.name}' on ${rt.name()}")
            return (null, null)
        }
        if (target is IndexExpr) {
            val tt = checkExpr(target.target)
            if (tt.isError()) {
                checkExpr(target.index)
                target.type = tc.errorT
                return (null, null)
            }
            if (tt.isNothing()) {
                checkExpr(target.index)
                target.type = tc.nothingT
                return (null, tc.nothingT)
            }
            if (tt.nullable) {
                checkExpr(target.index)
                nullableReceiverError(target.loc, tt)
                target.type = tc.errorT
                return (null, null)
            }
            if (tt is ArrayType) {
                if (tt.arrayKind != ArrayKind.Mutable) {
                    checkExpr(target.index)
                    error(target.loc, "cannot assign to an element of ${tt.name()}: only an Array can be written to")
                    target.type = tc.errorT
                    return (null, null)
                }
                val it = checkExpr(target.index, tc.intT)
                target.mutates = target.target.mutates || target.index.mutates
                if (it.isError()) {
                    target.type = tc.errorT
                    return (null, null)
                }
                if (it.isNothing()) {
                    target.type = tc.nothingT
                    return (null, tc.nothingT)
                }
                if (!require(target.index, tc.intT)) {
                    target.type = tc.errorT
                    return (null, null)
                }
                target.type = tt.elem
                return (null, target.type)
            }
            val c = if (tt.isStruct()) null else checker.classOf(tt)
            if (c != null) {
                val setFn = checker.findByArity(c, "set", 2)
                if (setFn == null || setFn.params.size() != 2) {
                    checkExpr(target.index)
                    error(target.loc, "type ${tt.name()} does not support indexed assignment")
                    target.type = tc.errorT
                    return (null, null)
                }
                checkMemberAccess(setFn.owner!!, setFn.isPrivate, setFn.name, target.loc)
                val idxWant = setFn.params[0].type
                val valWant = setFn.params[1].type
                val it = checkExpr(target.index, idxWant)
                target.mutates = target.target.mutates || target.index.mutates
                if (it.isError()) {
                    target.type = tc.errorT
                    return (null, null)
                }
                if (it.isNothing()) {
                    target.type = tc.nothingT
                    return (null, tc.nothingT)
                }
                if (!require(target.index, idxWant)) {
                    target.type = tc.errorT
                    return (null, null)
                }
                if (needsRead) {
                    val getFn = checker.findByArity(c, "get", 1)
                    if (getFn == null || getFn.params.size() != 1 || getFn.params[0].type !== idxWant) {
                        error(target.loc, "type ${tt.name()} does not support compound indexed assignment")
                        target.type = tc.errorT
                        return (null, null)
                    }
                    checkMemberAccess(getFn.owner!!, getFn.isPrivate, getFn.name, target.loc)
                    val gr = ensureReturnType(getFn, target.loc)
                    if (gr !== valWant && !gr.isError()) {
                        error(target.loc, "indexed $what requires matching get/set types")
                        target.type = tc.errorT
                        return (null, null)
                    }
                    target.getFn = getFn
                }
                target.setFn = setFn
                target.dispatchOwner = c
                target.type = valWant
                return (null, valWant)
            }
            checkExpr(target.index)
            error(target.loc, "a value of type ${tt.name()} cannot be indexed")
            target.type = tc.errorT
            return (null, null)
        }
        checkExpr(target)
        error(startOf(target), "invalid target for $what")
        return (null, null)
    }

    private fun checkIncDec(e: IncDecExpr): SemType {
        e.mutates = true
        val t = checkAssignTarget(e.target, if (e.increment) "'++'" else "'--'", true)
        val ty = t.type ?: return tc.errorT
        if (ty.isNothing()) return tc.nothingT
        if (!ty.isNumeric()) {
            error(e.loc, "operator '${if (e.increment) "++" else "--"}' cannot be applied to ${ty.name()}")
            return tc.errorT
        }
        return ty
    }

    fun ensureReturnType(fn: FunSym, loc: SourceLoc): SemType {
        val r = fn.ret
        if (r != null) return r
        if (fn.isInstance) {
            val t = checker.substFor(fn, ensureReturnType(fn.definition(), loc), loc)
            fn.ret = t
            return t
        }
        if (fn.state == CheckState.InProgress) {
            error(loc, "cannot infer the return type of '${fn.name}' because it is used recursively; declare it " +
                "explicitly")
            return tc.errorT
        }
        if (inferDepth >= kMaxInferDepth) {
            error(loc, "return type inference for '${fn.name}' nests too deeply; declare it explicitly")
            return tc.errorT
        }
        inferDepth++
        val saved = allowIntToDouble
        allowIntToDouble = false
        checkFunction(fn)
        allowIntToDouble = saved
        inferDepth--
        return fn.ret ?: tc.errorT
    }

    private fun checkArgsList(
        callLoc: SourceLoc, args: ArrayList<Expr>, params: ArrayList<VarSym>,
        name: String, ret: SemType
    ): SemType {
        var bad = false
        for (i in 0 until args.size()) {
            val a = args[i]
            val want = if (i < params.size()) params[i].type else null
            checkExpr(a, want)
            if (want != null && !require(a, want)) bad = true
            if (a.type.isUnit()) {
                error(startOf(a), "a Unit value cannot be passed as an argument")
                bad = true
            }
        }
        if (args.size() > params.size()) {
            error(startOf(args[params.size()]), "too many arguments for '$name': expected ${params.size()}, got " +
                "${args.size()}")
            bad = true
        } else if (args.size() < params.size()) {
            error(callLoc, "no value passed for parameter '${params[args.size()].name}' of '$name' (expected " +
                "${params.size()} argument${if (params.size() == 1) "" else "s"}, got ${args.size()})")
            bad = true
        }
        if (bad) return tc.errorT
        for (a in args) if (a.type.isError()) return tc.errorT
        for (a in args) if (a.type.isNothing()) return tc.nothingT
        return ret
    }

    private fun checkCheckedArgs(
        callLoc: SourceLoc, args: ArrayList<Expr>, params: ArrayList<VarSym>,
        name: String, ret: SemType
    ): SemType {
        var bad = false
        for (i in 0 until args.size()) {
            val a = args[i]
            val want = if (i < params.size()) params[i].type else null
            if (want != null && !require(a, want)) bad = true
            if (a.type.isUnit()) {
                error(startOf(a), "a Unit value cannot be passed as an argument")
                bad = true
            }
        }
        if (args.size() > params.size()) {
            error(startOf(args[params.size()]), "too many arguments for '$name': expected ${params.size()}, got " +
                "${args.size()}")
            bad = true
        } else if (args.size() < params.size()) {
            error(callLoc, "no value passed for parameter '${params[args.size()].name}' of '$name' (expected " +
                "${params.size()} argument${if (params.size() == 1) "" else "s"}, got ${args.size()})")
            bad = true
        }
        if (bad) return tc.errorT
        for (a in args) if (a.type.isError()) return tc.errorT
        for (a in args) if (a.type.isNothing()) return tc.nothingT
        return ret
    }

    private fun checkLambda(lam: LambdaExpr, expected: SemType?): SemType {
        var expFunc: FuncType? = null
        if (expected != null && !expected.isError() && !expected.isNothing()) {
            val eb = tc.nonNull(expected)
            if (eb is FuncType) expFunc = eb
        }
        val expParams = if (expFunc != null) expFunc.params else null
        val expRet = if (expFunc != null) expFunc.ret else null
        return checkLambdaRaw(lam, expParams, expRet)
    }

    private fun checkLambdaRaw(lam: LambdaExpr, expParams: ArrayList<SemType>?, expRet: SemType?): SemType {
        val saved = fnState()
        val st = FnState(saved.fn)
        st.parent = saved
        st.lambda = lam
        st.expectedRet = expRet
        st.ctorInitialized = saved.ctorInitialized
        st.globalInitialized = saved.globalInitialized
        for (fi in 0 until saved.facts.entries.size()) {
            val fe = saved.facts.entries[fi]
            if (fe.v.isVal) st.facts.entries.add(fe)
        }
        cur = st
        pushScope()

        val paramTypes = ArrayList<SemType>()
        if (!lam.hasArrow) {
            if (expParams != null) {
                if (expParams.size() > 1) {
                    error(lam.loc, "expected ${expParams.size()} parameters for lambda; add a parameter list")
                    popScope()
                    cur = saved
                    return tc.errorT
                }
                if (expParams.size() == 1) {
                    val sym = checker.newVar("it", expParams[0], true, lam.loc)
                    lam.paramSyms.add(sym)
                    paramTypes.add(expParams[0])
                    declareLocal(sym)
                }
            }
        } else {
            if (expParams != null && lam.params.size() != expParams.size()) {
                error(lam.loc, "lambda has ${lam.params.size()} " +
                    "parameter${if (lam.params.size() == 1) "" else "s"}, expected ${expParams.size()}")
                popScope()
                cur = saved
                return tc.errorT
            }
            for (i in 0 until lam.params.size()) {
                val lp = lam.params[i]
                var pt = tc.errorT
                val tn = lp.typeNode
                if (tn != null) {
                    pt = checker.resolveType(tn)
                    if (pt.isUnit() || pt.isNothing()) {
                        error(tn.loc, "parameters of type ${pt.name()} are not supported")
                        pt = tc.errorT
                    } else if (expParams != null && i < expParams.size() && !pt.isError() &&
                               !expParams[i].isError() && pt !== expParams[i]) {
                        error(lp.loc, "expected parameter of type ${expParams[i].name()}, found ${pt.name()}")
                    }
                    if (pt.isError() && expParams != null && i < expParams.size()) pt = expParams[i]
                } else if (expParams != null && i < expParams.size()) {
                    pt = expParams[i]
                } else {
                    error(lp.loc, "cannot infer type for lambda parameter '${lp.name}'; add a type annotation")
                }
                val sym = checker.newVar(lp.name, pt, true, lp.loc)
                lam.paramSyms.add(sym)
                paramTypes.add(pt)
                if (lp.name != "_") declareLocal(sym)
            }
        }

        val bodyRet = if (expRet != null && expRet.isUnit()) {
            checkBlock(lam.body, null, false, false)
        } else {
            checkBlock(lam.body, expRet, true, false)
        }
        lam.body.type = bodyRet
        lam.mutates = true

        var finalRet = tc.errorT
        if (expRet != null) {
            if (!expRet.isError() && !expRet.isUnit() && !bodyRet.isNothing() && !bodyRet.isError()) {
                val last = if (!lam.body.stmts.isEmpty() && lam.body.stmts.last() is ExprStmt)
                    (lam.body.stmts.last() as ExprStmt).expr else null
                if (checker.boxes(bodyRet, expRet) && last != null) {
                    require(last, expRet)
                    lam.body.type = last.type  // computed from the unboxed value
                } else if (!checker.assignable(bodyRet, expRet)) {
                    val errLoc = if (!lam.body.stmts.isEmpty() && lam.body.stmts.last() is ExprStmt)
                                     startOf((lam.body.stmts.last() as ExprStmt).expr)
                                 else lam.body.rbrace
                    if (bodyRet.isKind(SemTypeKind.Null))
                        error(errLoc, "null cannot be a value of the non-null type ${expRet.name()}")
                    else
                        error(errLoc, "type mismatch: expected ${expRet.name()}, found ${bodyRet.name()}")
                }
            }
            finalRet = expRet
        } else if (bodyRet.isNothing()) {
            val ir = st.inferredRet
            finalRet = if (ir != null) {
                if (ir.isKind(SemTypeKind.Null)) inferDeclType(ir, lam.loc, "the return type of", "lambda")
                else ir
            } else {
                tc.nothingT
            }
        } else {
            val ir = st.inferredRet
            if (ir != null) {
                finalRet = unify(ir, bodyRet, lam.body.rbrace, "lambda return")
            } else {
                finalRet = inferDeclType(bodyRet, lam.loc, "the return type of", "lambda")
            }
        }

        popScope()
        cur = saved
        if (finalRet.isError()) return tc.errorT
        for (pt in paramTypes) if (pt.isError()) return tc.errorT
        return tc.funcType(paramTypes, finalRet)
    }

    private fun checkFuncCallArgs(
        callLoc: SourceLoc, args: ArrayList<Expr>, fnType: SemType, name: String
    ): SemType {
        val ft = fnType as FuncType
        val ps = ft.params
        var bad = false
        for (i in 0 until args.size()) {
            val a = args[i]
            val want = if (i < ps.size()) ps[i] else null
            checkExpr(a, want)
            if (want != null && !require(a, want)) bad = true
            if (a.type.isUnit()) {
                error(startOf(a), "a Unit value cannot be passed as an argument")
                bad = true
            }
        }
        if (args.size() > ps.size()) {
            error(startOf(args[ps.size()]), "too many arguments for '$name': expected ${ps.size()}, got " +
                "${args.size()}")
            bad = true
        } else if (args.size() < ps.size()) {
            error(callLoc, "no value passed for argument #${args.size() + 1} of '$name' (expected ${ps.size()} " +
                "argument${if (ps.size() == 1) "" else "s"}, got ${args.size()})")
            bad = true
        }
        if (bad) return tc.errorT
        for (a in args) if (a.type.isError()) return tc.errorT
        for (a in args) if (a.type.isNothing()) return tc.nothingT
        return ft.ret
    }

    private fun checkInvoke(inv: InvokeExpr): SemType {
        val tt = checkExpr(inv.target)
        inv.mutates = true
        if (tt.isError()) {
            for (a in inv.args) checkExpr(a)
            return tc.errorT
        }
        if (tt.isNothing()) {
            for (a in inv.args) checkExpr(a)
            return tc.nothingT
        }
        val base = tc.nonNull(tt)
        if (!base.isKind(SemTypeKind.Func)) {
            for (a in inv.args) checkExpr(a)
            error(inv.loc, "cannot invoke value of type ${tt.name()}")
            return tc.errorT
        }
        if (tt.nullable) {
            for (a in inv.args) checkExpr(a)
            error(inv.loc, "cannot directly invoke nullable function type ${tt.name()}; use '?.invoke(...)' or " +
                "'!!'")
            return tc.errorT
        }
        return checkFuncCallArgs(inv.loc, inv.args, base, "closure")
    }

    private fun finishGenericCall(c: CallExpr, fn: FunSym?, argsChecked: Boolean): SemType {
        if (fn == null) return tc.errorT
        c.fn = fn
        val res = if (argsChecked) checkCheckedArgs(c.loc, c.args, fn.params, fn.name, tc.unitT)
                  else checkArgsList(c.loc, c.args, fn.params, fn.name, tc.unitT)
        for (a in c.args) if (a.mutates) c.mutates = true
        val ret = if (fn.isCtor) fn.ret!! else ensureReturnType(fn, c.loc)
        if (res.isError() || res.isNothing()) return res
        return ret
    }

    fun checkOverloadReturns() {
        overloadReturns.checkProgram(this)
    }

    private fun checkCall(c: CallExpr, expected: SemType?): SemType {
        val locV = peekLocal(c.callee)
        if (locV != null) {
            val vt = fnState().facts.find(locV) ?: locV.type
            if (tc.nonNull(vt).isKind(SemTypeKind.Func)) {
                lookupLocal(c.callee)
                c.mutates = true
                if (!c.typeArgs.isEmpty()) {
                    for (a in c.args) checkExpr(a)
                    error(c.loc, "'${c.callee}' does not take type arguments")
                    return tc.errorT
                }
                if (vt.nullable) {
                    for (a in c.args) checkExpr(a)
                    error(c.loc, "cannot directly invoke nullable function type ${vt.name()}; use " +
                        "'?.invoke(...)' or '!!'")
                    return tc.errorT
                }
                c.closureVar = locV
                c.closureType = vt
                return checkFuncCallArgs(c.loc, c.args, vt, c.callee)
            }
        }
        val cls = curClass()
        var fn: FunSym? = null
        if (cls != null) {
            val ms = checker.methodsNamed(cls, c.callee)
            if (ms.size() > 1) {
                val r = genericCall.chooseOverload(this, c.callee, c.loc, c.typeArgs, c.args, ms, expected) ?: return tc.errorT
                checkMemberAccess(r.fn.owner!!, r.fn.isPrivate, r.fn.name, c.loc)
                c.implicitThis = true
                captureThis()
                return finishGenericCall(c, r.fn, r.argsChecked)
            }
            val gmOwner = checker.findGenericMethodOwner(cls, c.callee)
            if (gmOwner != null) {
                val tpl = gmOwner.genericMethods[c.callee]!!
                checkMemberAccess(gmOwner, tpl.isPrivate, tpl.name, c.loc)
                val pnodes = ArrayList<TypeNode>()
                for (p in tpl.params) pnodes.add(p.typeNode)
                val tr = genericCall.resolveOrInferTypeArgs(this, tpl.name, c.loc, tpl.typeParams, pnodes, tpl.retType, null, c.typeArgs, c.args, expected, gmOwner.typeEnv, null)
                val targs = tr.args ?: return tc.errorT
                c.implicitThis = true
                captureThis()
                return finishGenericCall(c, checker.instantiateFun(tpl, gmOwner, targs, c.loc), tr.argsChecked)
            }
            val m = checker.findMethod(cls, c.callee)
            if (m != null) {
                fn = m
                c.implicitThis = true
                captureThis()
            } else {
                val prop = checker.findProp(cls, c.callee)
                if (prop != null) {
                    val pt = ensureType(prop, c.loc)
                    if (tc.nonNull(pt).isKind(SemTypeKind.Func)) {
                        checkMemberAccess(prop.owner, prop.isPrivate, prop.name, c.loc)
                        checkInitialized(prop, c.loc)
                        captureThis()
                        c.mutates = true
                        if (!c.typeArgs.isEmpty()) {
                            for (a in c.args) checkExpr(a)
                            error(c.loc, "'${c.callee}' does not take type arguments")
                            return tc.errorT
                        }
                        if (pt.nullable) {
                            for (a in c.args) checkExpr(a)
                            error(c.loc, "cannot directly invoke nullable function type ${pt.name()}; use " +
                                "'?.invoke(...)' or '!!'")
                            return tc.errorT
                        }
                        c.closureProp = prop
                        c.closureType = pt
                        return checkFuncCallArgs(c.loc, c.args, pt, c.callee)
                    }
                }
            }
        }
        if (fn == null) {
            val set = checker.topLevel.overloads[checker.topKey(c.callee, c.loc)]
            if (set != null && set.size() > 1) {
                val cands = ArrayList<Overload>()
                for (f in set) cands.add(Overload(f, checker.paramTypes(f), null))
                val r = genericCall.chooseOverload(this, c.callee, c.loc, c.typeArgs, c.args, cands, expected) ?: return tc.errorT
                checker.checkTopAccess(r.fn.fileId, r.fn.isPrivate, r.fn.name, c.loc)
                return finishGenericCall(c, r.fn, r.argsChecked)
            }
            val gfn = checker.topLevel.genericFuns[checker.topKey(c.callee, c.loc)]
            if (gfn != null) {
                checker.checkTopAccess(gfn.loc.file, gfn.isPrivate, gfn.name, c.loc)
                val pnodes = ArrayList<TypeNode>()
                for (p in gfn.params) pnodes.add(p.typeNode)
                val tr = genericCall.resolveOrInferTypeArgs(this, gfn.name, c.loc, gfn.typeParams, pnodes, gfn.retType, null, c.typeArgs, c.args, expected, null, null)
                val targs = tr.args ?: return tc.errorT
                return finishGenericCall(c, checker.instantiateFun(gfn, null, targs, c.loc), tr.argsChecked)
            }
            val gcls = checker.topLevel.genericClasses[checker.topKey(c.callee, c.loc)]
            if (gcls != null) {
                checker.checkTopAccess(gcls.loc.file, gcls.isPrivate, gcls.name, c.loc)
                if (gcls.isInterface || gcls.isAbstract || gcls.isSealed) {
                    for (a in c.args) checkExpr(a)
                    error(c.loc, instantiationError(gcls.isInterface, gcls.isSealed, gcls.name))
                    return tc.errorT
                }
                val pnodes = ArrayList<TypeNode>()
                for (p in gcls.params) pnodes.add(p.typeNode)
                val tr = genericCall.resolveOrInferTypeArgs(this, gcls.name, c.loc, gcls.typeParams, pnodes, null, gcls, c.typeArgs, c.args, expected, null, null)
                val targs = tr.args ?: return tc.errorT
                val inst = checker.instantiateClass(gcls, targs, c.loc) ?: return tc.errorT
                return finishGenericCall(c, inst.ctor, tr.argsChecked)
            }
            val calleeKey = checker.topKey(c.callee, c.loc)
            val topFn = checker.topLevel.funs[calleeKey]
            if (topFn != null) {
                fn = topFn
            } else {
                val target = checker.topLevel.classes[calleeKey]
                if (target != null) {
                    if (target.isInterface || target.isAbstract || target.isSealed) {
                        for (a in c.args) checkExpr(a)
                        error(c.loc, instantiationError(target.isInterface, target.isSealed, target.name))
                        return tc.errorT
                    }
                    fn = target.ctor
                }
            }
        }
        if (fn != null) {
            c.fn = fn
            if (fn.isCtor && fn.owner!!.isEnum) {
                for (a in c.args) checkExpr(a)
                error(c.loc, "enum class '${fn.owner!!.name}' cannot be instantiated directly")
                return tc.errorT
            }
            if (fn.isCtor && fn.owner === prog.stringClass && !prog.isStdlib(c.loc.file)) {
                error(c.loc, "String cannot be constructed directly; use 'stringFromBytes(bytes, len)'")
                return tc.errorT
            }
            if (c.implicitThis) checkMemberAccess(fn.owner!!, fn.isPrivate, fn.name, c.loc)
            else checker.checkTopAccess(fn.fileId, fn.isPrivate, fn.name, c.loc)
            val res = checkArgsList(c.loc, c.args, fn.params, fn.name, tc.unitT)
            for (a in c.args) if (a.mutates) c.mutates = true
            val ret = if (fn.isCtor) fn.ret!! else ensureReturnType(fn, c.loc)
            if (!c.typeArgs.isEmpty()) {
                error(c.loc, "'${c.callee}' does not take type arguments")
                return tc.errorT
            }
            if (res.isError() || res.isNothing()) return res
            return ret
        }
        val bt = checkBuiltinCall(c, expected)
        if (bt != null) return bt
        val g = checker.topLevel.globals[checker.topKey(c.callee, c.loc)]
        if (g != null) {
            val gt = ensureType(g, c.loc)
            if (tc.nonNull(gt).isKind(SemTypeKind.Func)) {
                checker.checkTopAccess(g.loc.file, g.isPrivate, g.name, c.loc)
                checkInitialized(g, c.loc)
                c.mutates = true
                if (!c.typeArgs.isEmpty()) {
                    for (a in c.args) checkExpr(a)
                    error(c.loc, "'${c.callee}' does not take type arguments")
                    return tc.errorT
                }
                if (gt.nullable) {
                    for (a in c.args) checkExpr(a)
                    error(c.loc, "cannot directly invoke nullable function type ${gt.name()}; use " +
                        "'?.invoke(...)' or '!!'")
                    return tc.errorT
                }
                c.closureGlobal = g
                c.closureType = gt
                return checkFuncCallArgs(c.loc, c.args, gt, c.callee)
            }
        }
        for (a in c.args) checkExpr(a)
        if (locV != null || (cls != null && checker.findProp(cls, c.callee) != null) || g != null)
            error(c.loc, "'${c.callee}' is not a function")
        else
            error(c.loc, "unresolved reference '${c.callee}'")
        return tc.errorT
    }

    private fun checkAllArgs(c: CallExpr, hint: SemType?) {
        for (a in c.args) {
            checkExpr(a, hint)
            if (a.mutates) c.mutates = true
        }
    }

    private fun builtinArity(c: CallExpr, want: Int): Boolean {
        if (c.args.size() == want) return true
        error(c.loc, "'${c.callee}' expects $want argument${if (want == 1) "" else "s"}, got ${c.args.size()}")
        return false
    }

    private fun builtinNoTypeArgs(c: CallExpr): Boolean {
        if (c.typeArgs.isEmpty()) return true
        error(c.loc, "'${c.callee}' does not take type arguments")
        return false
    }

    private fun poisonedArgs(c: CallExpr): SemType? {
        for (a in c.args) if (a.type.isError()) return tc.errorT
        for (a in c.args) if (a.type.isNothing()) return tc.nothingT
        return null
    }

    // println, array constructors and array literals. Returns null if
    // `c.callee` is not a built-in.
    private fun checkBuiltinCall(c: CallExpr, expected: SemType?): SemType? {
        val n = c.callee
        if (n == "println") {
            checkAllArgs(c, null)
            c.builtin = Builtin.Println
            if (!builtinNoTypeArgs(c) || c.args.size() > 1) {
                if (c.args.size() > 1) builtinArity(c, 1)
                return tc.errorT
            }
            val p = poisonedArgs(c)
            if (p != null) return p
            if (c.args.isEmpty()) return tc.unitT
            c.printed = null
            val t = c.args[0].type
            // The runtime prints these itself; the rest as a string template would.
            if ((!t.nullable && (t.isNumeric() || t.isKind(SemTypeKind.Boolean) || t.isNarrowInt())) ||
                t.isKind(SemTypeKind.String) || t.isKind(SemTypeKind.Null))
                return tc.unitT
            val text = templateString(c.args[0], "printed") ?: return tc.errorT
            c.printed = text
            if (text.mutates) c.mutates = true
            return tc.unitT
        }

        if (n == "arrayOfNulls") {
            c.builtin = Builtin.NewArray
            checkAllArgs(c, tc.intT)
            if (c.typeArgs.size() != 1) {
                error(c.loc, "'arrayOfNulls' needs a type argument, as in 'arrayOfNulls<String>(n)'")
                return tc.errorT
            }
            val elem = checker.resolveType(c.typeArgs[0])
            if (!builtinArity(c, 1) || elem.isError()) return tc.errorT
            if (!require(c.args[0], tc.intT)) return tc.errorT
            if (!elem.isRef() && !elem.isParam() && !elem.isPrimitiveKind() && elem.kind != SemTypeKind.Struct) {
                error(c.typeArgs[0].loc, "'arrayOfNulls<${elem.name()}>' is not supported: there is no " +
                    "nullable ${elem.name()}")
                return tc.errorT
            }
            val p = poisonedArgs(c)
            if (p != null) return p
            return tc.arrayOf(tc.nullable(elem))
        }
        if (n == "arrayOf") {
            c.builtin = Builtin.ArrayOf
            var elem: SemType? = null
            if (c.typeArgs.size() > 1) {
                error(c.loc, "'arrayOf' takes one type argument")
                return tc.errorT
            }
            if (c.typeArgs.size() == 1) {
                val e = checker.resolveType(c.typeArgs[0])
                if (e.isError()) {
                    checkAllArgs(c, null)
                    return e
                }
                elem = e
            } else if (expected != null && expected is ArrayType) {
                elem = expected.elem
            }
            var ok = true
            var joined: SemType? = null
            for (a in c.args) {
                // With a known primitive element type, literals take it, as in
                // `arrayOf<Double>(1, 2)`.
                if (elem != null && elem.isPrimitiveKind() && !elem.nullable) checkLiteralOperand(a, elem)
                else checkExpr(a, elem)
                val t = a.type
                if (a.mutates) c.mutates = true
                if (elem != null) {
                    if (!require(a, elem)) ok = false
                } else if (joined == null) {
                    joined = t
                } else {
                    val j = checker.join(joined, t)
                    if (j != null) {
                        joined = j
                    } else {
                        error(startOf(a), "arrayOf elements have incompatible types ${joined.name()} and " +
                            "${t.name()}")
                        ok = false
                    }
                }
            }
            if (!ok) return tc.errorT
            val p = poisonedArgs(c)
            if (p != null) return p
            val fin = if (elem != null) elem else joined
            if (fin == null || fin.isKind(SemTypeKind.Null)) {
                error(c.loc, "cannot infer the element type of 'arrayOf'; add a type argument, as in 'arrayOf<String>()'")
                return tc.errorT
            }
            if (fin.isUnit() || fin.isNothing()) {
                error(c.loc, "arrays of ${fin.name()} are not supported")
                return tc.errorT
            }
            return tc.arrayOf(fin)
        }
        if (n == "allocArray" && prog.isStdlib(c.loc.file)) {
            c.builtin = Builtin.AllocArray
            checkAllArgs(c, tc.intT)
            if (c.typeArgs.size() != 1) {
                error(c.loc, "'allocArray' needs one type argument")
                return tc.errorT
            }
            val elem = checker.resolveType(c.typeArgs[0])
            if (!builtinArity(c, 1) || elem.isError()) return tc.errorT
            if (!require(c.args[0], tc.intT)) return tc.errorT
            if (elem.isUnit() || elem.isNothing()) {
                error(c.typeArgs[0].loc, "'allocArray<${elem.name()}>' is not supported")
                return tc.errorT
            }
            val p = poisonedArgs(c)
            if (p != null) return p
            return tc.arrayOf(elem)
        }
        if (n == "defaultValue" && prog.isStdlib(c.loc.file)) {
            c.builtin = Builtin.DefaultValue
            checkAllArgs(c, null)
            if (c.typeArgs.size() != 1) {
                error(c.loc, "'defaultValue' needs one type argument")
                return tc.errorT
            }
            val t = checker.resolveType(c.typeArgs[0])
            if (!builtinArity(c, 0) || t.isError()) return tc.errorT
            if (!t.hasValue()) {
                error(c.typeArgs[0].loc, "'defaultValue<${t.name()}>' is not supported")
                return tc.errorT
            }
            return t
        }
        if (n == "identityHash") {
            c.builtin = Builtin.IdentityHash
            checkAllArgs(c, null)
            if (!builtinNoTypeArgs(c) || !builtinArity(c, 1)) return tc.errorT
            val p = poisonedArgs(c)
            if (p != null) return p
            if (!c.args[0].type.isRef()) {
                error(startOf(c.args[0]), "'identityHash' needs a reference, found ${c.args[0].type.name()}")
                return tc.errorT
            }
            return tc.ulongT
        }
        if (n == "hashOf") {
            c.builtin = Builtin.HashOf
            checkAllArgs(c, null)
            if (!builtinNoTypeArgs(c) || !builtinArity(c, 1)) return tc.errorT
            val p = poisonedArgs(c)
            if (p != null) return p
            val at = c.args[0].type
            if (!at.hasValue() && !at.isKind(SemTypeKind.Null)) {
                error(startOf(c.args[0]), "'hashOf' cannot be applied to ${at.name()}")
                return tc.errorT
            }
            val base = tc.nonNull(at)
            if (base.isParam()) {
                return tc.ulongT
            }
            val hc = checker.classOf(base)
            if (hc != null) {
                val hm = checker.findByArity(hc, "hashCode", 0)
                if (hm != null && hm.params.isEmpty()) {
                    val hr = ensureReturnType(hm, c.loc)
                    if (hr.isKind(SemTypeKind.ULong) && (!hm.isPrivate || curClass() === hm.owner)) {
                        c.fn = hm
                        c.hashOwner = hc
                    }
                }
            }
            return tc.ulongT
        }
        val ctorKind = arrayKindOf(n)
        if (ctorKind == ArrayKind.ReadOnly) {
            checkAllArgs(c, null)
            error(c.loc, "'ReadOnlyArray' cannot be constructed; pass an Array or an ImmutableArray where one is expected")
            return tc.errorT
        }
        if (ctorKind != null) {
            if (c.typeArgs.size() > 1) {
                checkAllArgs(c, null)
                error(c.loc, "'$n' takes at most one type argument")
                return tc.errorT
            }
            if (c.args.size() == 1) {  // Array<Int>(n): primitive elements start at zero
                var zeroed: SemType? = null
                if (c.typeArgs.size() == 1) zeroed = checker.resolveType(c.typeArgs[0])
                else if (expected != null && expected is ArrayType) zeroed = expected.elem
                if (zeroed != null && zeroed is StructType && !zeroed.nullable && !zeroed.cls.structZeroValid) {
                    checkAllArgs(c, tc.intT)
                    error(c.loc, "'$n<${zeroed.name()}>(n)' needs an initializer lambda: zero bytes are not a valid " +
                        "${zeroed.name()}, which holds a non-null reference")
                    return tc.errorT
                }
                if (zeroed != null && (zeroed.isPrimitiveKind() || zeroed.kind == SemTypeKind.Struct)) {
                    c.builtin = Builtin.NewArray
                    checkAllArgs(c, tc.intT)
                    if (!require(c.args[0], tc.intT)) return tc.errorT
                    val p = poisonedArgs(c)
                    if (p != null) return p
                    return tc.arrayOfKind(zeroed, ctorKind)
                }
            }
            if (c.args.size() != 2) {
                checkAllArgs(c, null)
                if (c.args.size() < 2)
                    error(c.loc, "the '$n' constructor needs an initializer lambda, which expects (size, init); " +
                        "use 'arrayOfNulls<T>(n)' or 'arrayOf(...)'")
                else
                    error(c.loc, "'$n' expects 2 arguments, got ${c.args.size()}")
                return tc.errorT
            }
            c.builtin = Builtin.ArrayInit
            c.mutates = true
            checkExpr(c.args[0], tc.intT)
            var ok = require(c.args[0], tc.intT)
            var elem: SemType? = null
            if (c.typeArgs.size() == 1) {
                val a0 = c.typeArgs[0]
                val e = checker.resolveType(a0)
                if (e.isError()) {
                    checkExpr(c.args[1])
                    return tc.errorT
                }
                if (e.isUnit() || e.isNothing()) {
                    error(a0.loc, "arrays of ${e.name()} are not supported")
                    checkExpr(c.args[1])
                    return tc.errorT
                }
                elem = e
            } else if (expected != null && expected is ArrayType) {
                elem = expected.elem
            }
            val ps = ArrayList<SemType>()
            ps.add(tc.intT)
            if (elem != null) {
                val wantFn = tc.funcType(ps, elem)
                checkExpr(c.args[1], wantFn)
                if (!require(c.args[1], wantFn)) ok = false
            } else {
                val arg1 = c.args[1]
                var fnT: SemType = tc.errorT
                if (arg1 is LambdaExpr) {
                    fnT = checkLambdaRaw(arg1, ps, null)
                    arg1.type = fnT
                } else {
                    fnT = checkExpr(arg1)
                }
                if (fnT.isError()) return tc.errorT
                if (fnT !is FuncType || fnT.nullable || fnT.params.size() != 1 || fnT.params[0] !== tc.intT) {
                    error(startOf(arg1), "type mismatch: expected (Int) -> T, found ${fnT.name()}")
                    return tc.errorT
                }
                elem = (fnT as FuncType).ret
            }
            if (!ok) return tc.errorT
            val p = poisonedArgs(c)
            if (p != null) return p
            val fin = elem!!
            if (fin.isError()) return tc.errorT
            if (fin.isUnit() || fin.isNothing()) {
                error(c.loc, "arrays of ${fin.name()} are not supported")
                return tc.errorT
            }
            if (fin.isKind(SemTypeKind.Null)) {
                error(c.loc, "cannot infer the element type of 'Array'; add a type argument, as in 'Array<String?>(n) { null }'")
                return tc.errorT
            }
            return tc.arrayOfKind(fin, ctorKind)
        }
        if (!c.typeArgs.isEmpty()) {
            checkAllArgs(c, null)
            error(c.loc, "unresolved reference '$n'")
            return tc.errorT
        }
        return null
    }

    private fun safeResult(t: SemType, loc: SourceLoc): SemType {
        if (t.isError() || t.isUnit()) return t
        if (t.isNothing()) return tc.unitT
        return tc.nullable(t)
    }

    // `a.b` as a dotted chain of plain names, or "".
    private fun dottedPath(e: Expr): String = when (e) {
        is NameExpr -> e.name
        is MemberExpr -> {
            if (e.safe) "" else {
                val r = dottedPath(e.receiver)
                if (r.isEmpty()) "" else "$r.${e.name}"
            }
        }
        else -> ""
    }

    private fun firstName(e: Expr): String = when (e) {
        is NameExpr -> e.name
        is MemberExpr -> firstName(e.receiver)
        else -> ""
    }

    // Whether `e` names a package (`a.b`): a dotted chain whose first name is
    // not a local, property or top-level declaration (those shadow packages).
    private fun isPackageRef(e: Expr): Boolean {
        val path = dottedPath(e)
        if (path.isEmpty() || !checker.packageScope.packageNames.contains(path)) return false
        val first = firstName(e)
        if (lookupLocal(first) != null) return false
        val cc = curClass()
        if (cc != null && (cc.propsByName.containsKey(first) || checker.findMethod(cc, first) != null)) return false
        val k = checker.topKey(first, e.loc)
        return !(checker.topLevel.globals.containsKey(k) || checker.topLevel.classes.containsKey(k) || checker.topLevel.funs.containsKey(k) ||
            checker.topLevel.genericClasses.containsKey(k) || checker.topLevel.genericFuns.containsKey(k))
    }

    private fun resolveEnumReceiver(recv: Expr): ClassSym? {
        if (recv is MemberExpr && isPackageRef(recv.receiver)) {
            val qc = checker.topLevel.classes["${dottedPath(recv.receiver)}.${recv.name}"]
            return if (qc != null && qc.isEnum) qc else null
        }
        if (recv !is NameExpr) return null
        if (lookupLocal(recv.name) != null) return null
        val cc = curClass()
        if (cc != null && cc.propsByName.containsKey(recv.name)) return null
        val rk = checker.topKey(recv.name, recv.loc)
        if (checker.topLevel.globals.containsKey(rk)) return null
        val c = checker.topLevel.classes[rk]
        if (c != null && c.isEnum) return c
        return null
    }

    private fun checkMember(m: MemberExpr): SemType {
        if (!m.safe && isPackageRef(m.receiver)) {
            val q = NameExpr(m.nameLoc, "${dottedPath(m.receiver)}.${m.name}")
            m.qualified = q
            val qt = checkExpr(q, null)
            m.mutates = q.mutates
            return qt
        }
        val ec = resolveEnumReceiver(m.receiver)
        if (ec != null) {
            checker.checkTopAccess(ec.fileId, ec.isPrivate, ec.name, m.receiver.loc)
            m.receiver.type = ec.type
            if (m.safe) {
                error(m.nameLoc, "safe access '?.' cannot be used on enum class '${ec.name}'")
                return tc.errorT
            }
            if (m.name == "entries") {
                m.enumGlobal = ec.entriesGlobal
                return ec.entriesGlobal!!.type!!
            }
            val eg = ec.enumEntriesByName[m.name]
            if (eg != null) {
                m.enumGlobal = eg
                return ec.type
            }
            error(m.nameLoc, "unresolved enum entry '${m.name}' on '${ec.name}'")
            return tc.errorT
        }
        val rt = checkExpr(m.receiver)
        m.mutates = m.receiver.mutates
        if (rt.isError()) return tc.errorT
        if (rt.isNothing()) return tc.nothingT
        if (!m.safe && rt.nullable) {
            nullableReceiverError(m.nameLoc, rt)
            return tc.errorT
        }
        val base = tc.nonNull(rt)
        if (!base.isRef() && !rt.nullable) m.safe = false
        var t: SemType? = null
        val c = checker.classOf(base)
        if (c != null) {
            val prop = checker.findProp(c, m.name)
            if (prop != null) {
                m.prop = prop
                checkMemberAccess(prop.owner, prop.isPrivate, prop.name, m.nameLoc)
                if (m.receiver is ThisExpr) checkInitialized(prop, m.nameLoc)
                t = ensureType(prop, m.nameLoc)
            } else if (checker.findMethod(c, m.name) != null) {
                error(m.nameLoc, "'${m.name}' is a method; call it with '()'")
                return tc.errorT
            }
        } else if (base.isKind(SemTypeKind.Char) && m.name == "code") {
            m.builtin = Builtin.CharCode
            t = tc.intT
        } else if (base.isKind(SemTypeKind.String) && m.name == "length") {
            m.builtin = Builtin.StringLength
            t = tc.intT
        } else if (base.isKind(SemTypeKind.Array) && (m.name == "size" || m.name == "lastIndex")) {
            m.builtin = if (m.name == "size") Builtin.ArraySize else Builtin.ArrayLastIndex
            t = tc.intT
        } else if (base.isKind(SemTypeKind.Array) && m.name == "indices") {
            error(m.nameLoc, "'indices' can only be used as a 'for' loop iterable (for now)")
            return tc.errorT
        }
        if (t == null) {
            error(m.nameLoc, "unresolved reference '${m.name}' on ${rt.name()}")
            return tc.errorT
        }
        return if (m.safe) safeResult(t, m.nameLoc) else t
    }

    private fun isArrayMethod(n: String): Boolean = n == "unsafeFreeze" || n == "toImmutableArray" || n == "toArray"

    // The conversions between the array types. `unsafeFreeze` makes the array
    // itself immutable without a copy; nothing checks that it is not written
    // through an older reference afterwards.
    private fun checkArrayMethod(m: MemberCallExpr, rt: SemType, base: ArrayType): SemType {
        for (a in m.args) checkExpr(a)
        if (!m.typeArgs.isEmpty()) {
            error(m.nameLoc, "'${m.name}' does not take type arguments")
            return tc.errorT
        }
        if (!m.args.isEmpty()) {
            error(m.nameLoc, "'${m.name}' expects 0 arguments")
            return tc.errorT
        }
        if (rt.nullable && !m.safe) {
            nullableReceiverError(m.nameLoc, rt)
            return tc.errorT
        }
        var kind = ArrayKind.Immutable
        if (m.name == "toArray") {
            m.builtin = Builtin.ArrayToArray
            kind = ArrayKind.Mutable
        } else if (m.name == "toImmutableArray") {
            m.builtin = Builtin.ArrayToImmutable
        } else {
            if (base.arrayKind != ArrayKind.Mutable) {
                error(m.nameLoc, "'unsafeFreeze' needs an Array, found ${rt.name()}; use 'toImmutableArray()'")
                return tc.errorT
            }
            m.builtin = Builtin.ArrayFreeze
        }
        val result = tc.arrayOfKind(base.elem, kind)
        return if (m.safe) safeResult(result, m.nameLoc) else result
    }

    private fun checkMemberCall(m: MemberCallExpr, expected: SemType?): SemType {
        if (!m.safe && !m.infix && isPackageRef(m.receiver)) {
            val q = CallExpr(m.nameLoc, "${dottedPath(m.receiver)}.${m.name}", m.typeArgs, m.args)
            m.qualified = q
            val qt = checkExpr(q, expected)
            m.mutates = q.mutates
            return qt
        }
        if (m.receiver is SuperExpr) {
            if (m.safe) {
                error(m.nameLoc, "safe call '?.' cannot be used on 'super'")
                return tc.errorT
            }
            val cc = curClass()
            val par = if (cc != null) cc.parent else null
            if (cc == null || par == null) {
                for (a in m.args) checkExpr(a)
                error(m.receiver.loc, if (cc == null) "'super' is only allowed inside a class"
                                      else "class '${cc.name}' has no superclass")
                return tc.errorT
            }
            m.receiver.type = par.type
            val supers = checker.methodsNamed(par, m.name)
            var fn = checker.findMethod(par, m.name)
            var argsChecked = false
            if (supers.size() > 1 || (fn == null && supers.size() == 1 && !supers[0].fn.ownTypeParams.isEmpty())) {
                val r = genericCall.chooseOverload(this, m.name, m.nameLoc, m.typeArgs, m.args, supers, expected) ?: return tc.errorT
                fn = r.fn
                argsChecked = r.argsChecked
            }
            if (fn == null) {
                for (a in m.args) checkExpr(a)
                error(m.nameLoc, if (par === prog.anyClass) "class '${cc.name}' has no superclass with a method '${m.name}'"
                                 else "unresolved method '${m.name}' on superclass")
                return tc.errorT
            }
            checkMemberAccess(fn.owner!!, fn.isPrivate, fn.name, m.nameLoc)
            if (fn.isAbstract) {
                if (!argsChecked) for (a in m.args) checkExpr(a)
                error(m.nameLoc, "cannot call abstract method via 'super'")
                return tc.errorT
            }
            m.isSuperCall = true
            captureThis()
            m.fn = fn
            m.dispatchOwner = par
            val res = if (argsChecked) checkCheckedArgs(m.nameLoc, m.args, fn.params, fn.name, tc.unitT)
                      else checkArgsList(m.nameLoc, m.args, fn.params, fn.name, tc.unitT)
            for (a in m.args) if (a.mutates) m.mutates = true
            val ret = ensureReturnType(fn, m.nameLoc)
            if (res.isError() || res.isNothing()) return res
            return ret
        }

        val rt = checkExpr(m.receiver)
        m.mutates = m.receiver.mutates
        val base = tc.nonNull(rt)
        // A method of a struct stored in place may write it through `this`
        // (directly or via a `ref var` alias), so earlier reads must be saved.
        if (base.kind == SemTypeKind.Struct && isMutablePlace(m.receiver)) m.mutates = true
        if (!base.isRef() && !rt.nullable) m.safe = false
        var c = checker.classOf(base)
        // A method std declares on a primitive; its builtin methods are below.
        if (c == null && (!rt.nullable || m.safe)) c = checker.primitiveClassWith(base, m.name)
        if (c != null && !rt.isError()) {
            val ms = checker.methodsNamed(c, m.name)
            if (ms.size() > 1) {
                val before = fnState().facts.copy()
                val expHint = if (m.safe) null else expected
                val r = genericCall.chooseOverload(this, m.name, m.nameLoc, m.typeArgs, m.args, ms, expHint)
                if (r == null) return tc.errorT
                val ofn = r.fn
                checkMemberAccess(ofn.owner!!, ofn.isPrivate, ofn.name, m.nameLoc)
                m.fn = ofn
                m.dispatchOwner = if (ofn.ownTypeParams.isEmpty() && ofn.ownTypeArgs.isEmpty()) c else ofn.owner
                val res = if (r.argsChecked) checkCheckedArgs(m.nameLoc, m.args, ofn.params, ofn.name, tc.unitT)
                          else checkArgsList(m.nameLoc, m.args, ofn.params, ofn.name, tc.unitT)
                if (m.safe) fnState().facts = checker.intersectFacts(before, fnState().facts)
                for (a in m.args) if (a.mutates) m.mutates = true
                val ret = ensureReturnType(ofn, m.nameLoc)
                if (!m.safe && rt.nullable) {
                    nullableReceiverError(m.nameLoc, rt)
                    return tc.errorT
                }
                if (res.isError()) return res
                if (res.isNothing() && !m.safe) return res
                return if (m.safe) safeResult(ret, m.nameLoc) else ret
            }
            val gmOwner = checker.findGenericMethodOwner(c, m.name)
            if (gmOwner != null) {
                val tpl = gmOwner.genericMethods[m.name]!!
                checkMemberAccess(gmOwner, tpl.isPrivate, tpl.name, m.nameLoc)
                val pnodes = ArrayList<TypeNode>()
                for (p in tpl.params) pnodes.add(p.typeNode)
                val before = fnState().facts.copy()
                val expHint = if (m.safe) null else expected
                val tr = genericCall.resolveOrInferTypeArgs(this, tpl.name, m.nameLoc, tpl.typeParams, pnodes, tpl.retType, null, m.typeArgs, m.args, expHint, gmOwner.typeEnv, null)
                if (m.safe) fnState().facts = checker.intersectFacts(before, fnState().facts)
                val targs = tr.args ?: return tc.errorT
                val gfn = checker.instantiateFun(tpl, gmOwner, targs, m.nameLoc) ?: return tc.errorT
                m.fn = gfn
                m.dispatchOwner = gmOwner
                val res = if (tr.argsChecked) checkCheckedArgs(m.nameLoc, m.args, gfn.params, gfn.name, tc.unitT)
                          else checkArgsList(m.nameLoc, m.args, gfn.params, gfn.name, tc.unitT)
                if (m.safe && !tr.argsChecked) fnState().facts = checker.intersectFacts(before, fnState().facts)
                for (a in m.args) if (a.mutates) m.mutates = true
                val ret = ensureReturnType(gfn, m.nameLoc)
                if (!m.safe && rt.nullable) {
                    nullableReceiverError(m.nameLoc, rt)
                    return tc.errorT
                }
                if (res.isError()) return res
                if (res.isNothing() && !m.safe) return res
                return if (m.safe) safeResult(ret, m.nameLoc) else ret
            }
            val fn = checker.findMethod(c, m.name)
            if (fn == null) {
                val prop = checker.findProp(c, m.name)
                if (prop != null) {
                    checkMemberAccess(prop.owner, prop.isPrivate, prop.name, m.nameLoc)
                    if (m.receiver is ThisExpr) checkInitialized(prop, m.nameLoc)
                    val pt = ensureType(prop, m.nameLoc)
                    if (tc.nonNull(pt).isKind(SemTypeKind.Func)) {
                        m.mutates = true
                        if (!m.typeArgs.isEmpty()) {
                            for (a in m.args) checkExpr(a)
                            error(m.nameLoc, "'${m.name}' does not take type arguments")
                            return tc.errorT
                        }
                        if (pt.nullable) {
                            for (a in m.args) checkExpr(a)
                            error(m.nameLoc, "cannot directly invoke nullable function property '${m.name}' of " +
                                "type ${pt.name()}; use '?.invoke(...)' or '!!'")
                            return tc.errorT
                        }
                        m.prop = prop
                        m.closureType = pt
                        val before = fnState().facts.copy()
                        val res = checkFuncCallArgs(m.nameLoc, m.args, pt, m.name)
                        if (m.safe) fnState().facts = checker.intersectFacts(before, fnState().facts)
                        if (!m.safe && rt.nullable) {
                            nullableReceiverError(m.nameLoc, rt)
                            return tc.errorT
                        }
                        if (res.isError()) return res
                        if (res.isNothing() && !m.safe) return res
                        return if (m.safe) safeResult(res, m.nameLoc) else res
                    }
                    for (a in m.args) checkExpr(a)
                    error(m.nameLoc, "'${m.name}' is a property of ${c.prettyName()}, not a method")
                } else {
                    for (a in m.args) checkExpr(a)
                    error(m.nameLoc, "unresolved reference '${m.name}' on ${rt.name()}")
                }
                return tc.errorT
            }
            if (!m.typeArgs.isEmpty()) {
                for (a in m.args) checkExpr(a)
                error(m.nameLoc, "'${m.name}' does not take type arguments")
                return tc.errorT
            }
            checkMemberAccess(fn.owner!!, fn.isPrivate, fn.name, m.nameLoc)
            m.fn = fn
            m.dispatchOwner = c
            val before = fnState().facts.copy()
            val res = checkArgsList(m.nameLoc, m.args, fn.params, fn.name, tc.unitT)
            if (m.safe) fnState().facts = checker.intersectFacts(before, fnState().facts)
            for (a in m.args) if (a.mutates) m.mutates = true
            val ret = ensureReturnType(fn, m.nameLoc)
            if (!m.safe && rt.nullable) {
                nullableReceiverError(m.nameLoc, rt)
                return tc.errorT
            }
            if (res.isError()) return res
            if (res.isNothing() && !m.safe) return res
            return if (m.safe) safeResult(ret, m.nameLoc) else ret
        }

        if (base.isKind(SemTypeKind.Func) && !rt.isError() && m.name == "invoke") {
            m.mutates = true
            if (!m.typeArgs.isEmpty()) {
                for (a in m.args) checkExpr(a)
                error(m.nameLoc, "'invoke' does not take type arguments")
                return tc.errorT
            }
            m.builtin = Builtin.ClosureInvoke
            m.closureType = base
            val before = fnState().facts.copy()
            val res = checkFuncCallArgs(m.nameLoc, m.args, base, "invoke")
            if (m.safe) fnState().facts = checker.intersectFacts(before, fnState().facts)
            if (rt.isNothing()) return tc.nothingT
            if (!m.safe && rt.nullable) {
                nullableReceiverError(m.nameLoc, rt)
                return tc.errorT
            }
            if (res.isError()) return res
            if (res.isNothing() && !m.safe) return res
            return if (m.safe) safeResult(res, m.nameLoc) else res
        }

        if (base is ArrayType && !rt.isError() && isArrayMethod(m.name)) return checkArrayMethod(m, rt, base)
        if (base is ArrayType && !rt.isError() && m.name == "asRef") return checkStructView(m, rt, base)

        // Built-in primitive methods
        val n = m.name
        val isShift = n == "shl" || n == "shr" || n == "ushr"
        for (a in m.args) {
            val hint = if (isShift) tc.intT else if (tc.nonNull(rt).isIntegral()) tc.nonNull(rt) else null
            checkExpr(a, hint)
            if (a.mutates) m.mutates = true
        }
        if (rt.isError()) return tc.errorT
        for (a in m.args) if (a.type.isError()) return tc.errorT
        if (rt.isNothing()) return tc.nothingT
        for (a in m.args) if (a.type.isNothing()) return tc.nothingT
        if (rt.nullable && !m.safe) {
            nullableReceiverError(m.nameLoc, rt)
            return tc.errorT
        }
        val pt = tc.nonNull(rt)
        val isCh = pt.isKind(SemTypeKind.Char)
        val conversion = conversionBuiltin(n)
        if (conversion != null) {
            // Every integer converts to every integer type and to Double;
            // Double only to the 32- and 64-bit ones.
            val fromDouble = pt.isKind(SemTypeKind.Double) && (n == "toInt" || n == "toLong" ||
                n == "toUInt" || n == "toULong" || n == "toDouble")
            if (pt.isInteger() || isCh || fromDouble) {
                if (m.args.size() != 0) {
                    error(m.nameLoc, "'$n' expects 0 arguments")
                    return tc.errorT
                }
                m.builtin = conversion
                return primitiveResult(m, conversionResult(conversion))
            }
        }
        if (n == "toChar" && (pt.isKind(SemTypeKind.Int) || isCh)) {
            if (m.args.size() != 0) return tc.errorT
            m.builtin = Builtin.ToChar
            return primitiveResult(m, tc.charT)
        }
        if (n == "inv" && pt.isIntegral()) {
            if (m.args.size() != 0) return tc.errorT
            m.builtin = Builtin.Inv
            return primitiveResult(m, pt)
        }
        if (n == "not" && pt.isKind(SemTypeKind.Boolean)) {
            if (m.args.size() != 0) return tc.errorT
            m.builtin = Builtin.Not
            return primitiveResult(m, pt)
        }
        if ((n == "and" || n == "or" || n == "xor") && (pt.isIntegral() || pt.isKind(SemTypeKind.Boolean))) {
            if (m.args.size() != 1 || !require(m.args[0], pt)) return tc.errorT
            m.builtin = if (n == "and") Builtin.And else if (n == "or") Builtin.Or else Builtin.Xor
            return primitiveResult(m, pt)
        }
        if (isShift && pt.isIntegral() && !(n == "ushr" && pt.isUnsigned())) {
            if (m.args.size() != 1 || !require(m.args[0], tc.intT)) return tc.errorT
            m.builtin = if (n == "shl") Builtin.Shl else if (n == "shr") Builtin.Shr else Builtin.Ushr
            return primitiveResult(m, pt)
        }
        if (m.infix)
            error(m.nameLoc, "unresolved infix function '$n' for ${rt.name()}")
        else
            error(m.nameLoc, "unresolved reference '$n' on ${rt.name()}")
        return tc.errorT
    }

    // `x?.toLong()` on an `Int?` gives `Long?`.
    private fun primitiveResult(m: MemberCallExpr, t: SemType): SemType =
        if (m.safe) safeResult(t, m.nameLoc) else t

    private fun conversionResult(b: Builtin): SemType = when (b) {
        Builtin.ToByte -> tc.byteT
        Builtin.ToUByte -> tc.ubyteT
        Builtin.ToShort -> tc.shortT
        Builtin.ToUShort -> tc.ushortT
        Builtin.ToInt -> tc.intT
        Builtin.ToUInt -> tc.uintT
        Builtin.ToLong -> tc.longT
        Builtin.ToULong -> tc.ulongT
        else -> tc.doubleT
    }

    private fun checkIndex(x: IndexExpr): SemType {
        val tt = checkExpr(x.target)
        if (tt.isError()) {
            checkExpr(x.index)
            x.mutates = x.target.mutates || x.index.mutates
            return tc.errorT
        }
        if (tt.isNothing()) {
            checkExpr(x.index)
            x.mutates = x.target.mutates || x.index.mutates
            return tc.nothingT
        }
        if (tt.nullable) {
            checkExpr(x.index)
            nullableReceiverError(x.loc, tt)
            return tc.errorT
        }
        if (tt.isKind(SemTypeKind.String)) {
            checkExpr(x.index, tc.intT)
            x.mutates = x.target.mutates || x.index.mutates
            error(x.loc, "indexing a String is not supported yet (there is no Char type)")
            return tc.errorT
        }
        if (tt is ArrayType) {
            val it = checkExpr(x.index, tc.intT)
            x.mutates = x.target.mutates || x.index.mutates
            val p = binaryRules.poisonedPair(tt, it)
            if (p != null) return p
            if (!require(x.index, tc.intT)) return tc.errorT
            return tt.elem
        }
        val c = if (tt.isStruct()) null else checker.classOf(tt)
        if (c != null) {
            val getFn = checker.findByArity(c, "get", 1)
            if (getFn != null && getFn.params.size() == 1) {
                checkMemberAccess(getFn.owner!!, getFn.isPrivate, getFn.name, x.loc)
                val idxWant = getFn.params[0].type
                val it = checkExpr(x.index, idxWant)
                x.mutates = x.target.mutates || x.index.mutates
                val p = binaryRules.poisonedPair(tt, it)
                if (p != null) return p
                if (!require(x.index, idxWant)) return tc.errorT
                x.getFn = getFn
                x.dispatchOwner = c
                return ensureReturnType(getFn, x.loc)
            }
        }
        checkExpr(x.index)
        error(x.loc, "a value of type ${tt.name()} cannot be indexed")
        return tc.errorT
    }

    private fun checkNotNull(e: NotNullExpr, expected: SemType?): SemType {
        val t = checkExpr(e.operand, if (expected != null) tc.nullable(expected) else null)
        e.mutates = e.operand.mutates
        if (t.isError()) return tc.errorT
        if (t.isNothing()) return tc.nothingT
        if (t.isKind(SemTypeKind.Null)) return tc.nothingT
        val v = localOf(e.operand)
        if (v != null) checker.narrowNonNull(fnState().facts, v)
        return tc.nonNull(t)
    }

    private fun checkElvis(e: ElvisExpr, expected: SemType?): SemType {
        var lt = checkExpr(e.lhs, if (expected != null) tc.nullable(expected) else null)
        // An `Int?` or `P?` where `Any` is wanted is boxed first, keeping null.
        // (Also when a smart cast has made it non-null.)
        if (expected != null && !lt.isKind(SemTypeKind.Null) && checker.boxes(tc.nonNull(lt), expected)) {
            require(e.lhs, if (lt.nullable) tc.nullable(expected) else expected)
            lt = e.lhs.type
        }
        val afterLhs = fnState().facts.copy()
        val hint = if (expected != null) expected
            else if (lt.isRef() || lt.isPrimitiveKind() || lt.kind == SemTypeKind.Struct) tc.nonNull(lt) else null
        val rt = checkExpr(e.rhs, hint)
        e.mutates = e.lhs.mutates || e.rhs.mutates
        if (rt.isNothing()) {
            fnState().facts = afterLhs
            val v = localOf(e.lhs)
            if (v != null) checker.narrowNonNull(fnState().facts, v)
        } else {
            fnState().facts = checker.intersectFacts(afterLhs, fnState().facts)
        }
        if (lt.isError() || rt.isError()) return tc.errorT
        if (lt.isNothing()) return lt
        if (lt.isKind(SemTypeKind.Null)) return rt
        return unify(tc.nonNull(lt), boxBranch(e.rhs, rt, hint), e.loc, "'?:'")
    }

    // `is` and `as` test the box, so a struct smart cast is taken back.
    private fun checkBoxOperand(operand: Expr): SemType {
        val t = checkExpr(operand)
        val v = localOf(operand)
        if (t.nullable || v == null || !checker.boxes(t, v.type)) return t
        operand.type = v.type
        return v.type
    }

    // Rejects a type test `kw` (`is` or `as`) of a value of type `ot` against `tt`,
    // returning the poisoned result type; null when the test is valid.
    // `is`, `as` and `when` branches share it.
    private fun checkTypeTest(kw: String, loc: SourceLoc, targetLoc: SourceLoc, ot: SemType, tt: SemType): SemType? {
        val p = binaryRules.poisonedPair(ot, tt)
        if (p != null) return p
        if (!ot.isRef()) {
            error(loc, "'${kw}' requires a reference operand, found ${ot.name()}")
            return tc.errorT
        }
        if (!tt.nullable && (tt.kind == SemTypeKind.Struct || tt.isPrimitiveKind())) {  // the box is tested
            if (!checker.boxes(tt, ot)) {
                error(loc, "incompatible types: ${ot.name()} is never ${tt.name()}")
                return tc.errorT
            }
        } else if (!tt.isRef() || tt.isKind(SemTypeKind.Null)) {
            error(targetLoc, "'${kw}' target must be a reference type, found ${tt.name()}")
            return tc.errorT
        }
        return null
    }

    private fun checkIs(e: IsExpr): SemType {
        val ot = checkBoxOperand(e.operand)
        e.mutates = e.operand.mutates
        val tt = checker.resolveTestType(e.target, ot)
        e.targetType = tt
        val p = checkTypeTest("is", e.loc, e.target.loc, ot, tt)
        if (p != null) return p
        return tc.boolT
    }

    private fun checkCast(e: CastExpr): SemType {
        val ot = checkBoxOperand(e.operand)
        e.mutates = e.operand.mutates
        val tt = checker.resolveTestType(e.target, ot)
        e.targetType = tt
        val p = checkTypeTest("as", e.loc, e.target.loc, ot, tt)
        if (p != null) return p
        if (!e.safe && !tt.nullable) {
            val v = localOf(e.operand)
            if (v != null) checker.narrowFact(fnState().facts, v, tt)
        }
        return if (e.safe) tc.nullable(tt) else tt
    }

    private fun isRangeElem(t: SemType): Boolean = t.isIntegral() || t.isKind(SemTypeKind.Char)

    private fun checkRange(r: RangeExpr, allowStep: Boolean): SemType {
        val (st, et) = checkOperands(r.start, r.end)
        r.mutates = r.start.mutates || r.end.mutates
        var elem = tc.errorT
        val p = binaryRules.poisonedPair(st, et)
        if (p != null) {
            elem = p
        } else if (st !== et || !isRangeElem(st)) {
            error(r.loc, "range bounds must both be Int, UInt, Long, ULong or Char")
            elem = tc.errorT
        } else {
            elem = st
        }
        val stepExpr = r.step
        if (stepExpr != null) {
            val stepWant = if (elem.isKind(SemTypeKind.Char)) tc.intT else if (elem.isIntegral()) elem else null
            val stt = checkExpr(stepExpr, stepWant)
            r.mutates = r.mutates || stepExpr.mutates
            if (!allowStep) {
                error(startOf(stepExpr), "'in' checks on stepped progressions are not supported")
                elem = tc.errorT
            } else if (stepWant != null && !require(stepExpr, stepWant)) {
                elem = tc.errorT
            } else if (stepExpr is IntLitExpr && !stt.isError() && (stepExpr.negative || stepExpr.magnitude == 0L)) {
                error(stepExpr.loc, "step must be positive")
                elem = tc.errorT
            } else if (stt.isNothing() && !elem.isError()) {
                elem = tc.nothingT
            }
        }
        r.type = if (isRangeElem(elem)) tc.rangeOf(elem) else elem
        return elem
    }

    private fun checkBody(body: Expr, expected: SemType?, used: Boolean): SemType {
        if (body is BlockExpr) return checkExpr(body, expected, used)
        pushScope()
        val t = checkExpr(body, expected, used)
        popScope()
        return t
    }

    // The type of an `if`, `when` or `?:` branch: a struct where `Any` is
    // expected is boxed there, so it can join the other branches.
    private fun boxBranch(body: Expr, t: SemType, expected: SemType?): SemType {
        if (expected == null || !checker.boxes(t, expected)) return t
        require(body, expected)
        return body.type
    }

    private fun checkIf(e: IfExpr, expected: SemType?, used: Boolean): SemType {
        e.usedAsValue = used
        val fl = checkCondFlow(e.cond)
        fnState().facts = fl.t
        val tt = checkBody(e.thenBranch, expected, used)
        val thenEnd = fnState().facts
        fnState().facts = fl.f
        val eb = e.elseBranch
        val et = if (eb != null) checkBody(eb, expected, used) else null
        val elseEnd = fnState().facts
        if (tt.isNothing()) fnState().facts = elseEnd
        else if (et != null && et.isNothing()) fnState().facts = thenEnd
        else fnState().facts = checker.intersectFacts(thenEnd, elseEnd)
        e.mutates = e.cond.mutates || e.thenBranch.mutates || (eb != null && eb.mutates)
        if (e.cond.type.isNothing()) return tc.nothingT
        if (!used) return if (et != null && tt.isNothing() && et.isNothing()) tc.nothingT else tc.unitT
        if (et == null) {
            error(e.loc, "'if' must have both main and 'else' branches if used as an expression")
            return tc.errorT
        }
        return unify(boxBranch(e.thenBranch, tt, expected), boxBranch(eb!!, et, expected), e.loc, "'if'")
    }

    // The direct subclasses of sealed class `s` for the exhaustiveness check. A
    // generic subclass counts as the instance that `s` fixes its arguments to
    // (`is Fail` on an Outcome<Int> covers Fail<Int>, though no one has made it
    // yet). Null if a generic subclass has a type argument that `s` does not fix:
    // then the check cannot see all of them, and needs an `else`.
    private fun sealedSubsOf(s: ClassSym): ArrayList<ClassSym>? {
        val tpl = s.genericDef ?: return s.sealedSubclasses
        val out = ArrayList<ClassSym>()
        for (c in s.sealedSubclasses) {
            if (c.genericDef == null) out.add(c)
        }
        for (t in tpl.sealedGenericSubs) {
            val binds = HashMap<TypeParamSym, SemType>()
            if (!checker.bindFromSupertypes(t, s, binds)) continue  // not a subclass of this instance
            val args = ArrayList<SemType>()
            for (tp in t.typeParams) {
                val b = binds[tp] ?: return null
                args.add(b)
            }
            out.add(checker.instantiateClass(t.decl, args, t.decl.loc) ?: return null)
        }
        return out
    }

    private fun isSealedCovered(s: ClassSym, covered: HashSet<ClassSym>): Boolean {
        if (covered.contains(s)) return true
        if (s.isSealed) {
            val subs = sealedSubsOf(s) ?: return false
            if (!subs.isEmpty()) {
                for (sub in subs) {
                    if (!isSealedCovered(sub, covered)) return false
                }
                return true
            }
        }
        return false
    }

    private fun checkWhen(e: WhenExpr, expected: SemType?, used: Boolean): SemType {
        e.usedAsValue = used
        pushScope()
        var subject: SemType? = null
        var subjectLocal: VarSym? = null
        val sv = e.subjectVar
        val se = e.subject
        if (sv != null) {
            checkVarDecl(sv)
            subject = if (sv.sym != null) sv.sym!!.type else tc.errorT
            subjectLocal = sv.sym
            e.mutates = sv.init.mutates
        } else if (se != null) {
            subject = checkExpr(se)
            subjectLocal = localOf(se)
            e.mutates = se.mutates
        }
        // As for `is`: a local narrowed from a box to its value is tested through the box.
        var testSubject = subject
        if (subject != null && subjectLocal != null && !subject.nullable && checker.boxes(subject, subjectLocal.type)) {
            testSubject = subjectLocal.type
            e.testBox = subjectLocal
        }
        var hasElse = false
        var hasTrue = false
        var hasFalse = false
        var coveredNull = false
        val coveredEnums = HashSet<GlobalSym>()
        val coveredSealed = HashSet<ClassSym>()
        var subjectCls: ClassSym? = null
        if (subject != null && subject is ClassType) subjectCls = subject.cls
        val isEnumSub = subjectCls != null && subjectCls.isEnum
        val isSealedSub = subjectCls != null && subjectCls.isSealed
        var result: SemType? = null
        var allNothing = true
        var next = fnState().facts.copy()
        var joined: Facts? = null

        for (i in 0 until e.branches.size()) {
            val br = e.branches[i]
            fnState().facts = next.copy()
            if (br.isElse) {
                if (hasElse) error(br.loc, "'when' can have only one 'else' branch")
                else if (i + 1 != e.branches.size()) error(br.loc, "'else' must be the last branch of 'when'")
                hasElse = true
            }
            var bodyFacts: Facts? = null
            for (c in br.conds) {
                if (c.kind == WhenCondKind.Is || c.kind == WhenCondKind.NotIs) {
                    val tt = checker.resolveTestType(c.typeTarget!!, testSubject)
                    c.resolvedType = tt
                    if (testSubject != null) {
                        checkTypeTest("is", c.typeTarget!!.loc, c.typeTarget!!.loc, testSubject, tt)
                    }
                    val condTrue = fnState().facts.copy()
                    if (subjectLocal != null && !tt.isError() && !tt.nullable) {
                        if (c.kind == WhenCondKind.Is) checker.narrowFact(condTrue, subjectLocal, tt)
                        else checker.narrowFact(fnState().facts, subjectLocal, tt)
                    }
                    if (c.kind == WhenCondKind.Is && isSealedSub && tt.isKind(SemTypeKind.Class) && !tt.nullable) {
                        coveredSealed.add((tt as ClassType).cls)
                    }
                    bodyFacts = if (bodyFacts != null) checker.intersectFacts(bodyFacts, condTrue) else condTrue
                } else if (c.kind != WhenCondKind.Value) {
                    val ce = c.expr!!
                    if (subject == null) {
                        checkExpr(ce)
                        error(br.loc, "'in' conditions require a 'when' subject")
                    } else if (ce !is RangeExpr) {
                        checkExpr(ce)
                        error(startOf(ce), "expected a range after 'in' (for now)")
                    } else {
                        val elem = checkRange(ce, false)
                        if (binaryRules.poisonedPair(elem, subject) == null && elem !== subject)
                            error(startOf(ce), "incompatible types: ${subject.name()} subject and " +
                                "${ce.type.name()} condition")
                    }
                    bodyFacts = if (bodyFacts != null) checker.intersectFacts(bodyFacts, fnState().facts.copy()) else fnState().facts.copy()
                    e.mutates = e.mutates || ce.mutates
                } else if (subject != null) {
                    val ce = c.expr!!
                    val t = checkLiteralOperand(ce, subject)
                    val compat = t === subject ||
                        (subject.isValueOptional() && (t.isKind(SemTypeKind.Null) || t === tc.nonNull(subject))) ||
                        (subject.isKind(SemTypeKind.String) &&
                         (t.isKind(SemTypeKind.String) || (subject.nullable && t.isKind(SemTypeKind.Null)))) ||
                        (subject.isKind(SemTypeKind.Class) && (checker.assignable(t, subject) || checker.assignable(subject, t))) ||
                        (subject.isKind(SemTypeKind.Any) && subject.nullable && t.isKind(SemTypeKind.Null))
                    val anyRefs = subject.isRef() && t.isRef()  // unrelated: unequal
                    if (anyRefs && !t.isKind(SemTypeKind.Null)) {
                        c.equality = checker.equalityOf(tc.nonNull(subject), tc.nonNull(t))
                    }
                    if (binaryRules.poisonedPair(t, subject) == null && !compat && !anyRefs)
                        error(startOf(ce), "incompatible types: ${subject.name()} subject and ${t.name()} " +
                            "condition")
                    if (ce is BoolLitExpr && subject.isKind(SemTypeKind.Boolean)) {
                        if (ce.value) hasTrue = true else hasFalse = true
                    }
                    if (ce is NullLitExpr) {
                        coveredNull = true
                        if (subjectLocal != null) checker.narrowNonNull(fnState().facts, subjectLocal)
                    } else if (isEnumSub && ce is MemberExpr) {
                        val eg = ce.enumGlobal
                        if (eg != null && eg.enumOwner === subjectCls && !eg.isEnumEntriesArray) {
                            coveredEnums.add(eg)
                        }
                    }
                    bodyFacts = if (bodyFacts != null) checker.intersectFacts(bodyFacts, fnState().facts.copy()) else fnState().facts.copy()
                    e.mutates = e.mutates || ce.mutates
                } else {
                    val ce = c.expr!!
                    val fl = checkCondFlow(ce)
                    bodyFacts = if (bodyFacts != null) checker.intersectFacts(bodyFacts, fl.t) else fl.t
                    fnState().facts = fl.f
                    e.mutates = e.mutates || ce.mutates
                }
            }
            next = fnState().facts.copy()
            if (bodyFacts != null) fnState().facts = bodyFacts
            var bt = checkBody(br.body, expected, used)
            if (used) bt = boxBranch(br.body, bt, expected)
            if (!bt.isNothing()) {
                val jf = joined
                joined = if (jf != null) checker.intersectFacts(jf, fnState().facts) else fnState().facts.copy()
                allNothing = false
            }
            e.mutates = e.mutates || br.body.mutates
            if (used) {
                val r = result
                result = if (r != null) unify(r, bt, br.loc, "'when'") else bt
            }
        }
        popScope()

        val enumExh = isEnumSub && coveredEnums.size() == subjectCls!!.enumEntries.size() && (!subject!!.nullable || coveredNull)
        val sealedExh = isSealedSub && isSealedCovered(subjectCls!!, coveredSealed) && (!subject!!.nullable || coveredNull)
        val exhaustive = hasElse || (hasTrue && hasFalse) || enumExh || sealedExh
        if (!exhaustive) {
            val jf = joined
            joined = if (jf != null) checker.intersectFacts(jf, next) else next
        }
        fnState().facts = joined ?: next
        if (!used) return if (exhaustive && allNothing && !e.branches.isEmpty()) tc.nothingT else tc.unitT
        if (!exhaustive) {
            error(e.loc, "'when' expression must be exhaustive; add an 'else' branch")
            return tc.errorT
        }
        return result ?: tc.unitT
    }

    private fun checkBlock(b: BlockExpr, expected: SemType?, used: Boolean, newScope: Boolean): SemType {
        if (newScope) pushScope()
        var terminates = false
        var value = tc.unitT
        for (i in 0 until b.stmts.size()) {
            val s = b.stmts[i]
            val last = i + 1 == b.stmts.size()
            if (last && used && s is ExprStmt) {
                value = checkExpr(s.expr, expected)
                b.mutates = b.mutates || s.expr.mutates
                if (value.isNothing()) terminates = true
                if (value.isKind(SemTypeKind.Range)) value = tc.errorT
                continue
            }
            if (checkStmt(s)) terminates = true
            b.mutates = b.mutates || stmtMutates(s)
        }
        if (newScope) popScope()
        val t = if (terminates) tc.nothingT else value
        b.type = t
        return t
    }

    private fun stmtMutates(s: Stmt): Boolean = when (s) {
        is ExprStmt -> s.expr.mutates
        is VarDeclStmt -> s.init.mutates
        is DestructureStmt -> s.init.mutates
        else -> true
    }

    private fun checkReturn(r: ReturnExpr): SemType {
        val st = fnState()
        if (st.lambda != null) {
            st.hadExplicitReturn = true
            val rv = r.value
            val exp = st.expectedRet
            if (exp != null) {
                if (rv != null) {
                    checkExpr(rv, exp)
                    r.mutates = rv.mutates
                    require(rv, exp)
                } else if (!exp.isUnit() && !exp.isError()) {
                    error(r.loc, "this lambda must return a value of type ${exp.name()}")
                }
            } else if (rv != null) {
                val t = checkExpr(rv, st.inferredRet)
                r.mutates = rv.mutates
                if (!t.isNothing() && !t.isError()) {
                    val ir = st.inferredRet
                    st.inferredRet = if (ir != null) unify(ir, t, r.loc, "'return'") else t
                }
            } else {
                val ir = st.inferredRet
                if (ir == null) st.inferredRet = tc.unitT
                else if (!ir.isUnit() && !ir.isError())
                    error(r.loc, "this lambda must return a value of type ${ir.name()}")
            }
            return tc.nothingT
        }
        val fn = st.fn
        if (fn == null) {
            val rv = r.value
            if (rv != null) checkExpr(rv)
            error(r.loc, "'return' is not allowed in a top-level initializer")
            return tc.nothingT
        }
        if (fn.isCtor) {
            val rv = r.value
            if (rv != null) checkExpr(rv)
            error(r.loc, "'return' is not allowed in a class initializer")
            return tc.nothingT
        }
        val ret = fn.ret
        if (ret == null) {
            val rv = r.value
            if (rv != null) checkExpr(rv)
            error(r.loc, "'return' is not allowed in '${fn.name}' because its return type is inferred from the " +
                "expression body; declare the return type")
            return tc.nothingT
        }
        val rv = r.value
        if (rv != null) {
            checkExpr(rv, ret)
            r.mutates = rv.mutates
            require(rv, ret)
        } else if (!ret.isUnit() && !ret.isError()) {
            error(r.loc, "this function must return a value of type ${ret.name()}")
        }
        return tc.nothingT
    }

    // --- Statements ---

    private fun loopEntryFacts(loop: Stmt): Facts {
        val assigned = HashSet<String>()
        collectAssigned(loop, assigned)
        val out = Facts()
        val f = fnState().facts
        for (i in 0 until f.entries.size()) {
            val e = f.entries[i]
            if (!assigned.contains(e.v.name)) out.entries.add(e)
        }
        return out
    }

    private fun checkStmt(s: Stmt): Boolean = when (s) {
        is ExprStmt -> checkExpr(s.expr, null, false).isNothing()
        is VarDeclStmt -> {
            checkVarDecl(s)
            s.init.type.isNothing()
        }
        is DestructureStmt -> {
            checkDestructure(s)
            s.init.type.isNothing()
        }
        is AssignStmt -> checkAssign(s)
        is WhileStmt -> {
            val entry = loopEntryFacts(s)
            fnState().facts = entry.copy()
            val fl = checkCondFlow(s.cond)
            fnState().facts = fl.t
            fnState().loops.add(LoopInfo())
            checkBody(s.body, null, false)
            val loop = fnState().loops.pop()
            fnState().facts = if (loop.hasBreak) entry else fl.f
            val cond = s.cond
            cond.type.isNothing() || (cond is BoolLitExpr && cond.value && !loop.hasBreak)
        }
        is DoWhileStmt -> {
            val entry = loopEntryFacts(s)
            fnState().facts = entry.copy()
            fnState().loops.add(LoopInfo())
            pushScope()
            val b = s.body
            val bt = if (b is BlockExpr) {
                val r = checkBlock(b, null, false, false)
                b.type = r
                r
            } else {
                checkExpr(b, null, false)
            }
            if (fnState().loops[fnState().loops.size() - 1].hasContinue) fnState().facts = entry.copy()
            val fl = checkCondFlow(s.cond)
            popScope()
            val loop = fnState().loops.pop()
            fnState().facts = if (loop.hasBreak) entry else fl.f
            val cond = s.cond
            val bodyExits = bt.isNothing() && !loop.hasContinue
            !loop.hasBreak && (bodyExits || cond.type.isNothing() || (cond is BoolLitExpr && cond.value))
        }
        is ForStmt -> checkFor(s)
    }

    private fun checkVarDecl(v: VarDeclStmt) {
        val tn = v.typeNode
        val declared = if (tn != null) checker.resolveType(tn) else null
        val t = checkExpr(v.init, declared)
        val varType = if (declared != null) {
            require(v.init, declared)
            declared
        } else {
            inferDeclType(t, v.loc, "the type of", v.name)
        }
        val sym = checker.newVar(v.name, varType, v.isVal, v.loc)
        if (v.isRef && !varType.isError()) {
            if (!varType.isStruct()) error(v.loc, "'ref var' needs a struct, not ${varType.name()}")
            else if (!isMutablePlace(v.init) || isOptionalPayload(v.init)) error(startOf(v.init), "'ref var' needs a struct that is stored in " +
                "a 'var', a 'var' property, an Array element or a byte view")
            else sym.isRef = true
        }
        v.sym = sym
        declareLocal(sym)
        if (!sym.boxed && varType.nullable && !t.nullable && (t.isRef() || t.isPrimitiveKind() || t.isParam() || t.isStruct())) fnState().facts.set(sym, tc.nonNull(varType))
    }

    private fun checkAssign(a: AssignStmt): Boolean {
        val target = checkAssignTarget(a.target, "assignment", a.op != null)
        val vt = target.type
        val hint = if (vt != null && !vt.isNothing()) vt else null
        var t = tc.errorT
        val op = a.op
        if (op != null) {
            t = checkLiteralOperand(a.value, hint)
            if (vt != null && binaryRules.poisonedPair(vt, t) == null && (vt !== t || !vt.isNumeric())) {
                error(a.loc, "operator '${binOpText(op)}=' cannot be applied to ${vt.name()} and ${t.name()}")
            }
        } else {
            t = checkExpr(a.value, hint)
            if (hint != null) require(a.value, hint)
        }
        val tv = target.v
        if (tv != null) {
            fnState().facts.erase(tv)
            if (!tv.boxed && tv.type.nullable && !t.nullable && (t.isRef() || t.isPrimitiveKind() || t.isParam() || t.isStruct())) fnState().facts.set(tv, tc.nonNull(tv.type))
        }
        return (vt != null && vt.isNothing()) || t.isNothing()
    }

    private fun checkFor(f: ForStmt): Boolean {
        var elem = tc.errorT
        val iter = f.iterable
        if (iter is RangeExpr) {
            elem = checkRange(iter, true)
        } else if (iter is MemberExpr && iter.name == "indices" && !iter.safe) {
            val rt = checkExpr(iter.receiver)
            iter.mutates = iter.receiver.mutates
            if (rt.isError()) elem = tc.errorT
            else if (rt.isNothing()) elem = tc.nothingT
            else if (rt.nullable) {
                nullableReceiverError(iter.nameLoc, rt)
                elem = tc.errorT
            } else if (!rt.isKind(SemTypeKind.Array)) {
                error(iter.nameLoc, "unresolved reference 'indices' on ${rt.name()}")
                elem = tc.errorT
            } else {
                iter.builtin = Builtin.ArrayIndices
                elem = tc.intT
            }
            iter.type = if (elem.isIntegral()) tc.rangeOf(elem) else elem
        } else {
            val t = checkExpr(iter)
            if (t.isError()) elem = tc.errorT
            else if (t.isNothing()) elem = tc.nothingT
            else if (t is ArrayType && !t.nullable) elem = t.elem
            else if (t.isKind(SemTypeKind.Array)) {
                nullableReceiverError(startOf(iter), t)
                elem = tc.errorT
            } else if (t.isKind(SemTypeKind.String)) {
                error(startOf(iter), "iterating over a String is not supported yet (there is no Char type)")
                elem = tc.errorT
            } else if (t.isKind(SemTypeKind.Class) && !t.nullable) {
                val c = checker.classOf(t)!!
                val sz = checker.findByArity(c, "size", 0)
                val gt = checker.findByArity(c, "get", 1)
                if (sz != null && sz.params.isEmpty() && ensureReturnType(sz, startOf(iter)).isKind(SemTypeKind.Int) &&
                    gt != null && gt.params.size() == 1 && gt.params[0].type.isKind(SemTypeKind.Int)) {
                    checkMemberAccess(sz.owner!!, sz.isPrivate, sz.name, startOf(iter))
                    checkMemberAccess(gt.owner!!, gt.isPrivate, gt.name, startOf(iter))
                    val ge = ensureReturnType(gt, startOf(iter))
                    if (ge.hasValue()) {
                        f.iterSizeFn = sz
                        f.iterGetFn = gt
                        f.iterOwner = c
                        elem = ge
                    } else {
                        error(startOf(iter), "for loops can only iterate over ranges, arrays, and lists")
                        elem = tc.errorT
                    }
                } else {
                    error(startOf(iter), "for loops can only iterate over ranges and arrays (for now)")
                    elem = tc.errorT
                }
            } else {
                error(startOf(iter), "for loops can only iterate over ranges and arrays (for now)")
                elem = tc.errorT
            }
        }
        val vt = f.varType
        if (vt != null) {
            val declared = checker.resolveType(vt)
            if (binaryRules.poisonedPair(declared, elem) == null && declared !== elem) {
                error(vt.loc, "loop variable type ${declared.name()} does not match ${elem.name()}")
            }
        }
        val entry = loopEntryFacts(f)
        fnState().facts = entry.copy()
        pushScope()
        val sym = checker.newVar(f.varName, elem, true, f.varLoc)
        f.sym = sym
        declareLocal(sym)
        fnState().loops.add(LoopInfo())
        checkBody(f.body, null, false)
        fnState().loops.pop()
        popScope()
        fnState().facts = entry
        return elem.isNothing()
    }

    // Generic calls check their arguments in the current lexical scope.
    fun enclosingClass(): ClassSym? = curClass()

    fun typeCheckExpr(e: Expr): SemType = checkExpr(e)

    fun typeCheckExpr(e: Expr, expected: SemType?): SemType = checkExpr(e, expected)

    fun typeCheckLambda(lam: LambdaExpr, expParams: ArrayList<SemType>?, expRet: SemType?): SemType =
        checkLambdaRaw(lam, expParams, expRet)
}

private fun intLitText(lit: IntLitExpr): String =
    (if (lit.negative) "-" else "") + stringOf(lit.magnitude.toULong())

private fun instantiationError(isInterface: Boolean, isSealed: Boolean, name: String): String =
    if (isInterface) "interface '$name' cannot be instantiated"
    else "${if (isSealed) "sealed" else "abstract"} class '$name' cannot be instantiated"
