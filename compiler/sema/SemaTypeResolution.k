// From type syntax to types: built-in and declared names, aliases, and the
// type arguments a type test takes from its subject.

import kit.collection.*
import kit.core.*

class TypeResolution(val checker: Checker) {
    private val prog: Program = checker.prog
    private val tc: TypeContext = checker.prog.types
    // The target of the type test being resolved, and its subject (see resolveTestType).
    private var testNode: TypeNode? = null
    private var testSubject: SemType? = null

    fun resolveType(tn: TypeNode): SemType {
        if (tn.name == "<error>") return tc.errorT
        val t = resolveBaseType(tn)
        if (t.isError()) return t
        if (!tn.nullable) return t
        if (t.isUnit() || t.isNothing()) {
            checker.error(tn.loc, "type '${t.name()}?' is not supported")
            return tc.errorT
        }
        return tc.nullable(t)
    }

    // The error type a return type or an `error set` names: one error, a set of
    // them, or `Error`.
    fun resolveErrorType(tn: TypeNode): SemType {
        if (tn.isErrorSet) return errorSet(tn)
        val t = resolveType(tn)
        if (t.isError() || (isErrorType(t) && !t.nullable)) return t
        checker.error(tn.loc, "'${t.name()}' is not an error type")
        return tc.errorT
    }

    private fun errorSet(tn: TypeNode): SemType {
        val members = ArrayList<ClassSym>()
        val params = ArrayList<TypeParamSym>()
        var erased = false  // one of them is a set in place of an error parameter
        var bad = false
        for (m in tn.args) {
            val t = resolveErrorType(m)
            if (t !is ClassType) {
                bad = true
                continue
            }
            members.addAll(errorMembers(t))
            params.addAll(t.errorParams)
            if (t.errors != null) erased = true
        }
        if (bad) return tc.errorT
        if (erased) return tc.erasedUnion(prog.errorClass!!, members, params)
        return tc.errorUnion(prog.errorClass!!, members, params)
    }

    // The target `tn` of a type test (`is`, `!is`, `as`, `as?`, a `when` `is`
    // branch) on a subject of static type `subject` (null: a `when` without a
    // subject). A generic class written without type arguments takes them from
    // the subject; anywhere else this is resolveType.
    fun resolveTestType(tn: TypeNode, subject: SemType?): SemType {
        val savedNode = testNode
        val savedSubject = testSubject
        testNode = tn
        testSubject = subject
        val t = resolveType(tn)
        testNode = savedNode
        testSubject = savedSubject
        return t
    }

    // The generic definition of an instance (or the class itself).
    private fun templateOf(c: ClassSym): ClassSym = c.genericDef ?: c

    // The type arguments of generic class `gtpl` for a type test on a subject
    // of type `subject`, as Kotlin infers them: `x is Fail` with x: Outcome<T>
    // means Fail<T>. They come from the subject's supertypes matched against
    // the supertypes of the definition (`class Ok<T> : Outcome<T>`, whose
    // arguments are written in its own parameters). The type arguments must
    // all be determined: a parameter the subject does not fix, or one it fixes
    // two ways, is an error, and so is a class with no relation to the subject.
    // Returns null after reporting the error.
    private fun inferTestArgs(tn: TypeNode, gtpl: ClassDecl, subject: SemType?): ArrayList<SemType>? {
        val name = gtpl.name
        val hint = "write them out, e.g. '$name<...>'"
        if (subject == null) {
            checker.error(tn.loc,
                "cannot infer the type arguments of '$name': there is no subject to take them from; $hint")
            return null
        }
        if (subject.isError()) return null
        val s = tc.nonNull(subject)
        if (s !is ClassType) {
            checker.error(tn.loc, "cannot infer the type arguments of '$name' from '${subject.name()}'; $hint")
            return null
        }
        val def = gtpl.sym!!
        val binds = HashMap<TypeParamSym, SemType>()
        if (!sharesSupertype(def, s.cls)) {
            checker.error(tn.loc, "'$name' is not related to '${subject.name()}', so its type arguments cannot be " +
                "inferred from it; $hint")
            return null
        }
        if (!bindFromSupertypes(def, s.cls, binds)) {
            checker.error(tn.loc, "the type arguments of '$name' do not fit '${subject.name()}'; $hint")
            return null
        }
        val out = ArrayList<SemType>()
        for (tp in def.typeParams) {
            val b = binds[tp]
            if (b == null) {
                checker.error(tn.loc,
                    "cannot infer type argument '${tp.name}' of '$name' from '${subject.name()}'; $hint")
                return null
            }
            out.add(b)
        }
        return out
    }

    // The name of an error parameter of the class of `target` whose argument
    // neither is `Error` nor follows from the type `subject` of the value tested:
    // error arguments are erased, so no test can tell it. Null if there is none.
    fun undeterminedErrorArg(subject: SemType, target: SemType): String? {
        val t = tc.nonNull(target)
        val c = if (t is ClassType) t.cls else if (t is StructType) t.cls else return null
        val def = c.genericDef ?: return null
        var any = false
        for (tp in def.typeParams) if (tp.isError) any = true
        if (!any) return null
        val binds = HashMap<TypeParamSym, SemType>()
        val s = tc.nonNull(subject)
        if (s is ClassType) bindFromSupertypes(def, s.cls, binds)
        else if (s is StructType) bindFromSupertypes(def, s.cls, binds)
        for (i in 0 until def.typeParams.size()) {
            val tp = def.typeParams[i]
            val a = c.typeArgs[i]
            if (tp.isError && a !== prog.errorClass!!.type && !(binds[tp] === a)) return tp.name
        }
        return null
    }

    // Whether the generic definition `a` and class `b` have a supertype in common
    // (other than Any).
    private fun sharesSupertype(a: ClassSym, b: ClassSym): Boolean {
        for (g in checker.superClasses(a)) {
            if (g === prog.anyClass) continue
            for (sc in checker.superClasses(b)) {
                if (templateOf(g) === templateOf(sc)) return true
            }
        }
        return false
    }

    // Matches the supertypes of `pat` (a generic definition, whose supertype
    // arguments are written in its own parameters) against those of class `act`,
    // binding the parameters in `binds`. False if a shared supertype does not fit.
    fun bindFromSupertypes(pat: ClassSym, act: ClassSym, binds: HashMap<TypeParamSym, SemType>): Boolean {
        var fits = true
        for (g in checker.superClasses(pat)) {
            if (g === prog.anyClass) continue
            for (sc in checker.superClasses(act)) {
                if (templateOf(g) !== templateOf(sc)) continue
                for (i in 0 until g.typeArgs.size()) {
                    if (!matchTypeArg(g.typeArgs[i], sc.typeArgs[i], binds)) fits = false
                }
            }
        }
        return fits
    }

    // Whether `act` (a type argument of the subject's class) is `pat` (written in
    // a generic definition's parameters) with each parameter bound in `binds` to
    // what `act` has in its place. A parameter bound twice must bind the same type.
    private fun matchTypeArg(pat: SemType, act: SemType, binds: HashMap<TypeParamSym, SemType>): Boolean {
        if (pat is ParamType) {
            if (pat.nullable && !act.nullable) return false
            val v = if (pat.nullable) tc.nonNull(act) else act
            val prev = binds[pat.tp]
            if (prev != null) return prev === v
            binds[pat.tp] = v
            return true
        }
        if (pat.nullable != act.nullable) return false
        if (pat is ClassType && act is ClassType) {
            // An error parameter alone takes whatever set stands in its place.
            if (isLoneErrorParam(pat)) {
                val p = pat.errorParams[0]
                val prev = binds[p]
                if (prev != null) return prev === act
                binds[p] = act
                return true
            }
            if (pat.errors != null || act.errors != null) return pat === act
            if (templateOf(pat.cls) !== templateOf(act.cls)) return false
            for (i in 0 until pat.cls.typeArgs.size()) {
                if (!matchTypeArg(pat.cls.typeArgs[i], act.cls.typeArgs[i], binds)) return false
            }
            return true
        }
        if (pat is ArrayType && act is ArrayType) {
            return pat.arrayKind == act.arrayKind && matchTypeArg(pat.elem, act.elem, binds)
        }
        if (pat is FuncType && act is FuncType) {
            if (pat.params.size() != act.params.size()) return false
            val pe = pat.errors
            val ae = act.errors
            if (pe == null || ae == null) {
                if (pe != null || ae != null) return false
            } else if (!matchTypeArg(pe, ae, binds)) {
                return false
            }
            for (i in 0 until pat.params.size()) {
                if (!matchTypeArg(pat.params[i], act.params[i], binds)) return false
            }
            return matchTypeArg(pat.ret, act.ret, binds)
        }
        return pat === act
    }

    // The type arguments `nodes` written for `tps`, filled up to all of them
    // with the empty error set; `nodes` are at least the required ones.
    fun resolveTypeArgs(tps: ArrayList<TypeParam>, nodes: ArrayList<TypeNode>, out: ArrayList<SemType>): Boolean {
        for (i in 0 until nodes.size()) {
            val a = nodes[i]
            val at = resolveType(a)
            if (!checker.checkTypeArgValid(at, a.loc)) return false
            if (!checker.instantiation.checkErrorArg(tps[i], at, a.loc)) return false
            out.add(checker.instantiation.typeArg(tps[i], at))
        }
        for (i in nodes.size() until tps.size()) out.add(checker.instantiation.emptyErrorArg())
        return true
    }

    // The type an alias stands for, resolved on first use and outside the
    // type parameters of that use.
    internal fun aliasType(a: AliasSym, useLoc: SourceLoc): SemType {
        val done = a.type
        if (done != null) return done
        if (a.state == CheckState.InProgress) {
            val kind = if (a.decl.target.isErrorSet) "error set" else "type alias"
            checker.diags.error(useLoc, "$kind '${a.decl.name}' refers to itself")
            a.type = tc.errorT
            return tc.errorT
        }
        a.state = CheckState.InProgress
        val isSet = a.decl.target.isErrorSet
        val savedEnv = checker.typeEnv
        val savedSuppress = checker.suppress
        checker.typeEnv = HashMap<String, SemType>()
        checker.suppress = 0
        val t = resolveType(a.decl.target)
        checker.typeEnv = savedEnv
        checker.suppress = savedSuppress
        a.state = CheckState.Done
        // A cycle found on the way has already set it.
        val cycle = a.type
        if (cycle != null) return cycle
        a.type = t
        if (isSet && t is ClassType && t.errors != null && t.setName.isEmpty()) t.setName = a.decl.name
        return t
    }

    private fun resolveBaseType(tn: TypeNode): SemType {
        if (tn.isErrorSet) return errorSet(tn)
        if (tn.isFunc) {
            val ps = ArrayList<SemType>()
            var bad = false
            for (pn in tn.args) {
                val pt = resolveType(pn)
                if (pt.isError()) {
                    bad = true
                } else if (pt.isUnit() || pt.isNothing()) {
                    checker.error(pn.loc, "function parameter type cannot be ${pt.name()}")
                    bad = true
                } else {
                    ps.add(pt)
                }
            }
            val rn = tn.retType!!
            val rt = resolveType(rn)
            var errors: SemType? = null
            val en = rn.errors
            if (rn.inferredErrors) {
                checker.error(tn.loc, "a function type needs a declared error set ('E!T', not '!T')")
                bad = true
            } else if (en != null) {
                val et = resolveErrorType(en)
                if (et.isError()) bad = true
                errors = et
            }
            if (rt.isError() || bad) return tc.errorT
            return tc.funcType(ps, rt, errors)
        }
        val n = tn.name
        val envT = checker.typeEnv[n]
        if (envT != null) {
            if (!tn.args.isEmpty()) {
                checker.error(tn.loc, "type parameter '$n' does not take type arguments")
                return tc.errorT
            }
            checker.analysis?.parameter(tn, envT)
            return envT
        }
        val arrayKind = arrayKindOf(n)
        if (arrayKind != null) {
            checker.analysis?.typeUse(tn, noSpan())
            if (tn.args.size() != 1) {
                checker.error(tn.loc, "'$n' needs one type argument")
                return tc.errorT
            }
            val a0 = tn.args[0]
            val elem = resolveType(a0)
            if (elem.isError()) return elem
            if (elem.isUnit() || elem.isNothing()) {
                checker.error(a0.loc, "arrays of ${elem.name()} are not supported")
                return tc.errorT
            }
            return tc.arrayOfKind(elem, arrayKind)
        }
        val nk = checker.topKey(n, tn.loc)
        val gtpl = checker.topLevel.genericClasses[nk]
        if (gtpl != null) {
            checker.analysis?.typeUse(tn, gtpl.loc)
            checker.checkTopAccess(gtpl.loc.fileId, gtpl.isPrivate, gtpl.name, tn.loc)
            val args = ArrayList<SemType>()
            if (tn.args.isEmpty() && testNode === tn) {
                args.addAll(inferTestArgs(tn, gtpl, testSubject) ?: return tc.errorT)
            } else {
                if (tn.args.size() > gtpl.typeParams.size() || tn.args.size() < requiredTypeArgs(gtpl.typeParams)) {
                    checker.error(tn.loc, typeArgCountError(if (gtpl.isTrait) "trait" else "class", gtpl.name,
                        gtpl.typeParams.size(), tn.args.size()))
                    return tc.errorT
                }
                if (!resolveTypeArgs(gtpl.typeParams, tn.args, args)) return tc.errorT
            }
            val inst = checker.instantiateClass(gtpl, args, tn.loc) ?: return tc.errorT
            return inst.type
        }
        val alias = checker.topLevel.aliases[nk]
        if (alias != null) {
            checker.analysis?.typeUse(tn, alias.decl.loc)
            checker.checkTopAccess(alias.decl.loc.fileId, alias.decl.isPrivate, alias.decl.name, tn.loc)
            if (!tn.args.isEmpty()) {
                checker.error(tn.loc, "type '$n' does not take type arguments")
                return tc.errorT
            }
            return aliasType(alias, tn.loc)
        }
        if (!tn.args.isEmpty()) {
            checker.error(tn.loc, "type '$n' does not take type arguments")
            return tc.errorT
        }
        checker.analysis?.classUse(tn, checker.topLevel.classes[nk] ?: prog.primitiveClasses[n])
        return when (n) {
            "Int" -> tc.intT
            "Long" -> tc.longT
            "Double" -> tc.doubleT
            "Boolean" -> tc.boolT
            "Byte" -> tc.byteT
            "Char" -> tc.charT
            "UByte" -> tc.ubyteT
            "Short" -> tc.shortT
            "UShort" -> tc.ushortT
            "UInt" -> tc.uintT
            "ULong" -> tc.ulongT
            "Unit" -> tc.unitT
            "Nothing" -> tc.nothingT
            "String" -> tc.stringT
            "Any" -> tc.anyT
            else -> {
                val c = checker.topLevel.classes[nk]
                if (c != null) {
                    checker.checkTopAccess(c.fileId, c.isPrivate, c.name, tn.loc)
                    c.type
                } else {
                    checker.error(tn.loc, "unresolved type '$n'")
                    tc.errorT
                }
            }
        }
    }
}

// The array type named `n`, or null.
fun arrayKindOf(n: String): ArrayKind? = when (n) {
    "Array" -> ArrayKind.Mutable
    "ImmutableArray" -> ArrayKind.Immutable
    "ReadOnlyArray" -> ArrayKind.ReadOnly
    else -> null
}

// The type arguments that cannot be left out: all up to the last parameter
// without a default.
internal fun requiredTypeArgs(tps: ArrayList<TypeParam>): Int {
    var n = tps.size()
    while (n > 0 && tps[n - 1].emptyDefault) n--
    return n
}

internal fun typeArgCountError(kind: String, name: String, want: Int, got: Int): String =
    "generic $kind '$name' expects $want type argument${if (want == 1) "" else "s"}, got $got"
