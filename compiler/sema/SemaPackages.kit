// Packages, imports and visibility: which declaration a top-level name refers
// to, and whether the code at a location may use it.

import kit.collection.*

import kit.core.*

class PackageResolver(val checker: Checker) {
    private val prog: Program = checker.prog

    fun checkTopAccess(declFile: Int, isPrivate: Boolean, name: String, loc: SourceLoc) {
        if (isPrivate && declFile != loc.fileId) {
            checker.error(loc, "cannot access '$name': it is private in another file")
            return
        }
        val dm = prog.moduleOf(declFile)
        val um = prog.moduleOf(loc.fileId)
        if (dm == um) return
        if (!canSee(um, dm)) {
            checker.error(loc, "cannot access '$name': module '${prog.moduleNames[um]}' does not depend on module " +
                "'${prog.moduleNames[dm]}'")
        } else if (name in checker.packageScope.internalNames) {
            checker.error(loc, "cannot access '$name': it is internal in module '${prog.moduleNames[dm]}'")
        }
    }

    private fun noteDecl(name: String, loc: SourceLoc, isInternal: Boolean) {
        checker.analysis?.topLevel(name, loc)
        checker.packageScope.declaredNames.add(name)
        if (isInternal) checker.packageScope.internalNames.add(name)
        val m = prog.moduleOf(loc.fileId)
        val prev = checker.packageScope.declModule[name]
        if (prev == null) {
            checker.packageScope.declModule[name] = ModRef(m)
        } else if (prev.m != m) {
            checker.error(loc, "'$name' is declared in both module '${prog.moduleNames[prev.m]}' and module " +
                "'${prog.moduleNames[m]}' (equal names in different modules are not supported yet)")
        }
    }

    internal fun collectNames() {
        val shapes = HashSet<String>()
        for (shape in prog.file.tuples) {
            if (shapes.add(shape.className())) prog.file.classes.add(tupleClassDecl(shape))
        }
        for (a in prog.file.aliases) noteDecl(a.name, a.loc, a.isInternal)
        for (c in prog.file.classes) {
            noteDecl(c.name, c.loc, c.isInternal)
            for (p in c.params) if (p.isInternal) checker.packageScope.internalMembers.add((c.name, p.name))
            for (mb in c.members) {
                val pd = mb.prop
                if (pd != null && pd.isInternal) checker.packageScope.internalMembers.add((c.name, pd.name))
                val md = mb.method
                if (md != null && md.isInternal) checker.packageScope.internalMembers.add((c.name, md.name))
            }
        }
        for (f in prog.file.funs) noteDecl(f.name, f.loc, f.isInternal)
        for (g in prog.file.globals) noteDecl(g.name, g.loc, g.isInternal)
        for (f in prog.files) {
            var p = f.pkg
            while (!p.isEmpty()) {
                checker.packageScope.packageNames.add(p)
                val dot = lastDot(p)
                p = if (dot < 0) "" else p.substring(0, dot)
            }
        }
        for (f in prog.files) {
            val aliases = HashMap<String, String>()
            checker.packageScope.importAliases.add(aliases)
            for (imp in f.imports) {
                if (imp.incomplete) continue
                if (imp.star) {
                    if (imp.path !in checker.packageScope.packageNames) checker.error(imp.loc,
                        "unresolved import: package " +
                        "'${imp.path}' does not exist")
                    else checker.analysis?.imported(imp)
                    continue
                }
                if (imp.path !in checker.packageScope.declaredNames) {
                    checker.error(imp.loc, "unresolved import '${imp.path}'")
                    continue
                }
                val simple = if (imp.alias.isEmpty()) imp.path.substring(lastDot(imp.path) + 1) else imp.alias
                val prev = aliases[simple]
                if (prev != null && prev != imp.path) {
                    checker.error(imp.loc, "conflicting imports: '$simple' is already imported as '$prev'")
                    continue
                }
                aliases[simple] = imp.path
                checker.analysis?.imported(imp)
            }
        }
    }

    // Whether code in module `from` may use declarations of module `to`: its
    // own module, std, its dependencies (an unrestricted module sees all).
    private fun canSee(from: Int, to: Int): Boolean {
        if (from == to || to == 0 || !prog.moduleRestricted[from]) return true
        val toName = prog.moduleNames[to]
        for (d in prog.moduleDeps[from]) if (d == toName) return true
        return false
    }

    private fun visibleName(k: String, loc: SourceLoc): Boolean {
        if (k !in checker.packageScope.declaredNames) return false
        val dm = checker.packageScope.declModule[k] ?: return true
        return canSee(prog.moduleOf(loc.fileId), dm.m)
    }

    // The qualified name a simple top-level name refers to in the file of
    // `loc`: an explicit import, then the file's own package, then star
    // imports (more than one match is ambiguous), then the root package.
    fun topKey(name: String, loc: SourceLoc): String {
        if (name in checker.packageScope.declaredNames && lastDot(name) >= 0) return name  // already qualified
        val fi = loc.fileId
        if (fi !in 0..<prog.files.size()) return name
        val al = checker.packageScope.importAliases[fi][name]
        if (al != null) return al
        val file = prog.files[fi]
        if (!file.pkg.isEmpty()) {
            val own = "${file.pkg}.$name"
            if (visibleName(own, loc)) return own
        }
        var found = ""
        for (imp in file.imports) {
            if (imp.incomplete || !imp.star) continue
            val k = "${imp.path}.$name"
            if (!visibleName(k, loc)) continue
            if (found.isEmpty()) {
                found = k
            } else if (found != k) {
                checker.error(loc, "'$name' is ambiguous: both '$found' and '$k' are imported")
                return found
            }
        }
        return if (found.isEmpty()) name else found
    }
}

// Index of the last '.' in `s`, or -1.
internal fun lastDot(s: String): Int {
    var i = s.length - 1
    while (i >= 0) {
        if (s.byteAt(i).toInt() == '.'.code) return i
        i--
    }
    return -1
}
