import kit.collection.*
import kit.core.*

// Keep the prototype and the runtime signature (native/bindings.h) together.
private class CScalar(val spelling: String, val code: String)

private fun cScalar(t: IrType): CScalar? = when (t.render()) {
    "i32" -> CScalar("int32_t", "i")
    "u32" -> CScalar("uint32_t", "I")
    "i64" -> CScalar("int64_t", "l")
    "u64" -> CScalar("uint64_t", "L")
    "f64" -> CScalar("double", "d")
    "void" -> CScalar("void", "v")
    // A borrowed NativeBuffer parameter: the payload pointer (ABI code 'b').
    "ref<[std]NativeBuffer>" -> CScalar("uint8_t*", "b")
    // A nullable NativeBuffer parameter: the payload pointer, or NULL when null (ABI code 'B').
    "ref<[std]NativeBuffer?>" -> CScalar("uint8_t*", "B")
    else -> null
}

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
        val ret = cScalar(fn.ret) ?: return CompileError("unsupported C result for '$name'", null)
        var sig = ret.code
        src.append("extern ${ret.spelling} $id(")
        if (fn.numParams == 0) src.append("void")
        for (i in 0 until fn.numParams) {
            val arg = cScalar(fn.regs[i].type) ?: return CompileError("unsupported C argument for '$name'", null)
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
