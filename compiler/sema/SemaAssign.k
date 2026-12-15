private type AssignTarget = (v: VarSym?, type: SemType?)

// Assignment: targets, compound assignment, `++`/`--`, and which struct
// values can be written in place.

class AssignChecker(val body: BodyChecker) {
    private val checker: Checker = body.checker
    private val tc: TypeContext = body.checker.prog.types
    private val scopes: BodyScopes = body.scopes

    // Whether the struct value `e` is stored somewhere it can be written
    // through: a `var` or `ref var` local, `this` in a struct method, a `var`
    // property, an element of an Array, or a byte view; also the struct inside a
    // `P?` stored in one of those (a smart cast or `!!`). Anything else is a copy,
    // including a local smart-cast from a box (`Any`, `ValueType`, `T`): its
    // slot holds a reference, and the struct read from it is a temporary.
    internal fun isMutablePlace(e: Expr): Boolean {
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
    internal fun isOptionalPayload(e: Expr): Boolean {
        if (e is NameExpr) {
            val sym = e.sym
            if (sym != null) return sym.type.isValueOptional()
            val g = e.global
            return g != null && g.type!!.isValueOptional()
        }
        return e is NotNullExpr && (e.operand.type.isValueOptional() || isOptionalPayload(e.operand))
    }

    private fun checkAssignTarget(target: Expr, what: String, needsRead: Boolean): AssignTarget {
        if (target is NameExpr) {
            val v = scopes.lookupLocal(target.name)
            if (v != null) {
                target.sym = v
                target.type = v.type
                if (v.type.isError()) return (null, null)
                if (v.isVal) {
                    checker.error(target.loc, "'${target.name}' is a val and cannot be reassigned")
                    return (null, null)
                }
                // `x += 1` and `x++` work on the value a smart cast shows.
                if (needsRead && v.type.isValueOptional()) target.type = scopes.fnState().facts.find(v) ?: v.type
                return (v, target.type)
            }
            val cc = scopes.curClass()
            if (cc != null) {
                val prop = checker.findProp(cc, target.name)
                if (prop != null) {
                    scopes.captureThis()
                    target.prop = prop
                    body.names.checkMemberAccess(prop.owner, prop.isPrivate, prop.name, target.loc)
                    body.names.checkInitialized(prop, target.loc)
                    val pt = body.ensureType(prop, target.loc)
                    target.type = pt
                    if (prop.isVal) {
                        checker.error(target.loc, "'${target.name}' is a val and cannot be reassigned")
                        return (null, null)
                    }
                    return (null, if (pt.isError()) null else pt)
                }
            }
            val g = checker.topLevel.globals[checker.topKey(target.name, target.loc)]
            if (g != null) {
                target.global = g
                checker.checkTopAccess(g.loc.file, g.isPrivate, g.name, target.loc)
                body.names.checkInitialized(g, target.loc)
                val gt = body.ensureType(g, target.loc)
                target.type = gt
                if (g.isVal) {
                    checker.error(target.loc, "'${target.name}' is a val and cannot be reassigned")
                    return (null, null)
                }
                return (null, if (gt.isError()) null else gt)
            }
            body.checkExpr(target)
            return (null, null)
        }
        if (target is MemberExpr && !target.safe && body.names.isPackageRef(target.receiver)) {
            val q = NameExpr(target.nameLoc, "${body.names.dottedPath(target.receiver)}.${target.name}")
            target.qualified = q
            val r = checkAssignTarget(q, what, needsRead)
            target.type = q.type
            return r
        }
        if (target is MemberExpr) {
            val ec = body.names.resolveEnumReceiver(target.receiver)
            if (ec != null) {
                checker.checkTopAccess(ec.fileId, ec.isPrivate, ec.name, target.receiver.loc)
                target.type = tc.errorT
                if (target.name == "entries" || ec.enumEntriesByName.containsKey(target.name))
                    checker.error(target.nameLoc, "'${target.name}' is a val and cannot be reassigned")
                else
                    checker.error(target.nameLoc, "unresolved enum entry '${target.name}' on '${ec.name}'")
                return (null, null)
            }
            val rt = body.checkExpr(target.receiver)
            target.mutates = target.receiver.mutates
            if (rt.isNothing()) {
                target.type = tc.nothingT
                return (null, tc.nothingT)
            }
            target.type = tc.errorT
            if (rt.isError()) return (null, null)
            if (target.safe) {
                checker.error(target.nameLoc, "$what through '?.' is not supported yet")
                return (null, null)
            }
            if (rt.nullable) {
                body.nullableReceiverError(target.nameLoc, rt)
                return (null, null)
            }
            val c = checker.classOf(rt)
            if (c != null) {
                val prop = checker.findProp(c, target.name)
                if (prop == null) {
                    checker.error(target.nameLoc, "unresolved reference '${target.name}' on ${rt.name()}")
                    return (null, null)
                }
                target.prop = prop
                body.names.checkMemberAccess(prop.owner, prop.isPrivate, prop.name, target.nameLoc)
                if (target.receiver is ThisExpr) body.names.checkInitialized(prop, target.nameLoc)
                val pt = body.ensureType(prop, target.nameLoc)
                target.type = pt
                if (prop.isVal) {
                    checker.error(target.nameLoc, "'${target.name}' is a val and cannot be reassigned")
                    return (null, null)
                }
                if (rt.isStruct() && !isMutablePlace(target.receiver)) {
                    checker.error(target.nameLoc,
                        "cannot assign to '${target.name}': the struct is a copy or held by a " +
                        "'val' (use a 'var' or 'ref var')")
                    return (null, null)
                }
                return (null, if (pt.isError()) null else pt)
            }
            if ((rt.isKind(SemTypeKind.String) && target.name == "length") ||
                (rt.isKind(SemTypeKind.Array) && (target.name == "size" || target.name == "lastIndex"))) {
                checker.error(target.nameLoc, "'${target.name}' is a val and cannot be reassigned")
                return (null, null)
            }
            checker.error(target.nameLoc, "unresolved reference '${target.name}' on ${rt.name()}")
            return (null, null)
        }
        if (target is IndexExpr) {
            val tt = body.checkExpr(target.target)
            if (tt.isError()) {
                body.checkExpr(target.index)
                target.type = tc.errorT
                return (null, null)
            }
            if (tt.isNothing()) {
                body.checkExpr(target.index)
                target.type = tc.nothingT
                return (null, tc.nothingT)
            }
            if (tt.nullable) {
                body.checkExpr(target.index)
                body.nullableReceiverError(target.loc, tt)
                target.type = tc.errorT
                return (null, null)
            }
            if (tt is ArrayType) {
                body.allowInlineRef(target.target)
                if (tt.arrayKind != ArrayKind.Mutable) {
                    body.checkExpr(target.index)
                    checker.error(target.loc,
                        "cannot assign to an element of ${tt.name()}: only an Array can be written to")
                    target.type = tc.errorT
                    return (null, null)
                }
                val it = body.checkExpr(target.index, tc.intT)
                target.mutates = target.target.mutates || target.index.mutates
                if (it.isError()) {
                    target.type = tc.errorT
                    return (null, null)
                }
                if (it.isNothing()) {
                    target.type = tc.nothingT
                    return (null, tc.nothingT)
                }
                if (!body.require(target.index, tc.intT)) {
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
                    body.checkExpr(target.index)
                    checker.error(target.loc, "type ${tt.name()} does not support indexed assignment")
                    target.type = tc.errorT
                    return (null, null)
                }
                body.names.checkMemberAccess(setFn.owner!!, setFn.isPrivate, setFn.name, target.loc)
                checker.errorChecks.requireInfallible(setFn, target.loc, "indexed assignment")
                val idxWant = setFn.params[0].type
                val valWant = setFn.params[1].type
                val it = body.checkExpr(target.index, idxWant)
                target.mutates = target.target.mutates || target.index.mutates
                if (it.isError()) {
                    target.type = tc.errorT
                    return (null, null)
                }
                if (it.isNothing()) {
                    target.type = tc.nothingT
                    return (null, tc.nothingT)
                }
                if (!body.require(target.index, idxWant)) {
                    target.type = tc.errorT
                    return (null, null)
                }
                if (needsRead) {
                    val getFn = checker.findByArity(c, "get", 1)
                    if (getFn == null || getFn.params.size() != 1 || getFn.params[0].type !== idxWant) {
                        checker.error(target.loc, "type ${tt.name()} does not support compound indexed assignment")
                        target.type = tc.errorT
                        return (null, null)
                    }
                    body.names.checkMemberAccess(getFn.owner!!, getFn.isPrivate, getFn.name, target.loc)
                    checker.errorChecks.requireInfallible(getFn, target.loc, "indexed assignment")
                    val gr = body.ensureReturnType(getFn, target.loc)
                    if (gr !== valWant && !gr.isError()) {
                        checker.error(target.loc, "indexed $what requires matching get/set types")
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
            body.checkExpr(target.index)
            checker.error(target.loc, "a value of type ${tt.name()} cannot be indexed")
            target.type = tc.errorT
            return (null, null)
        }
        body.checkExpr(target)
        checker.error(startOf(target), "invalid target for $what")
        return (null, null)
    }

    internal fun checkIncDec(e: IncDecExpr): SemType {
        e.mutates = true
        val t = checkAssignTarget(e.target, if (e.increment) "'++'" else "'--'", true)
        val ty = t.type ?: return tc.errorT
        if (ty.isNothing()) return tc.nothingT
        if (!ty.isNumeric()) {
            checker.error(e.loc, "operator '${if (e.increment) "++" else "--"}' cannot be applied to ${ty.name()}")
            return tc.errorT
        }
        return ty
    }

    internal fun checkAssign(a: AssignStmt): Boolean {
        val target = checkAssignTarget(a.target, "assignment", a.op != null)
        val vt = target.type
        val hint = if (vt != null && !vt.isNothing()) vt else null
        var t = tc.errorT
        val op = a.op
        if (op != null) {
            t = body.exprs.checkLiteralOperand(a.value, hint)
            if (vt != null && body.binaryRules.poisonedPair(vt, t) == null && (vt !== t || !vt.isNumeric())) {
                checker.error(a.loc, "operator '${binOpText(op)}=' cannot be applied to ${vt.name()} and ${t.name()}")
            }
        } else {
            t = body.checkExpr(a.value, hint)
            if (hint != null) body.require(a.value, hint)
        }
        val tv = target.v
        if (tv != null) {
            scopes.fnState().facts.erase(tv)
            if (!tv.boxed && tv.type.nullable && !t.nullable && (t.isRef() || t.isPrimitiveKind() || t.isParam() ||
                t.isStruct())) scopes.fnState().facts.set(tv, tc.nonNull(tv.type))
        }
        return (vt != null && vt.isNothing()) || t.isNothing()
    }
}
