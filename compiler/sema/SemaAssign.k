import kit.collection.*
import kit.core.*

private type AssignTarget = (v: VarSym?, type: SemType?)

// What is being done to an assignment target.
private class TargetUse(
    val augName: String,  // the `*Assign` operator of a compound assignment, else empty
    val value: Expr?      // the right side of `=`
) {
    var readOnly: Boolean = false  // the target cannot be assigned, but its value has `augName`
    var stored: Boolean = false    // `set` already checked the value
}

private fun augmentedName(op: BinaryOp): String = binaryOperatorName(op)!! + "Assign"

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

    // Whether the read-only target of type `t` can still be changed by `+=`.
    private fun changedInPlace(use: TargetUse, t: SemType): Boolean {
        if (use.augName.isEmpty() || !body.operators.has(t, use.augName)) return false
        use.readOnly = true
        return true
    }

    private fun checkAssignTarget(target: Expr, what: String, needsRead: Boolean, use: TargetUse): AssignTarget {
        if (target is NameExpr) {
            val v = scopes.lookupLocal(target.name)
            if (v != null) {
                target.sym = v
                target.type = v.type
                if (v.type.isError()) return (null, null)
                if (v.isVal && !changedInPlace(use, v.type)) {
                    checker.error(target.loc, "'${target.name}' is a val and cannot be reassigned")
                    return (null, null)
                }
                // `x += 1` and `x++` work on the value a smart cast shows.
                if (needsRead && v.type.isValueOptional()) target.type = scopes.fnState().facts.find(v) ?: v.type
                // An object operator works on what a smart cast shows, too.
                if (!use.augName.isEmpty() && v.type.nullable) target.type = scopes.fnState().facts.find(v) ?: v.type
                return (v, target.type)
            }
            val cc = scopes.curClass()
            if (cc != null) {
                val prop = checker.findProp(cc, target.name)
                if (prop != null) {
                    scopes.captureThis()
                    target.prop = prop
                    body.names.checkPropAccess(prop, target.loc)
                    body.names.checkInitialized(prop, target.loc)
                    val pt = body.ensureType(prop, target.loc)
                    target.type = pt
                    if (prop.isVal && !changedInPlace(use, pt)) {
                        checker.error(target.loc, "'${target.name}' is a val and cannot be reassigned")
                        return (null, null)
                    }
                    return (null, if (pt.isError()) null else pt)
                }
            }
            val g = checker.topLevel.globals[checker.topKey(target.name, target.loc)]
            if (g != null) {
                target.global = g
                checker.checkTopAccess(g.loc.fileId, g.isPrivate, g.name, target.loc)
                body.names.checkInitialized(g, target.loc)
                val gt = body.ensureType(g, target.loc)
                target.type = gt
                if (g.isVal && !changedInPlace(use, gt)) {
                    checker.error(target.loc, "'${target.name}' is a val and cannot be reassigned")
                    return (null, null)
                }
                return (null, if (gt.isError()) null else gt)
            }
            body.checkExpr(target)
            if (target.objectRef != null) checker.error(target.loc, "'${target.name}' is an object and cannot be reassigned")
            return (null, null)
        }
        if (target is MemberExpr && target.name.isEmpty()) {
            // Share the incomplete member read's handling of enum, type and package receivers.
            target.type = body.names.checkMember(target)
            return (null, null)
        }
        if (target is MemberExpr && !target.safe && body.names.isPackageRef(target.receiver)) {
            val q = NameExpr(target.nameLoc, "${body.names.dottedPath(target.receiver)}.${target.name}")
            target.qualified = q
            val r = checkAssignTarget(q, what, needsRead, use)
            target.type = q.type
            return r
        }
        if (target is MemberExpr) {
            val ec = body.names.resolveEnumReceiver(target.receiver)
            if (ec != null) {
                checker.checkTopAccess(ec.fileId, ec.isPrivate, ec.name, target.receiver.loc)
                target.type = tc.errorT
                if (target.name == "entries" || target.name in ec.enumEntriesByName)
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
                body.names.checkPropAccess(prop, target.nameLoc)
                if (target.receiver is ThisExpr) body.names.checkInitialized(prop, target.nameLoc)
                val pt = body.ensureType(prop, target.nameLoc)
                target.type = pt
                if (prop.isVal && !changedInPlace(use, pt)) {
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
                for (i in target.args) body.checkExpr(i)
                target.type = tc.errorT
                return (null, null)
            }
            if (tt.isNothing()) {
                for (i in target.args) body.checkExpr(i)
                target.type = tc.nothingT
                return (null, tc.nothingT)
            }
            if (tt.nullable) {
                for (i in target.args) body.checkExpr(i)
                body.nullableReceiverError(target.loc, tt)
                target.type = tc.errorT
                return (null, null)
            }
            if (tt is ArrayType) {
                body.allowInlineRef(target.target)
                if (!body.operators.oneIndex(target, tt)) {
                    target.type = tc.errorT
                    return (null, null)
                }
                val index = target.args[0]
                if (tt.arrayKind != ArrayKind.Mutable && !changedInPlace(use, tt.elem)) {
                    body.checkExpr(index)
                    checker.error(target.loc,
                        "cannot assign to an element of ${tt.name()}: only an Array can be written to")
                    target.type = tc.errorT
                    return (null, null)
                }
                val it = body.checkExpr(index, tc.intT)
                target.mutates = target.target.mutates || index.mutates
                if (it.isError()) {
                    target.type = tc.errorT
                    return (null, null)
                }
                if (it.isNothing()) {
                    target.type = tc.nothingT
                    return (null, tc.nothingT)
                }
                if (!body.require(index, tc.intT)) {
                    target.type = tc.errorT
                    return (null, null)
                }
                target.type = tt.elem
                return (null, target.type)
            }
            return checkIndexedObject(target, tt, needsRead, use)
        }
        body.checkExpr(target)
        checker.error(startOf(target), "invalid target for $what")
        return (null, null)
    }

    // `a[i, ...]` on an object. A plain store is one call of `set`; `+=` and `++` call `get` here, and `set` once
    // the new value's type is known (`finishStore`).
    private fun checkIndexedObject(target: IndexExpr, tt: SemType, needsRead: Boolean, use: TargetUse): AssignTarget {
        val ops = body.operators
        target.type = tc.errorT
        val value = use.value
        if (!needsRead && value != null) {
            if (!ops.has(tt, "set")) {
                for (i in target.args) body.checkExpr(i)
                checker.error(target.loc, "type ${tt.name()} does not support indexed assignment")
                return (null, null)
            }
            val args = ArrayList<Expr>()
            args.addAll(target.args)
            args.add(value)
            val call = ops.call(target.loc, target.target, "set", args, null, "indexed assignment")
            target.setCall = call
            target.mutates = call.mutates
            use.stored = true
            if (!call.type.isError()) target.type = if (value.type.isNothing()) tc.nothingT else value.type
            return (null, null)
        }
        if (!ops.has(tt, "get")) {
            for (i in target.args) body.checkExpr(i)
            checker.error(target.loc, "type ${tt.name()} does not support compound indexed assignment")
            return (null, null)
        }
        val receiver = ops.temp(target.target)
        target.receiverTemp = receiver
        target.mutates = target.target.mutates
        val args = ArrayList<Expr>()
        val n = target.args.size()
        for (k in 0 until n) {
            val index = target.args[k]
            body.checkExpr(index, ops.agreedParam(tt, "get", n, k))
            target.mutates = target.mutates || index.mutates
            if (index.type.isError()) return (null, null)
            if (index.type.isNothing()) {
                target.type = tc.nothingT
                return (null, tc.nothingT)
            }
            val temp = ops.temp(index)
            target.indexTemps.add(temp)
            args.add(temp)
        }
        val call = ops.call(target.loc, receiver, "get", args, null, "indexed assignment")
        target.getCall = call
        target.type = call.type
        return (null, if (call.type.isError()) null else call.type)
    }

    // The `set` call that stores the `value` of a compound assignment to `a[i, ...]`.
    private fun finishStore(target: IndexExpr, value: SemType) {
        val receiver = target.receiverTemp ?: return
        val tt = receiver.type
        if (!body.operators.has(tt, "set")) {
            checker.error(target.loc, "type ${tt.name()} does not support compound indexed assignment")
            return
        }
        val args = ArrayList<Expr>()
        for (t in target.indexTemps) args.add(body.operators.typedTemp(target.loc, t.type, t))
        val valueTemp = body.operators.typedTemp(target.loc, value, null)
        target.valueTemp = valueTemp
        args.add(valueTemp)
        val storeReceiver = body.operators.typedTemp(target.loc, tt, receiver)
        target.setCall = body.operators.call(target.loc, storeReceiver, "set", args, null, "indexed assignment")
    }

    // `target += value` on an object: `plusAssign`, or else `target = target.plus(value)`.
    private fun checkCompoundOperator(a: AssignStmt, op: BinaryOp, t: SemType, use: TargetUse): Boolean {
        val ops = body.operators
        val name = binaryOperatorName(op)!!
        val spelled = "operator '${binOpText(op)}='"
        val target = a.target
        val indexed = target is IndexExpr && target.receiverTemp != null
        // `plusAssign` would change only the copy of a struct that `get` returns.
        val inPlace = ops.has(t, use.augName) && !(indexed && t.isStruct())
        val copying = ops.overloads(op, t)
        val args = ArrayList<Expr>()
        args.add(a.value)
        if (inPlace && copying && !use.readOnly) {
            checker.error(a.loc, "$spelled is ambiguous: ${t.name()} has both '$name' and '${use.augName}'")
            body.checkExpr(a.value)
            return false
        }
        if (inPlace) {
            var receiver = target
            if (indexed) {
                val old = ops.typedTemp(target.loc, t, null)
                a.oldTemp = old
                receiver = old
            }
            val call = ops.call(a.loc, receiver, use.augName, args, null, spelled)
            a.augCall = call
            val rt = call.type
            if (!rt.isError() && !rt.isNothing() && !rt.isKind(SemTypeKind.Unit))
                checker.error(a.loc, "'${use.augName}' must return Unit to be used for $spelled, not ${rt.name()}")
            return a.value.type.isNothing()
        }
        if (!copying || use.readOnly) {
            checker.error(a.loc, "$spelled cannot be applied to ${t.name()}")
            body.checkExpr(a.value)
            return false
        }
        val old = ops.typedTemp(target.loc, t, null)
        a.oldTemp = old
        val call = ops.call(a.loc, old, name, args, null, spelled)
        a.combine = call
        if (a.value.type.isNothing()) return true
        if (!call.type.isError() && body.require(call, t) && target is IndexExpr) finishStore(target, call.type)
        return false
    }

    internal fun checkIncDec(e: IncDecExpr): SemType {
        e.mutates = true
        val t = checkAssignTarget(e.target, if (e.increment) "'++'" else "'--'", true, TargetUse("", null))
        val ty = t.type ?: return tc.errorT
        checker.analysis?.checked(e.target)
        if (ty.isNothing()) return tc.nothingT
        if (!ty.isNumeric()) {
            checker.error(e.loc, "operator '${if (e.increment) "++" else "--"}' cannot be applied to ${ty.name()}")
            return tc.errorT
        }
        val target = e.target
        if (target is IndexExpr) finishStore(target, ty)
        return ty
    }

    internal fun checkAssign(a: AssignStmt): Boolean {
        val op = a.op
        val use = if (op != null) TargetUse(augmentedName(op), null) else TargetUse("", a.value)
        val target = checkAssignTarget(a.target, "assignment", op != null, use)
        if (use.stored) return a.value.type.isNothing()
        val vt = target.type
        if (vt != null) checker.analysis?.checked(a.target)
        if (op != null && vt != null && (body.operators.has(vt, use.augName) || body.operators.overloads(op, vt)))
            return checkCompoundOperator(a, op, vt, use)
        val hint = if (vt != null && !vt.isNothing()) vt else null
        var t = tc.errorT
        if (op != null) {
            t = body.exprs.checkLiteralOperand(a.value, hint)
            if (vt != null && body.binaryRules.poisonedPair(vt, t) == null && (vt !== t || !vt.isNumeric())) {
                checker.error(a.loc, "operator '${binOpText(op)}=' cannot be applied to ${vt.name()} and ${t.name()}")
            }
        } else {
            t = body.checkExpr(a.value, hint)
            if (hint != null) body.require(a.value, hint)
        }
        val goal = a.target
        if (op != null && vt != null && !vt.isError() && !t.isError() && goal is IndexExpr) finishStore(goal, vt)
        val tv = target.v
        if (tv != null) {
            scopes.fnState().facts.erase(tv)
            if (!tv.boxed && tv.type.nullable && !t.nullable && (t.isRef() || t.isPrimitiveKind() || t.isParam() ||
                t.isStruct())) scopes.fnState().facts[tv] = tc.nonNull(tv.type)
        }
        return (vt != null && vt.isNothing()) || t.isNothing()
    }
}
