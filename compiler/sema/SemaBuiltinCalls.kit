// Calls of built-ins: `println`, the array constructors and literals, `hashOf`.

import kit.collection.*
import kit.core.*

class BuiltinCallChecker(val body: BodyChecker) {
    private val checker: Checker = body.checker
    private val prog: Program = body.checker.prog
    private val tc: TypeContext = body.checker.prog.types
    private val scopes: BodyScopes = body.scopes

    private fun checkAllArgs(c: CallExpr, hint: SemType?) {
        for (a in c.args) {
            body.checkExpr(a, hint)
            if (a.mutates) c.mutates = true
        }
    }

    private fun builtinArity(c: CallExpr, want: Int): Boolean {
        if (c.args.size() == want) return true
        checker.error(c.loc, "'${c.callee}' expects $want argument${if (want == 1) "" else "s"}, got ${c.args.size()}")
        return false
    }

    private fun builtinNoTypeArgs(c: CallExpr): Boolean {
        if (c.typeArgs.isEmpty()) return true
        checker.error(c.loc, "'${c.callee}' does not take type arguments")
        return false
    }

    private fun poisonedArgs(c: CallExpr): SemType? {
        for (a in c.args) if (a.type.isError()) return tc.errorT
        for (a in c.args) if (a.type.isNothing()) return tc.nothingT
        return null
    }

    // println, array constructors and array literals. Returns null if
    // `c.callee` is not a built-in.
    internal fun checkBuiltinCall(c: CallExpr, expected: SemType?): SemType? {
        val n = c.callee
        if (n == "println") {
            checkAllArgs(c, null)
            val bt = CallBuiltin(Builtin.Println)
            c.target = bt
            if (!builtinNoTypeArgs(c) || c.args.size() > 1) {
                if (c.args.size() > 1) builtinArity(c, 1)
                return tc.errorT
            }
            val p = poisonedArgs(c)
            if (p != null) return p
            if (c.args.isEmpty()) return tc.unitT
            val t = c.args[0].type
            // The runtime prints these itself; the rest as a string template would.
            if ((!t.nullable && (t.isNumeric() || t.isKind(SemTypeKind.Boolean) || t.isNarrowInt())) ||
                t.isKind(SemTypeKind.String) || t.isKind(SemTypeKind.Null))
                return tc.unitT
            val text = body.templates.templateString(c.args[0], "printed") ?: return tc.errorT
            bt.printed = text
            if (text.mutates) c.mutates = true
            return tc.unitT
        }

        if (n == "arrayOfNulls") {
            c.target = CallBuiltin(Builtin.NewArray)
            checkAllArgs(c, tc.intT)
            if (c.typeArgs.size() != 1) {
                checker.error(c.loc, "'arrayOfNulls' needs a type argument, as in 'arrayOfNulls<String>(n)'")
                return tc.errorT
            }
            val elem = checker.resolveType(c.typeArgs[0])
            if (!builtinArity(c, 1) || elem.isError()) return tc.errorT
            if (!body.require(c.args[0], tc.intT)) return tc.errorT
            if (!elem.isRef() && !elem.isParam() && !elem.isPrimitiveKind() && elem.kind != SemTypeKind.Struct) {
                checker.error(c.typeArgs[0].loc, "'arrayOfNulls<${elem.name()}>' is not supported: there is no " +
                    "nullable ${elem.name()}")
                return tc.errorT
            }
            val p = poisonedArgs(c)
            if (p != null) return p
            return tc.arrayOf(tc.nullable(elem))
        }
        if (n == "arrayOf") {
            c.target = CallBuiltin(Builtin.ArrayOf)
            var elem: SemType? = null
            if (c.typeArgs.size() > 1) {
                checker.error(c.loc, "'arrayOf' takes one type argument")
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
                if (elem != null && elem.isPrimitiveKind() && !elem.nullable) body.exprs.checkLiteralOperand(a, elem)
                else body.checkExpr(a, elem)
                val t = a.type
                if (a.mutates) c.mutates = true
                if (elem != null) {
                    if (!body.require(a, elem)) ok = false
                } else if (joined == null) {
                    joined = t
                } else {
                    val j = checker.join(joined, t)
                    if (j != null) {
                        joined = j
                    } else {
                        checker.error(startOf(a), "arrayOf elements have incompatible types ${joined.name()} and " +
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
                checker.error(c.loc,
                    "cannot infer the element type of 'arrayOf'; add a type argument, as in 'arrayOf<String>()'")
                return tc.errorT
            }
            if (fin.isUnit() || fin.isNothing()) {
                checker.error(c.loc, "arrays of ${fin.name()} are not supported")
                return tc.errorT
            }
            return tc.arrayOf(fin)
        }
        if (n == "allocArray" && prog.isStdlib(c.loc.fileId)) {
            c.target = CallBuiltin(Builtin.AllocArray)
            checkAllArgs(c, tc.intT)
            if (c.typeArgs.size() != 1) {
                checker.error(c.loc, "'allocArray' needs one type argument")
                return tc.errorT
            }
            val elem = checker.resolveType(c.typeArgs[0])
            if (!builtinArity(c, 1) || elem.isError()) return tc.errorT
            if (!body.require(c.args[0], tc.intT)) return tc.errorT
            if (elem.isUnit() || elem.isNothing()) {
                checker.error(c.typeArgs[0].loc, "'allocArray<${elem.name()}>' is not supported")
                return tc.errorT
            }
            val p = poisonedArgs(c)
            if (p != null) return p
            return tc.arrayOf(elem)
        }
        if (n == "defaultValue" && prog.isStdlib(c.loc.fileId)) {
            c.target = CallBuiltin(Builtin.DefaultValue)
            checkAllArgs(c, null)
            if (c.typeArgs.size() != 1) {
                checker.error(c.loc, "'defaultValue' needs one type argument")
                return tc.errorT
            }
            val t = checker.resolveType(c.typeArgs[0])
            if (!builtinArity(c, 0) || t.isError()) return tc.errorT
            if (!t.hasValue()) {
                checker.error(c.typeArgs[0].loc, "'defaultValue<${t.name()}>' is not supported")
                return tc.errorT
            }
            return t
        }
        if (n == "sizeOf" || n == "alignOf") {
            val bt = CallBuiltin(if (n == "sizeOf") Builtin.SizeOf else Builtin.AlignOf)
            c.target = bt
            checkAllArgs(c, null)
            if (c.typeArgs.size() != 1) {
                checker.error(c.loc, "'$n' needs one struct type argument")
                return tc.errorT
            }
            if (!builtinArity(c, 0)) return tc.errorT
            val t = checker.resolveType(c.typeArgs[0])
            if (t.isError()) return t
            if (!t.isStruct()) {
                checker.error(c.typeArgs[0].loc, "'$n' needs a concrete struct type, not ${t.name()}")
                return tc.errorT
            }
            val cls = (t as StructType).cls
            if (cls.isGenericDef() || !cls.runtimeTypeArgs().isEmpty()) {
                checker.error(c.typeArgs[0].loc, "'$n' needs a non-generic struct, not ${t.name()}")
                return tc.errorT
            }
            bt.layoutStruct = cls
            return tc.longT
        }
        if (n == "hashOf") {
            val bt = CallBuiltin(Builtin.HashOf)
            c.target = bt
            checkAllArgs(c, null)
            if (!builtinNoTypeArgs(c) || !builtinArity(c, 1)) return tc.errorT
            val p = poisonedArgs(c)
            if (p != null) return p
            val at = c.args[0].type
            if (!at.hasValue() && !at.isKind(SemTypeKind.Null)) {
                checker.error(startOf(c.args[0]), "'hashOf' cannot be applied to ${at.name()}")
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
                    val hr = body.ensureReturnType(hm, c.loc)
                    if (hr.isKind(SemTypeKind.ULong) && (!hm.isPrivate || scopes.curClass() === hm.owner)) {
                        bt.hashFn = hm
                        bt.hashOwner = hc
                    }
                }
            }
            return tc.ulongT
        }
        val ctorKind = arrayKindOf(n)
        if (ctorKind == ArrayKind.ReadOnly) {
            checkAllArgs(c, null)
            checker.error(c.loc,
                "'ReadOnlyArray' cannot be constructed; pass an Array or an ImmutableArray where one is expected")
            return tc.errorT
        }
        if (ctorKind != null) {
            if (c.typeArgs.size() > 1) {
                checkAllArgs(c, null)
                checker.error(c.loc, "'$n' takes at most one type argument")
                return tc.errorT
            }
            if (c.args.size() == 1) {  // Array<Int>(n): primitive elements start at zero
                var zeroed: SemType? = null
                if (c.typeArgs.size() == 1) zeroed = checker.resolveType(c.typeArgs[0])
                else if (expected != null && expected is ArrayType) zeroed = expected.elem
                if (zeroed != null && zeroed is StructType && !zeroed.nullable && !zeroed.cls.structZeroValid) {
                    checkAllArgs(c, tc.intT)
                    checker.error(c.loc,
                        "'$n<${zeroed.name()}>(n)' needs an initializer lambda: zero bytes are not a valid " +
                        "${zeroed.name()}, which holds a non-null reference")
                    return tc.errorT
                }
                if (zeroed != null && (zeroed.isPrimitiveKind() || zeroed.kind == SemTypeKind.Struct)) {
                    c.target = CallBuiltin(Builtin.NewArray)
                    checkAllArgs(c, tc.intT)
                    if (!body.require(c.args[0], tc.intT)) return tc.errorT
                    val p = poisonedArgs(c)
                    if (p != null) return p
                    return tc.arrayOfKind(zeroed, ctorKind)
                }
            }
            if (c.args.size() != 2) {
                checkAllArgs(c, null)
                if (c.args.size() < 2)
                    checker.error(c.loc,
                        "the '$n' constructor needs an initializer lambda, which expects (size, init); " +
                        "use 'arrayOfNulls<T>(n)' or 'arrayOf(...)'")
                else
                    checker.error(c.loc, "'$n' expects 2 arguments, got ${c.args.size()}")
                return tc.errorT
            }
            c.target = CallBuiltin(Builtin.ArrayInit)
            c.mutates = true
            body.checkExpr(c.args[0], tc.intT)
            var ok = body.require(c.args[0], tc.intT)
            var elem: SemType? = null
            if (c.typeArgs.size() == 1) {
                val a0 = c.typeArgs[0]
                val e = checker.resolveType(a0)
                if (e.isError()) {
                    body.checkExpr(c.args[1])
                    return tc.errorT
                }
                if (e.isUnit() || e.isNothing()) {
                    checker.error(a0.loc, "arrays of ${e.name()} are not supported")
                    body.checkExpr(c.args[1])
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
                body.checkExpr(c.args[1], wantFn)
                if (!body.require(c.args[1], wantFn)) ok = false
            } else {
                val arg1 = c.args[1]
                var fnT: SemType = tc.errorT
                if (arg1 is LambdaExpr) {
                    fnT = body.lambdas.checkLambdaRaw(arg1, ps, null, null, false)
                    arg1.type = fnT
                } else {
                    fnT = body.checkExpr(arg1)
                }
                if (fnT.isError()) return tc.errorT
                if (fnT !is FuncType || fnT.nullable || fnT.params.size() != 1 || fnT.params[0] !== tc.intT) {
                    checker.error(startOf(arg1), "type mismatch: expected (Int) -> T, found ${fnT.name()}")
                    return tc.errorT
                }
                elem = fnT.ret
            }
            if (!ok) return tc.errorT
            val p = poisonedArgs(c)
            if (p != null) return p
            val fin = elem
            if (fin.isError()) return tc.errorT
            if (fin.isUnit() || fin.isNothing()) {
                checker.error(c.loc, "arrays of ${fin.name()} are not supported")
                return tc.errorT
            }
            if (fin.isKind(SemTypeKind.Null)) {
                checker.error(c.loc,
                    "cannot infer the element type of 'Array'; add a type argument, as in 'Array<String?>(n) { null }'")
                return tc.errorT
            }
            return tc.arrayOfKind(fin, ctorKind)
        }
        if (!c.typeArgs.isEmpty()) {
            checkAllArgs(c, null)
            checker.error(c.loc, "unresolved reference '$n'")
            return tc.errorT
        }
        return null
    }
}
