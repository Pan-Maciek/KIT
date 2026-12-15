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

// Calls on a receiver: methods, `super`, function-valued members, and the
// built-in methods of arrays and primitives.

class MemberCallChecker(val body: BodyChecker) {
    private val checker: Checker = body.checker
    private val prog: Program = body.checker.prog
    private val tc: TypeContext = body.checker.prog.types
    private val scopes: BodyScopes = body.scopes

    // `bytes.asRef<S>(offset)`: the struct `S` stored in `bytes` at `offset`.
    private fun checkStructView(m: MemberCallExpr, rt: SemType, base: ArrayType): SemType {
        for (a in m.args) {
            body.checkExpr(a, tc.intT)
            if (a.mutates) m.mutates = true
        }
        if (rt.nullable) {
            body.nullableReceiverError(m.nameLoc, rt)
            return tc.errorT
        }
        if (base.arrayKind != ArrayKind.Mutable || base.elem !== tc.ubyteT) {
            checker.error(m.nameLoc, "'asRef' needs an Array<UByte>, not ${base.name()}")
            return tc.errorT
        }
        if (m.typeArgs.size() != 1 || m.args.size() != 1) {
            checker.error(m.nameLoc, "expected 'asRef<Struct>(offset)'")
            return tc.errorT
        }
        val t = checker.resolveType(m.typeArgs[0])
        if (t.isError()) return t
        if (!t.isStruct()) {
            checker.error(m.typeArgs[0].loc, "'asRef' needs a struct type, not ${t.name()}")
            return tc.errorT
        }
        if ((t as StructType).cls.structHasRefs) {  // bytes are never references
            checker.error(m.typeArgs[0].loc, "'asRef' cannot view bytes as ${t.name()}, which holds references")
            return tc.errorT
        }
        if (!body.require(m.args[0], tc.intT)) return tc.errorT
        m.builtin = Builtin.StructView
        return t
    }

    private fun isArrayMethod(n: String): Boolean = n == "unsafeFreeze" || n == "toImmutableArray" || n == "toArray"

    // The conversions between the array types. `unsafeFreeze` makes the array
    // itself immutable without a copy; nothing checks that it is not written
    // through an older reference afterwards.
    private fun checkArrayMethod(m: MemberCallExpr, rt: SemType, base: ArrayType): SemType {
        for (a in m.args) body.checkExpr(a)
        if (!m.typeArgs.isEmpty()) {
            checker.error(m.nameLoc, "'${m.name}' does not take type arguments")
            return tc.errorT
        }
        if (!m.args.isEmpty()) {
            checker.error(m.nameLoc, "'${m.name}' expects 0 arguments")
            return tc.errorT
        }
        if (rt.nullable && !m.safe) {
            body.nullableReceiverError(m.nameLoc, rt)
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
                checker.error(m.nameLoc, "'unsafeFreeze' needs an Array, found ${rt.name()}; use 'toImmutableArray()'")
                return tc.errorT
            }
            m.builtin = Builtin.ArrayFreeze
        }
        val result = tc.arrayOfKind(base.elem, kind)
        return if (m.safe) body.names.safeResult(result, m.nameLoc) else result
    }

    internal fun checkMemberCall(m: MemberCallExpr, expected: SemType?): SemType {
        if (!m.safe && !m.infix && body.names.isPackageRef(m.receiver)) {
            val q = CallExpr(m.nameLoc, "${body.names.dottedPath(m.receiver)}.${m.name}", m.typeArgs, m.args)
            m.qualified = q
            if (body.consumed === m) body.consumed = q
            val qt = body.checkExpr(q, expected)
            m.mutates = q.mutates
            return qt
        }
        if (m.receiver is SuperExpr) {
            if (m.safe) {
                checker.error(m.nameLoc, "safe call '?.' cannot be used on 'super'")
                return tc.errorT
            }
            val cc = scopes.curClass()
            // A class with no superclass has `Any`'s methods behind `super`.
            val par = if (cc == null) null else cc.parent ?: (if (cc.isInterface || cc.isStruct()) null else prog.anyClass)
            if (cc == null || par == null) {
                for (a in m.args) body.checkExpr(a)
                checker.error(m.receiver.loc, if (cc == null) "'super' is only allowed inside a class"
                                      else "class '${cc.name}' has no superclass")
                return tc.errorT
            }
            m.receiver.type = par.type
            val supers = checker.methodsNamed(par, m.name)
            var fn = checker.findMethod(par, m.name)
            var argsChecked = false
            if (supers.size() > 1 || (fn == null && supers.size() == 1 && !supers[0].fn.ownTypeParams.isEmpty())) {
                val r = body.genericCall.chooseOverload(body, m.name, m.nameLoc, m.typeArgs, m.args, supers,
                    expected) ?: return tc.errorT
                fn = r.fn
                argsChecked = r.argsChecked
            }
            if (fn == null) {
                for (a in m.args) body.checkExpr(a)
                checker.error(m.nameLoc,
                    if (par === prog.anyClass) "class '${cc.name}' has no superclass with a method '${m.name}'"
                                 else "unresolved method '${m.name}' on superclass")
                return tc.errorT
            }
            body.names.checkFunAccess(fn, m.nameLoc)
            if (fn.isAbstract) {
                if (!argsChecked) for (a in m.args) body.checkExpr(a)
                checker.error(m.nameLoc, "cannot call abstract method via 'super'")
                return tc.errorT
            }
            m.isSuperCall = true
            scopes.captureThis()
            m.fn = fn
            m.dispatchOwner = par
            val res = if (argsChecked) body.calls.checkCheckedArgs(m.nameLoc, m.args, fn.params, fn.name, tc.unitT)
                      else body.calls.checkArgsList(m.nameLoc, m.args, fn.params, fn.name, tc.unitT)
            for (a in m.args) if (a.mutates) m.mutates = true
            val ret = body.ensureReturnType(fn, m.nameLoc)
            if (res.isError() || res.isNothing()) return res
            return ret
        }

        val rt = body.checkExpr(m.receiver)
        m.mutates = m.receiver.mutates
        val base = tc.nonNull(rt)
        // A method of a struct stored in place may write it through `this`
        // (directly or via a `ref var` alias), so earlier reads must be saved.
        if (base.kind == SemTypeKind.Struct && body.assign.isMutablePlace(m.receiver)) m.mutates = true
        if (!base.isRef() && !rt.nullable) m.safe = false
        var c = checker.classOf(base)
        // A method std declares on a primitive; its builtin methods are below.
        if (c == null && (!rt.nullable || m.safe)) c = checker.primitiveClassWith(base, m.name)
        if (c != null && !rt.isError()) {
            val ms = checker.methodsNamed(c, m.name)
            if (ms.size() > 1) {
                val before = scopes.fnState().facts.copy()
                val expHint = if (m.safe) null else expected
                val r = body.genericCall.chooseOverload(body, m.name, m.nameLoc, m.typeArgs, m.args, ms, expHint)
                if (r == null) return tc.errorT
                val ofn = r.fn
                body.names.checkFunAccess(ofn, m.nameLoc)
                m.fn = ofn
                m.dispatchOwner = if (ofn.ownTypeParams.isEmpty() && ofn.ownTypeArgs.isEmpty()) c else ofn.owner
                val res = if (r.argsChecked) body.calls.checkCheckedArgs(m.nameLoc, m.args, ofn.params, ofn.name,
                    tc.unitT)
                          else body.calls.checkArgsList(m.nameLoc, m.args, ofn.params, ofn.name, tc.unitT)
                if (m.safe) scopes.fnState().facts = checker.intersectFacts(before, scopes.fnState().facts)
                for (a in m.args) if (a.mutates) m.mutates = true
                val ret = body.ensureReturnType(ofn, m.nameLoc)
                if (!m.safe && rt.nullable) {
                    body.nullableReceiverError(m.nameLoc, rt)
                    return tc.errorT
                }
                if (res.isError()) return res
                if (res.isNothing() && !m.safe) return res
                return if (m.safe) body.names.safeResult(ret, m.nameLoc) else ret
            }
            val gmOwner = checker.findGenericMethodOwner(c, m.name)
            if (gmOwner != null) {
                val tpl = gmOwner.genericMethods[m.name]!!
                body.names.checkMemberAccess(gmOwner, tpl.isPrivate, tpl.name, m.nameLoc)
                val pnodes = ArrayList<TypeNode>()
                for (p in tpl.params) pnodes.add(p.typeNode)
                val before = scopes.fnState().facts.copy()
                val expHint = if (m.safe) null else expected
                val tr = body.genericCall.resolveOrInferTypeArgs(body, tpl.name, m.nameLoc, tpl.typeParams, pnodes,
                    tpl.retType, null, m.typeArgs, m.args, expHint, gmOwner.typeEnv, null)
                if (m.safe) scopes.fnState().facts = checker.intersectFacts(before, scopes.fnState().facts)
                val targs = tr.args ?: return tc.errorT
                val gfn = checker.instantiateFun(tpl, gmOwner, targs, m.nameLoc) ?: return tc.errorT
                m.fn = gfn
                m.dispatchOwner = gmOwner
                val res = if (tr.argsChecked) body.calls.checkCheckedArgs(m.nameLoc, m.args, gfn.params, gfn.name,
                    tc.unitT)
                          else body.calls.checkArgsList(m.nameLoc, m.args, gfn.params, gfn.name, tc.unitT)
                if (m.safe && !tr.argsChecked) scopes.fnState().facts = checker.intersectFacts(before,
                    scopes.fnState().facts)
                for (a in m.args) if (a.mutates) m.mutates = true
                val ret = body.ensureReturnType(gfn, m.nameLoc)
                if (!m.safe && rt.nullable) {
                    body.nullableReceiverError(m.nameLoc, rt)
                    return tc.errorT
                }
                if (res.isError()) return res
                if (res.isNothing() && !m.safe) return res
                return if (m.safe) body.names.safeResult(ret, m.nameLoc) else ret
            }
            val fn = checker.findMethod(c, m.name)
            if (fn == null) {
                val prop = checker.findProp(c, m.name)
                if (prop != null) {
                    body.names.checkPropAccess(prop, m.nameLoc)
                    if (m.receiver is ThisExpr) body.names.checkInitialized(prop, m.nameLoc)
                    val pt = body.ensureType(prop, m.nameLoc)
                    if (tc.nonNull(pt).isKind(SemTypeKind.Func)) {
                        m.mutates = true
                        if (!m.typeArgs.isEmpty()) {
                            for (a in m.args) body.checkExpr(a)
                            checker.error(m.nameLoc, "'${m.name}' does not take type arguments")
                            return tc.errorT
                        }
                        if (pt.nullable) {
                            for (a in m.args) body.checkExpr(a)
                            checker.error(m.nameLoc,
                                "cannot directly invoke nullable function property '${m.name}' of " +
                                "type ${pt.name()}; use '?.invoke(...)' or '!!'")
                            return tc.errorT
                        }
                        m.prop = prop
                        m.closureType = pt
                        val before = scopes.fnState().facts.copy()
                        val res = body.calls.checkFuncCallArgs(m.nameLoc, m.args, pt, m.name)
                        if (m.safe) scopes.fnState().facts = checker.intersectFacts(before, scopes.fnState().facts)
                        if (!m.safe && rt.nullable) {
                            body.nullableReceiverError(m.nameLoc, rt)
                            return tc.errorT
                        }
                        if (res.isError()) return res
                        if (res.isNothing() && !m.safe) return res
                        return if (m.safe) body.names.safeResult(res, m.nameLoc) else res
                    }
                    for (a in m.args) body.checkExpr(a)
                    checker.error(m.nameLoc, "'${m.name}' is a property of ${c.prettyName()}, not a method")
                } else {
                    for (a in m.args) body.checkExpr(a)
                    checker.error(m.nameLoc, "unresolved reference '${m.name}' on ${rt.name()}")
                }
                return tc.errorT
            }
            if (!m.typeArgs.isEmpty()) {
                for (a in m.args) body.checkExpr(a)
                checker.error(m.nameLoc, "'${m.name}' does not take type arguments")
                return tc.errorT
            }
            body.names.checkFunAccess(fn, m.nameLoc)
            m.fn = fn
            m.dispatchOwner = c
            val before = scopes.fnState().facts.copy()
            val res = body.calls.checkArgsList(m.nameLoc, m.args, fn.params, fn.name, tc.unitT)
            if (m.safe) scopes.fnState().facts = checker.intersectFacts(before, scopes.fnState().facts)
            for (a in m.args) if (a.mutates) m.mutates = true
            val ret = body.ensureReturnType(fn, m.nameLoc)
            if (!m.safe && rt.nullable) {
                body.nullableReceiverError(m.nameLoc, rt)
                return tc.errorT
            }
            if (res.isError()) return res
            if (res.isNothing() && !m.safe) return res
            return if (m.safe) body.names.safeResult(ret, m.nameLoc) else ret
        }

        if (base.isKind(SemTypeKind.Func) && !rt.isError() && m.name == "invoke") {
            m.mutates = true
            if (!m.typeArgs.isEmpty()) {
                for (a in m.args) body.checkExpr(a)
                checker.error(m.nameLoc, "'invoke' does not take type arguments")
                return tc.errorT
            }
            m.builtin = Builtin.ClosureInvoke
            m.closureType = base
            val before = scopes.fnState().facts.copy()
            val res = body.calls.checkFuncCallArgs(m.nameLoc, m.args, base, "invoke")
            if (m.safe) scopes.fnState().facts = checker.intersectFacts(before, scopes.fnState().facts)
            if (rt.isNothing()) return tc.nothingT
            if (!m.safe && rt.nullable) {
                body.nullableReceiverError(m.nameLoc, rt)
                return tc.errorT
            }
            if (res.isError()) return res
            if (res.isNothing() && !m.safe) return res
            return if (m.safe) body.names.safeResult(res, m.nameLoc) else res
        }

        if (base is ArrayType && !rt.isError() && isArrayMethod(m.name)) return checkArrayMethod(m, rt, base)
        if (base is ArrayType && !rt.isError() && m.name == "asRef") return checkStructView(m, rt, base)

        // Built-in primitive methods
        val n = m.name
        val isShift = n == "shl" || n == "shr" || n == "ushr"
        for (a in m.args) {
            val hint = if (isShift) tc.intT else if (tc.nonNull(rt).isIntegral()) tc.nonNull(rt) else null
            body.checkExpr(a, hint)
            if (a.mutates) m.mutates = true
        }
        if (rt.isError()) return tc.errorT
        for (a in m.args) if (a.type.isError()) return tc.errorT
        if (rt.isNothing()) return tc.nothingT
        for (a in m.args) if (a.type.isNothing()) return tc.nothingT
        if (rt.nullable && !m.safe) {
            body.nullableReceiverError(m.nameLoc, rt)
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
                    checker.error(m.nameLoc, "'$n' expects 0 arguments")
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
            if (m.args.size() != 1 || !body.require(m.args[0], pt)) return tc.errorT
            m.builtin = if (n == "and") Builtin.And else if (n == "or") Builtin.Or else Builtin.Xor
            return primitiveResult(m, pt)
        }
        if (isShift && pt.isIntegral() && !(n == "ushr" && pt.isUnsigned())) {
            if (m.args.size() != 1 || !body.require(m.args[0], tc.intT)) return tc.errorT
            m.builtin = if (n == "shl") Builtin.Shl else if (n == "shr") Builtin.Shr else Builtin.Ushr
            return primitiveResult(m, pt)
        }
        if (m.infix && n == "by")
            checker.error(m.nameLoc, "'by' follows a property's name and type, not an initializer: write " +
                "'val x: T by delegate' without '='")
        else if (m.infix)
            checker.error(m.nameLoc, "unresolved infix function '$n' for ${rt.name()}")
        else
            checker.error(m.nameLoc, "unresolved reference '$n' on ${rt.name()}")
        return tc.errorT
    }

    // `x?.toLong()` on an `Int?` gives `Long?`.
    private fun primitiveResult(m: MemberCallExpr, t: SemType): SemType =
        if (m.safe) body.names.safeResult(t, m.nameLoc) else t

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
}
