import kit.collection.*
import kit.core.*

// The image linker already checks that aliases have identical signatures.
// Use local identifiers with assembler names so C keywords and dotted IR
// identifiers never become C tokens.
fun nativeBindingSource(image: ImgImage): CompileError!String {
    val seen = HashSet<String>()
    val src = StringBuilder()
    val rows = StringBuilder()
    src.appendLine("#include <stdint.h>")
    src.appendLine("#include \"bundled.h\"")
    src.appendLine("#ifdef __APPLE__")
    src.appendLine("#define KIT_PREFIX \"_\"")
    src.appendLine("#else")
    src.appendLine("#define KIT_PREFIX \"\"")
    src.appendLine("#endif")
    for (fn in image.functions) {
        if (fn.bindingKind != BindingKind.C || !seen.add(fn.bindingName)) continue
        val name = fn.bindingName
        val id = "kit_binding_${seen.size()}"
        val ret = cAbiType(fn.ret) ?: return CompileError("unsupported C result for '$name'", null)
        var sig = ret.code
        src.append("extern ${ret.spelling} $id(")
        if (fn.numParams == 0) src.append("void")
        for (i in 0 until fn.numParams) {
            val arg = cAbiType(fn.regs[i].type) ?: return CompileError("unsupported C argument for '$name'", null)
            if (i > 0) src.append(", ")
            src.append(arg.spelling)
            sig = sig + arg.code
        }
        src.appendLine(") __asm__(KIT_PREFIX \"$name\");")
        rows.appendLine("    {\"$name\", (void (*)(void))$id, \"$sig\"},")
    }
    src.appendLine("const KitNativeSymbol kit_project_symbols[] = {")
    src.append(rows.toString())
    src.appendLine("    {0, 0, 0}};")
    return src.toString()
}
