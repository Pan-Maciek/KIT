// State of the body being checked: scopes, loops and smart-cast facts.

import kit.collection.*

import kit.core.*

fun collectAssigned(s: Stmt, out: HashSet<String>) {
    when (s) {
        is ExprStmt -> collectAssigned(s.expr, out)
        is VarDeclStmt -> collectAssigned(s.init, out)
        is DestructureStmt -> collectAssigned(s.init, out)
        is AssignStmt -> {
            val t = s.target
            // (A compound assignment cannot make a variable null.)
            if (t is NameExpr) { if (s.op == null) out.add(t.name) }
            else collectAssigned(t, out)
            collectAssigned(s.value, out)
        }
        is WhileStmt -> {
            collectAssigned(s.cond, out)
            collectAssigned(s.body, out)
        }
        is DoWhileStmt -> {
            collectAssigned(s.body, out)
            collectAssigned(s.cond, out)
        }
        is ForStmt -> {
            collectAssigned(s.iterable, out)
            collectAssigned(s.body, out)
        }
    }
}

fun collectAssigned(e: Expr?, out: HashSet<String>) {
    if (e == null) return
    when (e) {
        is UnaryExpr -> collectAssigned(e.operand, out)
        is ChainExpr -> for (x in e.operands) collectAssigned(x, out)
        is BinaryExpr -> {
            collectAssigned(e.lhs, out)
            collectAssigned(e.rhs, out)
        }
        is IncDecExpr -> {
            val t = e.target
            if (!(t is NameExpr)) collectAssigned(t, out)
        }
        is CallExpr -> for (a in e.args) collectAssigned(a, out)
        is MemberCallExpr -> {
            collectAssigned(e.receiver, out)
            for (a in e.args) collectAssigned(a, out)
        }
        is MemberExpr -> collectAssigned(e.receiver, out)
        is TupleExpr -> for (x in e.elems) collectAssigned(x, out)
        is ObjectLitExpr -> {
            for (f in e.fields) collectAssigned(f.value, out)
        }
        is IndexExpr -> {
            collectAssigned(e.target, out)
            for (x in e.args) collectAssigned(x, out)
        }
        is NotNullExpr -> collectAssigned(e.operand, out)
        is ElvisExpr -> {
            collectAssigned(e.lhs, out)
            collectAssigned(e.rhs, out)
        }
        is IsExpr -> collectAssigned(e.operand, out)
        is CastExpr -> collectAssigned(e.operand, out)
        is RangeExpr -> {
            collectAssigned(e.start, out)
            collectAssigned(e.end, out)
            collectAssigned(e.step, out)
        }
        is IfExpr -> {
            collectAssigned(e.cond, out)
            collectAssigned(e.thenBranch, out)
            collectAssigned(e.elseBranch, out)
        }
        is WhenExpr -> {
            collectAssigned(e.subject, out)
            val sv = e.subjectVar
            if (sv != null) collectAssigned(sv, out)
            for (br in e.branches) {
                for (c in br.conds) collectAssigned(c.expr, out)
                collectAssigned(br.body, out)
            }
        }
        is BlockExpr -> for (s in e.stmts) collectAssigned(s, out)
        is LambdaExpr -> collectAssigned(e.body, out)
        is InvokeExpr -> {
            collectAssigned(e.target, out)
            for (a in e.args) collectAssigned(a, out)
        }
        is ReturnExpr -> collectAssigned(e.value, out)
        is ThrowExpr -> collectAssigned(e.value, out)
        is TryBlockExpr -> {
            collectAssigned(e.body, out)
            for (clause in e.catches) collectAssigned(clause.body, out)
        }
        is TryExpr -> {
            collectAssigned(e.operand, out)
            collectAssigned(e.handler, out)
        }
        is TemplateExpr -> for (p in e.parts) collectAssigned(p, out)
        // Leaves: nothing inside to assign. (No catch-all: a new Expr kind must be listed.) The calls the
        // checker annotates (`opCall`, `getCall`, `ctorCall`, ...) only repeat operands walked above.
        is IntLitExpr, is DoubleLitExpr, is BoolLitExpr, is StringLitExpr, is CharLitExpr, is NullLitExpr -> {}
        is NameExpr, is ThisExpr, is TempExpr, is TypeRefExpr -> {}
        is BreakExpr, is ContinueExpr -> {}
    }
}

class LoopInfo {
    var hasBreak: Boolean = false
    var hasContinue: Boolean = false
}

private class FactEntry(val v: VarSym, val t: SemType)

class Facts {
    val entries: ArrayList<FactEntry> = ArrayList<FactEntry>()

    fun find(v: VarSym): SemType? {
        for (i in 0 until entries.size()) {
            if (entries[i].v === v) return entries[i].t
        }
        return null
    }

    operator fun set(v: VarSym, t: SemType) {
        for (i in 0 until entries.size()) {
            if (entries[i].v === v) {
                entries[i] = FactEntry(v, t)
                return
            }
        }
        entries.add(FactEntry(v, t))
    }

    fun erase(v: VarSym) {
        for (i in 0 until entries.size()) {
            if (entries[i].v === v) {
                entries.removeAt(i)
                return
            }
        }
    }

    // These facts but for the variables so named.
    fun without(names: HashSet<String>): Facts {
        val out = Facts()
        for (i in 0 until entries.size()) if (entries[i].v.name !in names) out.entries.add(entries[i])
        return out
    }

    fun copy(): Facts {
        val out = Facts()
        for (i in 0 until entries.size()) out.entries.add(entries[i])
        return out
    }
}

type Flow = (t: Facts, f: Facts)  // facts if true, if false

class FnState(val fn: FunSym?) {
    val scopes: ArrayList<HashMap<String, VarSym>> = ArrayList<HashMap<String, VarSym>>()
    val loops: ArrayList<LoopInfo> = ArrayList<LoopInfo>()
    var facts: Facts = Facts()
    var ctorInitialized: Int = 2147483647
    var globalInitialized: Int = 2147483647
    var parent: FnState? = null
    var lambda: LambdaExpr? = null
    var expectedRet: SemType? = null
    var inferredRet: SemType? = null
    var hadExplicitReturn: Boolean = false
    // Where errors leaving this body go; null if it is not fallible.
    var errs: FunErrors? = null
}
