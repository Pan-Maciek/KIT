// A candidate of an overloaded name: `fn` is the method, function or generic
// definition; `params` its parameter types as seen on `owner` (null: top level).

import kit.collection.*
import kit.core.*

class Overload(val fn: FunSym, val params: ArrayList<SemType>, val owner: ClassSym?)

// Member lookup over a class and its supertypes, overload sets, and the
// signature keys that decide whether two parameter lists are the same.
// (docs/language/overloading.md)

class MemberLookup(val checker: Checker) {
    private val prog: Program = checker.prog

    // The methods `c` declares that override checks and slots cover.
    internal fun declaredMethods(c: ClassSym): ArrayList<FunSym> {
        val out = ArrayList<FunSym>()
        out.addAll(c.declaredFuns)
        out.addAll(if (c.isInstance()) c.virtualGenerics else c.genericDefs)
        return out
    }

    // `c.methods` and its virtual generic methods.
    internal fun slotMethods(c: ClassSym): ArrayList<FunSym> {
        val out = ArrayList<FunSym>()
        out.addAll(c.methods)
        out.addAll(c.virtualGenerics)
        return out
    }

    fun findProp(c: ClassSym, name: String): PropSym? {
        val p = c.propsByName[name]
        if (p != null) return p
        // A trait's properties (most derived first): its abstract and computed ones, and the fields its
        // implementors store, which are read through accessors.
        for (iface in c.allInterfaces) {
            val q = iface.propsByName[name]
            if (q != null) return q
        }
        return null
    }

    fun findMethod(c: ClassSym, name: String): FunSym? {
        val m = c.methodsByName[name]
        if (m != null) return m
        for (iface in c.allInterfaces) {
            val q = iface.methodsByName[name]
            if (q != null) return q
        }
        val top = prog.anyClass
        return if (c.isInterface && top != null) top.methodsByName[name] else null
    }

    fun findGenericMethodOwner(c: ClassSym, name: String): ClassSym? {
        if (name in c.genericMethods) return c
        for (iface in c.allInterfaces) if (name in iface.genericMethods) return iface
        return null
    }

    // The class holding method `name` of the primitive `t`, if std declares it.
    fun primitiveClassWith(t: SemType, name: String): ClassSym? {
        if (!t.isPrimitiveKind()) return null
        val c = prog.primitiveClasses[t.baseName()]
        return if (c != null && name in c.methodsByName) c else null
    }

    fun paramTypes(fn: FunSym): ArrayList<SemType> {
        val out = ArrayList<SemType>()
        for (p in fn.params) out.add(p.type)
        return out
    }

    // A parameter list as it appears in symbol names; equal keys conflict.
    // `own`: the function's type parameters (others are its class's).
    internal fun sigKey(types: ArrayList<SemType>, own: ArrayList<TypeParamSym>): String {
        val sb = StringBuilder()
        for (i in 0 until types.size()) {
            if (i > 0) sb.append("\$")
            appendSig(sb, types[i], own)
        }
        return sb.toString()
    }

    private fun appendSig(sb: StringBuilder, t: SemType, own: ArrayList<TypeParamSym>) {
        if (t is ParamType) {
            var mine = false
            for (tp in own) if (tp === t.tp) mine = true
            sb.append("${if (mine) "T" else "C"}${t.tp.index}")
        } else if (t is ClassType) {
            appendClassSig(sb, t.cls)
            val args = t.cls.runtimeTypeArgs()
            if (!args.isEmpty()) appendSigArgs(sb, args, own)
        } else if (t is StructType) {
            appendClassSig(sb, t.cls)
        } else if (t is ArrayType) {
            sb.append("${t.arrayKind.typeName}\$of\$")
            appendSig(sb, t.elem, own)
            sb.append("\$end")
        } else if (t is FuncType) {
            sb.append(if (t.errors != null) "TryFn" else "Fn")
            val parts = ArrayList<SemType>()
            parts.addAll(t.params)
            parts.add(t.ret)
            appendSigArgs(sb, parts, own)
        } else {
            sb.append(t.baseName())
        }
        if (t.nullable) sb.append("\$n")
    }

    private fun appendSigArgs(sb: StringBuilder, args: ArrayList<SemType>, own: ArrayList<TypeParamSym>) {
        sb.append("\$of")
        for (a in args) {
            sb.append("\$")
            appendSig(sb, a, own)
        }
        sb.append("\$end")
    }

    // Encodes a class's module (for named modules or packaged std classes) and
    // package-qualified name using only IR identifier characters [A-Za-z0-9_.].
    private fun appendClassSig(sb: StringBuilder, c: ClassSym) {
        if (c.decl.tuple == null) {
            val m = prog.moduleOf(c.fileId)
            val pkg = if (c.fileId in 0..<prog.files.size()) prog.files[c.fileId].pkg else ""
            if (!c.irPrefix.isEmpty() && (m != 0 || !pkg.isEmpty()) && m in 0..<prog.moduleNames.size()) {
                val modName = prog.moduleNames[m]
                for (i in 0 until modName.length) {
                    val ch = modName.byteAt(i).toInt()
                    if (ch == '_'.code) sb.append("__")
                    else if (ch == '-'.code) sb.append("_d")
                    else if (ch == '.'.code) sb.append("_p")
                    else sb.appendByte(ch.toUByte())
                }
                sb.append("..")
            }
        }
        sb.append(c.decl.name)  // an instance's `name` includes its arguments
    }

    internal fun declaredByArity(c: ClassSym, name: String, arity: Int): FunSym? {
        for (m in c.methods) if (m.name == name && m.params.size() == arity) return m
        return c.methodsByName[name]
    }

    // For conventions (`get`, `toString`, ...): the first method `name` with
    // `arity` parameters, else any method `name` (to report its signature).
    fun findByArity(c: ClassSym, name: String, arity: Int): FunSym? {
        for (o in methodsNamed(c, name)) if (o.fn.ownTypeParams.isEmpty() && o.params.size() == arity) return o.fn
        return findMethod(c, name)
    }

    // The overloads of method `name` visible on `c`, overridden ones left out.
    fun methodsNamed(c: ClassSym, name: String): ArrayList<Overload> {
        val out = ArrayList<Overload>()
        val seen = HashSet<String>()
        addMethods(c, name, out, seen)
        for (iface in c.allInterfaces) addMethods(iface, name, out, seen)
        val top = prog.anyClass
        if (c.isInterface && top != null) addMethods(top, name, out, seen)
        return out
    }

    // Whether `methodsNamed(c, name)` is not empty, without building the overloads: the first
    // class that declares `name` always contributes, so any declaration suffices.
    fun hasMethodNamed(c: ClassSym, name: String): Boolean {
        if (declaresMethod(c, name)) return true
        for (iface in c.allInterfaces) if (declaresMethod(iface, name)) return true
        val top = prog.anyClass
        return c.isInterface && top != null && declaresMethod(top, name)
    }

    private fun declaresMethod(c: ClassSym, name: String): Boolean {
        for (m in c.methods) if (m.name == name) return true
        val def = c.genericDef
        for (g in if (def != null) def.genericDefs else c.genericDefs) if (g.name == name) return true
        return false
    }

    // Adds `c`'s own methods that no class in `seen` hides. Two of its own made
    // equal by type arguments are both kept, so a call is ambiguous.
    private fun addMethods(c: ClassSym, name: String, out: ArrayList<Overload>, seen: HashSet<String>) {
        val keys = ArrayList<String>()
        for (m in c.methods) {
            if (m.name != name) continue
            val types = paramTypes(m)
            val key = sigKey(types, m.ownTypeParams)
            if (key !in seen) out.add(Overload(m, types, c))
            keys.add(key)
        }
        val def = c.genericDef
        val generics = if (def != null) def.genericDefs else c.genericDefs
        for (g in generics) {
            if (g.name != name) continue
            val types = ArrayList<SemType>()
            for (p in g.params) types.add(if (def != null && c !== def) checker.substFor(c, p.type, p.loc) else p.type)
            val key = sigKey(types, g.ownTypeParams)
            if (key !in seen) out.add(Overload(g, types, c))
            keys.add(key)
        }
        for (key in keys) seen.add(key)
    }

    // `c` and the traits it implements.
    fun superClasses(c: ClassSym): ArrayList<ClassSym> {
        val out = ArrayList<ClassSym>()
        out.add(c)
        out.addAll(c.allInterfaces)
        return out
    }
}
