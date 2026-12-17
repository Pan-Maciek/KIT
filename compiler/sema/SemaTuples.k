// Tuple literals and destructuring.

// The hidden class of `t` if it is a tuple type (nullable or not).

import kit.collection.*

import kit.core.*

internal fun tupleClass(t: SemType?): ClassSym? =
    if (t is ClassType && t.cls.decl.tuple != null) t.cls else null

class TupleChecker(val body: BodyChecker) {
    private val checker: Checker = body.checker
    private val tc: TypeContext = body.checker.prog.types
    private val scopes: BodyScopes = body.scopes

    // Gives an unnamed tuple literal that was checked without an expected type
    // (as a generic argument) the named type `want`, if its elements fit.
    internal fun retarget(e: Expr, want: SemType): Boolean {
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
        call.target = CallDirect(c.ctor!!, false)
        call.type = c.type
        call.mutates = e.mutates
        e.ctorCall = call
        e.type = c.type
    }

    // A tuple takes its type from `expected` if that is a tuple of its size
    // (and names, if it has any), else from its elements.
    internal fun checkTuple(e: TupleExpr, expected: SemType?): SemType {
        var want = tupleClass(expected)
        if (want != null) {
            val shape = want.decl.tuple!!
            if (shape.fields.size() != e.elems.size() ||
                (!e.names.isEmpty() && (!shape.named || shape.fields != e.names))) want = null
        }
        val types = ArrayList<SemType>()
        for (i in 0 until e.elems.size()) {
            val x = e.elems[i]
            types.add(body.checkExpr(x, if (want != null) want.typeArgs[i] else null))
            if (x.mutates) e.mutates = true
        }
        for (t in types) if (t.isError()) return tc.errorT
        for (t in types) if (t.isNothing()) return tc.nothingT
        if (want != null && buildTupleIfFits(e, want)) return want.type
        for (i in 0 until types.size()) {
            if (types[i].isKind(SemTypeKind.Null)) {
                checker.error(startOf(e.elems[i]), "cannot infer the type of 'null' here; declare the tuple's type")
                return tc.errorT
            }
            if (!types[i].hasValue()) {
                checker.error(startOf(e.elems[i]), "a tuple cannot hold a value of type ${types[i].name()}")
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

    internal fun checkDestructure(s: DestructureStmt) {
        val t = body.checkExpr(s.init)
        var c = tupleClass(t)
        if (c != null && t.nullable) {
            checker.error(startOf(s.init), "cannot destructure a value of the nullable type ${t.name()}")
            c = null
        } else if (c == null && !t.isError() && !t.isNothing()) {
            checker.error(startOf(s.init), "only tuples can be destructured, found ${t.name()}")
        }
        if (c != null && c.typeArgs.size() != s.names.size()) {
            checker.error(s.loc,
                "${t.name()} has ${c.typeArgs.size()} fields, but ${s.names.size()} names are declared")
            c = null
        }
        for (i in 0 until s.names.size()) {
            val n = s.names[i]
            if (n.name == "_") continue
            var type = tc.errorT
            if (c != null) {
                val prop = checker.findProp(c, c.decl.tuple!!.fields[i])!!
                n.prop = prop
                type = body.ensureType(prop, n.loc)
            }
            val sym = checker.newVar(n.name, type, s.isVal, n.loc)
            n.sym = sym
            scopes.declareLocal(sym)
        }
    }
}
