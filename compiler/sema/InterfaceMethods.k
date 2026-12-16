// Resolve interface implementations and inherited defaults for checked classes.

import kit.collection.*
import kit.core.*

fun findIfaceImpl(c: ClassSym, ivs: VSlotSym): FunSym? {
    val m = declaredSame(c, ivs.decl)
    if (m != null) return m
    val defaults = inheritedDefaults(c, ivs.decl)
    // Several only after an error, or for `equals`, where each interface keeps its own.
    if (ivs.impl in defaults) return ivs.impl
    return if (defaults.isEmpty()) null else defaults[0]
}

// The default methods `c` gets from its interfaces for `like`: a declaration is left out if a sub-interface of its
// interface redeclares it, with a body or without.
fun inheritedDefaults(c: ClassSym, like: FunSym): ArrayList<FunSym> {
    val declaring = ArrayList<ClassSym>()
    for (i in c.allInterfaces) if (declaredSame(i, like) != null) declaring.add(i)
    val out = ArrayList<FunSym>()
    for (i in declaring) {
        var redeclared = false
        for (sub in declaring) if (i in sub.allInterfaces) redeclared = true
        if (redeclared) continue
        val m = declaredSame(i, like)!!
        if (!m.isAbstract) out.add(m)
    }
    return out
}

// The method `c` itself declares with the name and parameter types of `like`.
fun declaredSame(c: ClassSym, like: FunSym): FunSym? {
    for (m in c.methods) if (m.name == like.name && sameParams(m, like)) return m
    for (m in c.virtualGenerics) if (m.name == like.name && sameParams(m, like)) return m
    return null
}
