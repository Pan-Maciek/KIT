// Immortal classes (docs/design/objects.md): the initializers of objects, error objects and enum classes.

import kit.collection.*

import kit.core.*

import kit.text.*

// The initializer of an immortal class, how `class ... init` names it, and whether the object it initializes is
// seen (passed on, or a field read) before the last `readonly` field is stored.
internal class ImmortalInit(val fn: IrFunction, val target: IrDeclTarget, val earlyEscape: Boolean)

// Whether `c` has anything to run: without it the instance is ready, all zero, when the module loads.
internal fun needsImmortalInit(c: ClassSym): Boolean {
    if (!c.isImmortal()) return false
    if (c.isEnum) return true
    for (m in c.decl.members) {
        if (m.kind == ClassMemberKind.Init) return true
        val pd = m.prop
        if (pd != null && pd.init != null) return true
    }
    for (t in c.allInterfaces) if (!c.isDelegated(t) && (t.traitFields != null || t.traitInit != null)) return true
    return false
}

internal fun lowerImmortalInit(program: Program, c: ClassSym, extraFns: ArrayList<IrFunction>): ImmortalInit {
    val name = "${c.irBase()}::__init"
    val fn = FnLowerer(program, c.ctor!!, name, "void", name, SuffixCounter(0), extraFns, ArrayList<TypeParamSym>())
        .runImmortalInit()
    fn.meta = IrMeta(Visibility.Internal, GeneratedKind.GlobalInit, "", "")
    val parts = ArrayList<IrType>()
    val param = if (c.immortalCount() == 1) c.type else program.types.arrayOfKind(c.type, ArrayKind.Immutable)
    parts.add(irTypeValueOf(param))
    val target = IrDeclTarget(IrQualName(name, ArrayList<IrType>()), IrSignature(parts))
    return ImmortalInit(fn, target, c.immortalCount() == 1 && escapesEarly(c, fn))
}

// The verifier proves a singleton's `readonly` fields only if each is stored before `%this` is first used in any
// other way (a call, a read, a closure). An initializer that does more keeps its fields writable, like a primary
// constructor. Blocks are in emission order, and the fields' initializers are not nested in branches.
private fun escapesEarly(c: ClassSym, fn: IrFunction): Boolean {
    var escaped = false
    for (b in fn.blocks) {
        for (ins in b.instrs) {
            if (ins is IrFieldStore && ins.a == "this" && ins.c != "this") {
                val p = c.propsByName[ins.field.member]
                if (escaped && p != null && p.isVal && p.fromTrait == null) return true
            } else if (mentionsThis(ins.render())) {
                escaped = true
            }
        }
    }
    return false
}

private fun mentionsThis(text: String): Boolean {
    var from = text.indexOf("%this", 0)
    while (from >= 0) {
        val end = from + 5
        if (end == text.length) return true
        val next = text.byteAt(end).toInt()
        if (!(next == '.'.code || next == '_'.code || next == '$'.code || isAsciiLetterOrDigit(next))) return true
        from = text.indexOf("%this", end)
    }
    return false
}
