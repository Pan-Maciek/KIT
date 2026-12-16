// The owner of the current FnState: entering and leaving bodies, local scopes,
// name lookup, and what lambdas capture from the enclosing states.

import kit.collection.*

import kit.core.*

class BodyScopes(val checker: Checker) {
    private var cur: FnState? = null  // null outside function bodies and initializers

    // Makes `st` the state being checked; returns the one to `leave` to.
    fun enter(st: FnState): FnState? {
        val saved = cur
        cur = st
        return saved
    }

    fun leave(saved: FnState?) {
        cur = saved
    }

    // The function being checked; only for code that runs inside one.
    internal fun fnState(): FnState = cur!!

    internal fun curClass(): ClassSym? {
        val st = cur ?: return null
        val fn = st.fn ?: return null
        return fn.owner
    }

    internal fun pushScope() {
        fnState().scopes.add(HashMap<String, VarSym>())
    }

    internal fun popScope() {
        fnState().scopes.pop()
    }

    internal fun declareLocal(v: VarSym) {
        if (v.name.isEmpty()) return  // no binding for a missing identifier
        val sc = fnState().scopes[fnState().scopes.size() - 1]
        if (v.name in sc) checker.error(v.loc,
            "conflicting declarations: '${v.name}' is already declared in " +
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
                    if (v.type.isStruct() && (v.isRef || v.name == "this")) checker.error(v.loc,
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

    // While an `inline` property's initializer is checked, any use of `this` is recorded and reported.
    private var thisBanned: Boolean = false
    private var thisBannedUsed: Boolean = false

    // Starts (true) or ends (false) the ban; ending returns whether `this` was used.
    internal fun banThis(on: Boolean): Boolean {
        thisBanned = on
        if (on) {
            thisBannedUsed = false
            return false
        }
        return thisBannedUsed
    }

    internal fun captureThis() {
        if (thisBanned) thisBannedUsed = true
        var st = cur
        if (st == null || st.lambda == null) return
        val fn = st.fn ?: return
        val tv = fn.thisVar ?: return
        while (st != null && st.lambda != null) st = st.parent
        if (st != null) recordCapture(tv, st)
    }

    internal fun enclosesLoop(): Boolean {
        var s = fnState().parent
        while (s != null) {
            if (!s.loops.isEmpty()) return true
            s = s.parent
        }
        return false
    }

    internal fun peekLocal(name: String): VarSym? {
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

    internal fun lookupLocal(name: String): VarSym? {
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
}
