// Semantic analysis of function bodies and initializers.

import kit.collection.*
import kit.core.*

private val kMaxInferDepth = 64

// Checks the code of function bodies and initializers: statements, expressions,
// calls and smart casts. Declarations, types and generics are Checker's.
//
// This class owns bodies and initializers, on-demand type inference, coercion
// and expression dispatch. Scope and capture state is BodyScopes'; the rest of
// the checking is split by construct between the collaborators below.
class BodyChecker(val checker: Checker) {
    private val prog: Program = checker.prog
    private val tc: TypeContext = checker.prog.types
    internal val scopes: BodyScopes = BodyScopes(checker)
    private val overloads: OverloadResolution = OverloadResolution(checker)
    internal val genericCall: GenericCall = GenericCall(checker, overloads, GenericTypeInference(checker))
    internal val binaryRules: BinaryOpTypeRules = BinaryOpTypeRules(checker)
    private val overloadReturns: OverloadReturnCheck = OverloadReturnCheck(checker, overloads)
    internal val names: NameChecker = NameChecker(this)
    internal val exprs: ExprChecker = ExprChecker(this)
    internal val operators: OperatorChecker = OperatorChecker(this)
    internal val tuples: TupleChecker = TupleChecker(this)
    internal val templates: TemplateChecker = TemplateChecker(this)
    internal val calls: CallChecker = CallChecker(this)
    internal val builtins: BuiltinCallChecker = BuiltinCallChecker(this)
    internal val memberCalls: MemberCallChecker = MemberCallChecker(this)
    internal val ctors: ConstructorChecker = ConstructorChecker(this)
    internal val lambdas: LambdaChecker = LambdaChecker(this)
    internal val assign: AssignChecker = AssignChecker(this)
    internal val branches: BranchChecker = BranchChecker(this)
    internal val stmts: StmtChecker = StmtChecker(this)
    private val exceptions: ExceptionChecker = ExceptionChecker(this)
    private var inferDepth: Int = 0
    // The call the enclosing `try` consumes.
    internal var consumed: Expr? = null
    // Uses of `inline` properties not yet seen as the receiver of one of the few accesses allowed.
    private var inlineRefs: ArrayList<Expr> = ArrayList<Expr>()

    private fun error(loc: SourceLoc, msg: String) {
        checker.error(loc, msg)
    }

    // --- Bodies and initializers ---

    // While the arguments of an enum entry are checked: its enum and ordinal.
    internal var enumArgsOf: ClassSym? = null
    internal var enumArgsOrdinal: Int = 0

    fun checkEnumEntries() {
        for (c in prog.classes) {
            if (!c.isEnum) continue
            val ctor = c.ctor!!
            for (i in 0 until c.decl.enumEntries.size()) {
                val entry = c.decl.enumEntries[i]
                enumArgsOf = c
                enumArgsOrdinal = i
                val st = FnState(null)
                val saved = scopes.enter(st)
                scopes.pushScope()
                calls.checkArgsList(entry.loc, entry.args, ctor.params, c.name, c.type)
                scopes.popScope()
                scopes.leave(saved)
                enumArgsOf = null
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
        val saved = scopes.enter(st)
        scopes.pushScope()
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
        scopes.popScope()
        scopes.leave(saved)
        checker.typeEnv = savedEnv
        checker.suppress = savedSuppress
        g.state = CheckState.Done
    }

    fun ensureType(g: GlobalSym, loc: SourceLoc): SemType {
        val gt = g.type
        if (gt != null) return gt
        if (g.state == CheckState.Pending && inferDepth < kMaxInferDepth) {
            inferDepth++
            val saved = exprs.suspendIntToDouble()
            checkGlobal(g)
            exprs.restoreIntToDouble(saved)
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
        if (!fn.isCtor) st.errs = fn.errorSig()
        val saved = scopes.enter(st)
        val savedConsumed = consumed
        consumed = null
        val savedInlineRefs = inlineRefs
        inlineRefs = ArrayList<Expr>()
        scopes.pushScope()
        if (fn.isCtor) {
            val declParams = fn.owner!!.decl.params
            for (i in 0 until fn.params.size()) {
                if (declParams[i].kind == CtorParamKind.Plain) {
                    val sc = st.scopes.last()
                    if (fn.params[i].name !in sc) sc[fn.params[i].name] = fn.params[i]
                }
            }
            checkCtorBody(fn)
        } else if (fn.traitRole != 0) {
            for (p in fn.params) scopes.declareLocal(p)
            checkTraitRole(fn)
        } else {
            val decl = fn.decl!!
            if (!decl.params.isEmpty() && decl.params[0].inferred) {  // `var x by D`: `set(v)` takes x's type
                val dp = fn.owner!!.propsByName[fn.name.substring(4)]
                if (dp != null) fn.params[0].type = ensureType(dp, decl.loc)
            }
            for (p in fn.params) scopes.declareLocal(p)
            if (decl.exprBody) {
                val b = decl.body!!
                val t = checkExpr(b, fn.ret)
                val r = fn.ret
                if (r == null) fn.ret = inferDeclType(t, decl.loc, "the return type of", fn.name)
                else if (!checker.errorChecks.checkErrorReturn(this, b, r)) require(b, r)
            } else {
                val body = decl.body as BlockExpr
                val t = stmts.checkBlock(body, null, false, true)
                val r = fn.ret!!
                // Parser recovery gives a missing body two identical braces at the function name.
                val missingBody = body.loc == body.rbrace && body.stmts.isEmpty() && checker.diags.hasErrors()
                if (!r.isUnit() && !r.isError() && !t.isNothing() && !missingBody) {
                    error(body.rbrace, "missing 'return' in function '${fn.name}' with return type ${r.name()}")
                }
            }
        }
        scopes.popScope()
        scopes.leave(saved)
        consumed = savedConsumed
        for (r in inlineRefs) error(startOf(r), "an 'inline' property can only be indexed, iterated, or asked for " +
            "its 'size', 'lastIndex' or 'indices'; it cannot be used as a value")
        inlineRefs = savedInlineRefs
        checker.typeEnv = savedEnv
        checker.suppress = savedSuppress
        fn.state = CheckState.Done
    }

    // Checks the body of `fn` now if it has not been; false while it is being checked.
    internal fun ensureChecked(fn: FunSym): Boolean {
        if (fn.state == CheckState.InProgress) return false
        if (fn.state == CheckState.Pending) {
            if (inferDepth >= kMaxInferDepth) return false
            inferDepth++
            val saved = exprs.suspendIntToDouble()
            checkFunction(fn)
            exprs.restoreIntToDouble(saved)
            inferDepth--
        }
        return true
    }

    internal fun inferDeclType(t: SemType, loc: SourceLoc, what: String, name: String): SemType {
        if (t.isKind(SemTypeKind.Range)) return tc.errorT
        if (t.isKind(SemTypeKind.Null)) {
            error(loc, "cannot infer $what '$name' from 'null'")
            return tc.errorT
        }
        return t
    }

    // `e` names an `inline` property: it must be the receiver of an allowed access (see allowInlineRef).
    internal fun noteInlineRef(e: Expr, prop: PropSym) {
        if (prop.isInline()) inlineRefs.add(e)
    }

    internal fun allowInlineRef(e: Expr) {
        var i = 0
        while (i < inlineRefs.size()) {
            if (inlineRefs[i] === e) {
                inlineRefs.removeAt(i)
                return
            }
            i++
        }
    }

    // The inline property's own initializer: `Array<T>(n)` or `Array<T>(n) { i -> ... }`, built from the
    // constructor parameters alone, since the object does not exist yet.
    private fun checkInlineInit(pd: PropertyDecl, ps: PropSym) {
        val init = pd.init
        if (init == null) {
            error(pd.loc, "an 'inline' property needs an initializer such as 'Array<Int>(n)'")
            ps.type = tc.errorT
            return
        }
        val declared = if (pd.typeNode != null) ps.type else null
        scopes.banThis(true)
        val t = checkExpr(init, declared)
        val used = scopes.banThis(false)
        if (used) error(startOf(init), "the initializer of an 'inline' property cannot use 'this': " +
            "it runs before the object exists, so only constructor parameters are available")
        if (declared != null) require(init, declared) else ps.type = inferDeclType(t, pd.loc, "the type of property", pd.name)
        val it = ps.type
        if (it == null || it.isError()) return
        if (pd.typeNode == null && !checker.decls.checkInlineType(it, startOf(init))) return
        if (init !is CallExpr || (init.builtin != Builtin.NewArray && init.builtin != Builtin.ArrayInit) ||
            (init.callee != "Array" && init.callee != "ImmutableArray")) {
            error(startOf(init), "the initializer of an 'inline' property must be 'Array<T>(n)' or " +
                "'Array<T>(n) { i -> ... }' (or 'ImmutableArray')")
        }
    }

    // The function of a trait that stores its fields' initial values (they use its parameters, and not `this`: it is
    // not built yet), or runs its `init` blocks (which see `this`).
    private fun checkTraitRole(fn: FunSym) {
        val c = fn.owner!!
        for (m in c.decl.members) {
            if (fn.traitRole == 1 && m.kind == ClassMemberKind.Property) {
                val pd = m.prop!!
                val init = pd.init ?: continue
                val ps = c.propsByName[pd.name]!!
                val declared = ps.type!!
                scopes.banThis(true)
                checkExpr(init, declared)
                val used = scopes.banThis(false)
                if (used) error(startOf(init), "the initializer of the field '${pd.name}' of a trait cannot use 'this': " +
                    "the object is not built yet, so only the trait's parameters are available")
                require(init, declared)
            } else if (fn.traitRole == 2 && m.kind == ClassMemberKind.Init) {
                stmts.checkBlock(m.initBlock!!, null, false, true)
            }
        }
    }

    // The initializers of the fields of a class with `constructor fun`s. They run before the object exists, in the
    // object literal that makes it, so they see nothing of it (no `this`, no other field); they may call anything else.
    internal fun checkDefaults(c: ClassSym) {
        if (c.defaultsState != CheckState.Pending) return
        c.defaultsState = CheckState.InProgress
        val savedSuppress = checker.suppress
        checker.suppress = 0
        val savedEnv = checker.typeEnv
        checker.typeEnv = c.typeEnv
        val savedConsumed = consumed
        consumed = null
        val savedInlineRefs = inlineRefs
        inlineRefs = ArrayList<Expr>()
        for (m in c.decl.members) {
            if (m.kind != ClassMemberKind.Property) continue
            val pd = m.prop!!
            var prop: PropSym? = null
            for (p in c.props) if (p.decl === pd && p.fromTrait == null) prop = p
            val ps = prop ?: continue
            val init = pd.init ?: continue
            if (ps.isInline()) {
                error(pd.loc, "an 'inline' field of a class with constructor functions is not initialized here: " +
                    "give it in the object literal")
                continue
            }
            val st = FnState(null)
            val saved = scopes.enter(st)
            scopes.pushScope()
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
            scopes.popScope()
            scopes.leave(saved)
        }
        for (p in c.props) if (p.type == null && !hasInferredGetter(p)) p.type = tc.errorT
        for (r in inlineRefs) error(startOf(r), "an 'inline' property can only be indexed, iterated, or asked for " +
            "its 'size', 'lastIndex' or 'indices'; it cannot be used as a value")
        inlineRefs = savedInlineRefs
        consumed = savedConsumed
        checker.typeEnv = savedEnv
        checker.suppress = savedSuppress
        c.defaultsState = CheckState.Done
    }

    private fun checkCtorBody(fn: FunSym) {
        val c = fn.owner!!
        for (t in c.allInterfaces) {
            val targs = c.traitArgs[t] ?: continue
            val st = FnState(null)
            val saved = scopes.enter(st)
            scopes.pushScope()
            val sc = st.scopes.last()
            for (p in fn.params) if (p.name !in sc) sc[p.name] = p
            calls.checkArgsList(c.decl.loc, targs, t.traitParams, t.prettyName(), t.type)
            scopes.popScope()
            scopes.leave(saved)
        }
        var initialized = 0
        while (initialized < c.props.size() && c.props[initialized].decl == null) initialized++
        scopes.fnState().ctorInitialized = initialized
        for (m in c.decl.members) {
            if (m.kind == ClassMemberKind.Property) {
                val pd = m.prop!!
                var prop: PropSym? = null
                for (p in c.props) if (p.decl === pd) prop = p
                val ps = prop ?: continue  // a struct's field that is not a constructor parameter: reported
                val init = pd.init
                if (ps.isInline()) {
                    checkInlineInit(pd, ps)
                } else if (init != null) {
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
                scopes.fnState().ctorInitialized = ps.index + 1
            } else if (m.kind == ClassMemberKind.Init) {
                stmts.checkBlock(m.initBlock!!, null, false, true)
            }
        }
        // (A delegated property without a declared type has the type of its getter: see ensureType.)
        for (p in c.props) if (p.type == null && !hasInferredGetter(p)) p.type = tc.errorT
    }

    // A delegated property without a declared type: computed, and typed by what `getValue()` returns.
    private fun hasInferredGetter(p: PropSym): Boolean {
        val d = p.decl
        return p.getter != null && d != null && d.isDelegated && d.typeNode == null
    }

    // --- Coercion ---

    internal fun require(e: Expr, want: SemType): Boolean {
        val t = e.type
        if (checker.assignable(t, want) || tuples.retarget(e, want)) return true
        if (checker.adapts(t, want)) {  // converted where it is lowered
            e.adaptFrom = t
            e.type = want
            return true
        }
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

    internal fun unify(a: SemType, b: SemType, loc: SourceLoc, what: String): SemType {
        val j = checker.join(a, b)
        if (j != null) {
            return j
        }
        error(loc, "incompatible types in $what branches: ${a.name()} and ${b.name()}")
        return tc.errorT
    }

    internal fun nullableReceiverError(loc: SourceLoc, t: SemType) {
        error(loc, "only safe (?.) or non-null asserted (!!.) calls are allowed on a nullable receiver of type " +
            "${t.name()}")
    }

    // --- Expressions ---

    internal fun checkExpr(e: Expr): SemType = checkExpr(e, null, true)

    internal fun checkExpr(e: Expr, expected: SemType?): SemType = checkExpr(e, expected, true)

    internal fun checkExpr(e: Expr, expected: SemType?, used: Boolean): SemType {
        e.unboxed = null
        e.adaptFrom = null
        e.isErrorReturn = false
        var t = checkInner(e, expected, used)
        e.type = t
        // A set of one error that stood in for an error parameter is stored as
        // `Error`; a value read from one is that error, cast where it is lowered.
        if (t is ClassType && t.errorParams.isEmpty()) {
            val es = t.errors
            if (es != null && es.size() == 1) {
                e.adaptFrom = t
                t = if (t.nullable) tc.nullable(es[0].type) else es[0].type
                e.type = t
            }
        }
        checker.analysis?.checked(e)
        if (e !== consumed && (e is CallExpr || e is InvokeExpr || (e is MemberCallExpr && e.qualified == null)))
            checker.errorChecks.checkHandled(e)
        return t
    }

    private fun checkInner(e: Expr, expected: SemType?, used: Boolean): SemType = when (e) {
        is IntLitExpr -> exprs.checkIntLit(e, expected)
        is DoubleLitExpr -> tc.doubleT
        is BoolLitExpr -> tc.boolT
        is StringLitExpr -> tc.stringT
        is CharLitExpr -> tc.charT
        is NullLitExpr -> tc.nullT
        is TemplateExpr -> templates.checkTemplate(e)
        is ThisExpr -> {
            val fn = scopes.fnState().fn
            val tv = if (fn != null) fn.thisVar else null
            if (tv == null) {
                error(e.loc, "'this' is not defined in this context")
                tc.errorT
            } else {
                scopes.captureThis()
                e.sym = tv
                tv.type
            }
        }
        is LambdaExpr -> lambdas.checkLambda(e, expected)
        is InvokeExpr -> calls.checkInvoke(e)
        is NameExpr -> names.checkName(e)
        is UnaryExpr -> exprs.checkUnary(e, expected)
        is BinaryExpr -> exprs.checkBinary(e)
        is ChainExpr -> exprs.checkChain(e)
        is IncDecExpr -> assign.checkIncDec(e)
        is CallExpr -> calls.checkCall(e, expected)
        is MemberCallExpr -> memberCalls.checkMemberCall(e, expected)
        is ObjectLitExpr -> ctors.checkObjectLit(e, expected)
        is TypeRefExpr -> {
            error(e.loc, "a type cannot be used as a value; call one of its constructor functions on it " +
                "(`${e.typeNode.name}<...>.name(...)`)")
            tc.errorT
        }
        is MemberExpr -> names.checkMember(e)
        is TupleExpr -> tuples.checkTuple(e, expected)
        is IndexExpr -> exprs.checkIndex(e, expected)
        is TempExpr -> e.type
        is NotNullExpr -> exprs.checkNotNull(e, expected)
        is ElvisExpr -> exprs.checkElvis(e, expected)
        is IsExpr -> exprs.checkIs(e)
        is CastExpr -> exprs.checkCast(e)
        is RangeExpr -> {
            exprs.checkRange(e, true)
            error(e.loc, "ranges can only be used in 'for' loops and 'in' checks")
            tc.errorT
        }
        is IfExpr -> branches.checkIf(e, expected, used)
        is WhenExpr -> branches.checkWhen(e, expected, used)
        is BlockExpr -> stmts.checkBlock(e, expected, used, true)
        is ReturnExpr -> stmts.checkReturn(e)
        is TryExpr -> checker.errorChecks.checkTry(this, e, expected, used)
        is ThrowExpr -> exceptions.checkThrow(e)
        is TryBlockExpr -> exceptions.checkTryBlock(e, expected, used)
        is BreakExpr -> {
            val st = scopes.fnState()
            if (st.loops.isEmpty()) {
                if (scopes.enclosesLoop()) error(e.loc, "'break' cannot cross a lambda boundary")
                else error(e.loc, "'break' is not allowed outside a loop")
            } else {
                st.loops.last().hasBreak = true
            }
            tc.nothingT
        }
        is ContinueExpr -> {
            val st = scopes.fnState()
            if (st.loops.isEmpty()) {
                if (scopes.enclosesLoop()) error(e.loc, "'continue' cannot cross a lambda boundary")
                else error(e.loc, "'continue' is not allowed outside a loop")
            } else {
                st.loops.last().hasContinue = true
            }
            tc.nothingT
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
        val ctor = p.owner.ctor
        if (ctor == null) {
            checkDefaults(p.owner)  // a class with constructor functions: the initializers are checked alone
        } else if (ctor.state == CheckState.Pending && inferDepth < kMaxInferDepth) {
            inferDepth++
            val saved = exprs.suspendIntToDouble()
            checkFunction(ctor)
            exprs.restoreIntToDouble(saved)
            inferDepth--
        }
        val pt2 = p.type
        if (pt2 != null) return pt2
        val g = p.getter
        if (g != null && hasInferredGetter(p)) {
            val t = ensureReturnType(g, loc)
            p.type = t
            return t
        }
        error(loc, "cannot infer the type of property '${p.name}'")
        return tc.errorT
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
        val saved = exprs.suspendIntToDouble()
        checkFunction(fn)
        exprs.restoreIntToDouble(saved)
        inferDepth--
        return fn.ret ?: tc.errorT
    }

    fun checkOverloadReturns() {
        overloadReturns.checkProgram(this)
    }

    // The type of an `if`, `when` or `?:` branch: a struct where `Any` is
    // expected is boxed there, so it can join the other branches.
    internal fun boxBranch(body: Expr, t: SemType, expected: SemType?): SemType {
        if (expected == null || !(checker.boxes(t, expected) || checker.adapts(t, expected))) return t
        require(body, expected)
        return body.type
    }
}
