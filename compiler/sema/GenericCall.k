// Generic call type arguments and overload selection at call sites.

type TypeArgsResult = (args: ArrayList<SemType>?, argsChecked: Boolean)
type ChosenOverload = (fn: FunSym, argsChecked: Boolean)

class GenericCall(val checker: Checker, val overloads: OverloadResolution, val patterns: GenericTypeInference) {
    private val tc: TypeContext = checker.prog.types

    fun resolveOrInferTypeArgs(
        body: BodyChecker,
        calleeName: String, callLoc: SourceLoc, typeParams: ArrayList<TypeParam>,
        paramTypes: ArrayList<TypeNode>, retTypeNode: TypeNode?, ctorTpl: ClassDecl?,
        explicitTypeArgs: ArrayList<TypeNode>, callArgs: ArrayList<Expr>, expected: SemType?,
        ownerEnv: HashMap<String, SemType>?, done: ArrayList<Boolean>?
    ): TypeArgsResult {
        if (!explicitTypeArgs.isEmpty()) {
            if (explicitTypeArgs.size() != typeParams.size()) {
                for (a in callArgs) body.checkExpr(a)
                checker.error(callLoc, "'$calleeName' expects ${typeParams.size()} type " +
                    "argument${if (typeParams.size() == 1) "" else "s"}, got ${explicitTypeArgs.size()}")
                return (null, true)
            }
            val out = ArrayList<SemType>()
            for (ta in explicitTypeArgs) {
                val t = checker.resolveType(ta)
                if (!checker.checkTypeArgValid(t, ta.loc)) {
                    for (a in callArgs) body.checkExpr(a)
                    return (null, true)
                }
                out.add(t)
            }
            return (out, false)
        }

        val tpNames = HashSet<String>()
        for (tp in typeParams) tpNames.add(tp.name)
        val inferred = HashMap<String, SemType>()

        if (expected != null && !expected.isError() && !expected.isNothing()) {
            val eb = tc.nonNull(expected)
            if (retTypeNode != null) {
                patterns.unifyTypePattern(retTypeNode, expected, tpNames, inferred)
            } else if (ctorTpl != null && eb.isKind(SemTypeKind.Class)) {
                patterns.matchExpectedClassSupertypes(ctorTpl, (eb as ClassType).cls, tpNames, inferred, 0)
            }
        }

        var argsChecked = false
        if (inferred.size() < typeParams.size()) {
            argsChecked = true
            // Infer from non-lambda arguments before supplying hints to lambdas.
            for (i in 0 until callArgs.size()) {
                val a = callArgs[i]
                if (a is LambdaExpr) continue
                var hint: SemType? = null
                if (i < paramTypes.size()) {
                    val pn = paramTypes[i]
                    if (!patterns.typeNodeHasUnresolved(pn, tpNames, inferred)) {
                        hint = patterns.resolvePatternHint(pn, ownerEnv, inferred)
                    } else if (!pn.isFunc && pn.args.isEmpty()) {
                        val bound = inferred[pn.name]
                        if (bound != null) hint = if (pn.nullable) tc.nullable(bound) else bound
                    }
                }
                val at = if (done != null && done[i]) a.type else body.checkExpr(a, hint)
                if (i < paramTypes.size()) patterns.unifyTypePattern(paramTypes[i], at, tpNames, inferred)
            }
            for (i in 0 until callArgs.size()) {
                val a = callArgs[i]
                if (a !is LambdaExpr) continue
                var at: SemType = tc.errorT
                if (done != null && done[i]) {
                    at = a.type
                } else if (i < paramTypes.size() && paramTypes[i].isFunc) {
                    val pn = paramTypes[i]
                    var expParams: ArrayList<SemType>? = ArrayList<SemType>()
                    for (pa in pn.args) {
                        if (patterns.typeNodeHasUnresolved(pa, tpNames, inferred)) {
                            expParams = null
                            break
                        }
                        val pt = patterns.resolvePatternHint(pa, ownerEnv, inferred)
                        if (pt == null) {
                            expParams = null
                            break
                        }
                        expParams!!.add(pt)
                    }
                    val rtNode = pn.retType!!
                    val expRet = if (!patterns.typeNodeHasUnresolved(rtNode, tpNames, inferred)) {
                        patterns.resolvePatternHint(rtNode, ownerEnv, inferred)
                    } else {
                        null
                    }
                    var expErrors: SemType? = null
                    val en = rtNode.errors
                    if (en != null) {
                        checker.suppress++  // reported with the declaration
                        val et = checker.resolveErrorType(en)
                        checker.suppress--
                        if (!et.isError()) expErrors = et
                    }
                    at = body.lambdas.checkLambdaRaw(a, expParams, expRet, expErrors)
                    a.type = at
                } else {
                    at = body.checkExpr(a)
                }
                if (i < paramTypes.size()) patterns.unifyTypePattern(paramTypes[i], at, tpNames, inferred)
            }
        }

        val out = ArrayList<SemType>()
        for (tp in typeParams) {
            val t = inferred[tp.name]
            if (t == null || t.isError()) {
                checker.error(callLoc, "cannot infer type argument for '${tp.name}' in '$calleeName'")
                return (null, argsChecked)
            }
            if (!checker.checkTypeArgValid(t, callLoc)) return (null, argsChecked)
            out.add(t)
        }
        return (out, argsChecked)
    }

    // The overload a call refers to (an instance, if generic), or null after reporting an error.
    // When argsChecked is false the caller must still check the arguments.
    fun chooseOverload(
        body: BodyChecker,
        name: String, loc: SourceLoc, typeArgs: ArrayList<TypeNode>, args: ArrayList<Expr>,
        all: ArrayList<Overload>, expected: SemType?
    ): ChosenOverload? {
        val here = body.scopes.curClass()
        val cands = ArrayList<Overload>()
        for (o in all) {
            val hidden = o.fn.isPrivate && (if (o.owner != null) o.owner !== here else o.fn.fileId != loc.file)
            if (hidden || o.params.size() != args.size()) continue
            if (!typeArgs.isEmpty() && o.fn.ownTypeParams.size() != typeArgs.size()) continue
            cands.add(o)
        }
        if (cands.isEmpty()) {
            for (a in args) body.checkExpr(a)
            checker.error(loc,
                "no overload of '$name' takes these arguments; candidates: ${overloads.signatureList(all)}")
            return null
        }
        if (cands.size() == 1 && !cands[0].fn.ownTypeParams.isEmpty()) {
            return instantiateChosen(body, cands[0], loc, typeArgs, args, null, expected)
        }
        if (cands.size() == 1) return (cands[0].fn, false)

        val done = ArrayList<Boolean>()
        for (i in 0 until args.size()) {
            val a = args[i]
            var common: SemType? = cands[0].params[i]
            for (o in cands) if (o.params[i] !== cands[0].params[i] ||
                overloads.mentions(o.params[i], o.fn.ownTypeParams))
                common = null
            val check = !(a is LambdaExpr) || common != null
            if (check) body.checkExpr(a, common)
            done.add(check)
        }
        for (i in 0 until args.size()) if (done[i] && args[i].type.isError()) return null

        val ok = ArrayList<Overload>()
        for (o in cands) if (overloads.applicable(o, args, done)) ok.add(o)
        val best = ArrayList<Overload>()
        for (a in ok) {
            var beats = true
            for (b in ok) if (a !== b && (!overloads.fits(a, b) || overloads.fits(b, a))) beats = false
            if (beats) best.add(a)
        }
        if (best.size() != 1) {
            for (i in 0 until args.size()) if (!done[i]) body.checkExpr(args[i])
            if (ok.isEmpty()) {
                checker.error(loc,
                    "no overload of '$name' takes these arguments; candidates: ${overloads.signatureList(cands)}")
            } else {
                checker.error(loc, "call of '$name' is ambiguous between: ${overloads.signatureList(ok)}")
            }
            return null
        }
        val o = best[0]
        if (!o.fn.ownTypeParams.isEmpty()) return instantiateChosen(body, o, loc, typeArgs, args, done, null)
        for (i in 0 until args.size()) if (!done[i]) body.checkExpr(args[i], o.params[i])
        return (o.fn, true)
    }

    private fun instantiateChosen(
        body: BodyChecker,
        o: Overload, loc: SourceLoc, typeArgs: ArrayList<TypeNode>, args: ArrayList<Expr>,
        done: ArrayList<Boolean>?, expected: SemType?
    ): ChosenOverload? {
        val tpl = o.fn.decl!!
        val pnodes = ArrayList<TypeNode>()
        for (p in tpl.params) pnodes.add(p.typeNode)
        val owner = o.owner
        val env: HashMap<String, SemType>? = if (owner != null) owner.typeEnv else null
        val tr = resolveOrInferTypeArgs(body, tpl.name, loc, tpl.typeParams, pnodes, tpl.retType, null, typeArgs, args,
            expected, env, done)
        val targs = tr.args ?: return null
        val fn = checker.instantiateFun(tpl, owner, targs, loc) ?: return null
        if (done == null) return (fn, tr.argsChecked)
        if (!tr.argsChecked) {
            for (i in 0 until args.size()) if (!done[i]) body.checkExpr(args[i], fn.params[i].type)
        }
        return (fn, true)
    }
}
