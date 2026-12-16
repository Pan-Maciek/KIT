// --- Declaration metadata ---

import kit.collection.*
import kit.core.*

private fun visibilityOf(isPrivate: Boolean, isInternal: Boolean): Visibility =
    if (isPrivate) Visibility.Private else if (isInternal) Visibility.Internal else Visibility.Public

internal fun classVisibility(c: ClassSym): Visibility = visibilityOf(c.isPrivate, c.decl.isInternal)

// Constructors, init bodies and generated methods are as visible as their class.
internal fun funVisibility(fn: FunSym): Visibility {
    val decl = fn.decl
    if (decl == null || fn.synthetic || fn.isCtor) {
        val own = fn.owner
        return if (own != null) classVisibility(own) else Visibility.Public
    }
    return visibilityOf(fn.isPrivate, decl.isInternal)
}

internal fun propVisibility(p: PropSym): Visibility {
    var isInternal = false
    val decl = p.decl
    if (decl != null) isInternal = decl.isInternal
    else for (param in p.owner.decl.params) if (param.name == p.name) isInternal = param.isInternal
    return visibilityOf(p.isPrivate, isInternal)
}

// The file of a file-private top-level declaration.
private fun privateFile(program: Program, visibility: Visibility, fileId: Int): String =
    if (visibility == Visibility.Private && fileId in 0..<program.fileNames.size()) program.fileNames[fileId] else ""

internal fun classMeta(program: Program, c: ClassSym): IrMeta {
    val v = classVisibility(c)
    val kind = if (c.decl.tuple != null) GeneratedKind.Tuple else GeneratedKind.Source
    return IrMeta(v, kind, "", privateFile(program, v, c.fileId))
}

internal fun funMeta(program: Program, fn: FunSym): IrMeta {
    val v = funVisibility(fn)
    val own = fn.owner
    if (own != null && fn.accessorProp != null)
        return IrMeta(v, if (fn.params.isEmpty()) GeneratedKind.TraitGetter else GeneratedKind.TraitSetter, own.irBase(), "")
    if (own != null && fn.traitRole != 0) return IrMeta(v, GeneratedKind.TraitInit, own.irBase(), "")
    if (own != null) return IrMeta(v, if (own.decl.tuple != null) GeneratedKind.Tuple else GeneratedKind.Source, "", "")
    return IrMeta(v, GeneratedKind.Source, "", privateFile(program, v, fn.fileId))
}

internal fun globalMeta(program: Program, g: GlobalSym): IrMeta {
    val eo = g.enumOwner
    val errorClass = g.errorObject
    if (errorClass != null) {
        val ev = classVisibility(errorClass)
        return IrMeta(ev, GeneratedKind.Source, "", privateFile(program, ev, g.loc.fileId))
    }
    val decl = g.decl
    val v = if (eo != null) classVisibility(eo) else visibilityOf(g.isPrivate, decl != null && decl.isInternal)
    return IrMeta(v, GeneratedKind.Source, "", privateFile(program, v, g.loc.fileId))
}

// A `module` line for every module with declarations in the output.
internal fun addModuleLines(program: Program, mod: IrModule) {
    for (m in 0 until program.moduleNames.size()) {
        if (if (program.emitModule != null) m != program.emitModule else m == program.externalModule) continue
        val deps = ArrayList<String>()
        for (d in program.moduleDeps[m]) deps.add(d)
        // The implicit `app`: unprefixed, and it sees every module.
        val implicit = m != 0 && !program.moduleRestricted[m]
        mod.modules.add(IrModuleDecl(program.moduleNames[m], program.moduleVersions[m], deps, implicit))
    }
}
