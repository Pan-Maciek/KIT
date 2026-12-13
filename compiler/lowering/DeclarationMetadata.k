// --- Declaration metadata ---

// The `meta` line of a declaration; "" for a public source declaration.
internal fun metaLine(visibility: String, kind: String, owner: String, file: String): String {
    if (visibility == "public" && kind.isEmpty() && owner.isEmpty() && file.isEmpty()) return ""
    val sb = StringBuilder()
    sb.append("meta ").append(visibility)
    if (!kind.isEmpty()) sb.append(" ").append(kind)
    if (!owner.isEmpty()) sb.append(" owner ").append(encodeIrString(owner))
    if (!file.isEmpty()) sb.append(" file ").append(encodeIrString(file))
    return sb.toString()
}

private fun visibilityName(isPrivate: Boolean, isInternal: Boolean): String =
    if (isPrivate) "private" else if (isInternal) "internal" else "public"

internal fun classVisibility(c: ClassSym): String = visibilityName(c.isPrivate, c.decl.isInternal)

// Constructors, init bodies and generated methods are as visible as their class.
internal fun funVisibility(fn: FunSym): String {
    val decl = fn.decl
    if (decl == null || fn.synthetic || fn.isCtor || fn.isInitBody) {
        val own = fn.owner
        return if (own != null) classVisibility(own) else "public"
    }
    return visibilityName(fn.isPrivate, decl.isInternal)
}

internal fun propVisibility(p: PropSym): String {
    var isInternal = false
    val decl = p.decl
    if (decl != null) isInternal = decl.isInternal
    else for (param in p.owner.decl.params) if (param.name == p.name) isInternal = param.isInternal
    return visibilityName(p.isPrivate, isInternal)
}

// The file of a file-private top-level declaration.
private fun privateFile(program: Program, visibility: String, fileId: Int): String =
    if (visibility == "private" && fileId >= 0 && fileId < program.fileNames.size()) program.fileNames[fileId] else ""

internal fun classMeta(program: Program, c: ClassSym): String {
    val v = classVisibility(c)
    val kind = if (c.decl.tuple != null) "tuple" else ""
    return metaLine(v, kind, "", privateFile(program, v, c.fileId))
}

internal fun funMeta(program: Program, fn: FunSym): String {
    val v = funVisibility(fn)
    val own = fn.owner
    if (own != null) return metaLine(v, if (own.decl.tuple != null) "tuple" else "", "", "")
    return metaLine(v, "", "", privateFile(program, v, fn.fileId))
}

internal fun globalMeta(program: Program, g: GlobalSym): String {
    val eo = g.enumOwner
    val decl = g.decl
    val v = if (eo != null) classVisibility(eo) else visibilityName(g.isPrivate, decl != null && decl.isInternal)
    return metaLine(v, "", "", privateFile(program, v, g.loc.file))
}

// A `module` line for every module with declarations in the output.
internal fun addModuleLines(program: Program, mod: IrModule) {
    for (m in 0 until program.moduleNames.size()) {
        if (if (program.emitModule >= 0) m != program.emitModule else m == program.externalModule) continue
        val sb = StringBuilder()
        sb.append("module ").append(encodeIrString(program.moduleNames[m]))
        sb.append(" ").append(encodeIrString(program.moduleVersions[m]))
        val deps = program.moduleDeps[m]
        for (i in 0 until deps.size()) {
            sb.append(if (i == 0) " deps " else ", ").append(encodeIrString(deps[i]))
        }
        // The implicit `app`: unprefixed, and it sees every module.
        if (m != 0 && !program.moduleRestricted[m]) sb.append(" implicit")
        mod.modules.add(sb.toString())
    }
}
