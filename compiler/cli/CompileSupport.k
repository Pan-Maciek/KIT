// In-memory compilation, linking, and verification helpers for the unified `kit` CLI.

import driver.*

// Why a program could not be compiled, linked or loaded: the complete message for the
// user. The lower layers (`DriverError`, `ImageError`, `LinkError`, `ExeError`) are caught
// where their message gets its context, such as the path of the file that was read.
error class CompileError(val message: String)

// A linked and verified program, as a model and as the bytes of its image.
class CompiledImage(val image: ImgImage, val bytes: ReadOnlyArray<UByte>)

// A project, built and linked with std.
class ProjectImage(
    val image: ImgImage,
    val bytes: ReadOnlyArray<UByte>,
    val kind: ModuleKind,
    val rootPartBytes: ImmutableArray<UByte>?,
    val project: Project
)

// Prints `message` to stderr and ends the process with status 1.
fun exitWithError(message: String): Nothing {
    eprintln(message)
    exitProcess(1)
}

fun isProjectPath(path: String): Boolean {
    if (fileName(path) == "kit.toml") return isFile(path)
    return isDirectory(path) && isFile(joinPath(path, "kit.toml"))
}

fun imageEntryName(img: ImgImage): String =
    if (img.entry.isEmpty()) "main" else img.entry

private fun findImageFunction(img: ImgImage, ref: String): Int? {
    var start = 0
    if (ref.startsWith("[")) {
        val close = ref.indexOf(']')
        if (close >= 0) start = close + 1
    }
    val b = ref.indexOf("[", start)
    val name = if (b < 0) ref else ref.substring(0, b)
    val sig = if (b < 0) "" else ref.substring(b)
    var found: Int? = null
    for (i in 0 until img.functions.size()) {
        val f = img.functions[i]
        if (f.name != name) continue
        if (!sig.isEmpty()) {
            if (verifyFnSig(f) == sig) return i
            continue
        }
        if (found != null) return null
        found = i
    }
    return found
}

fun resolveImageEntry(img: ImgImage, name: String): String {
    if (findImageFunction(img, name) != null) return name
    var found = ""
    for (f in img.functions) {
        if (!f.name.startsWith("[")) continue
        val close = f.name.indexOf(']')
        if (close < 0) continue
        if (f.name.substring(close + 1) != name) continue
        if (!found.isEmpty()) return ""
        found = f.name
    }
    return found
}

private fun formatVerifyErrors(prefix: String, errs: ArrayList<String>): String {
    val sb = StringBuilder()
    for (i in 0 until errs.size()) {
        if (i > 0) sb.append('\n')
        if (!prefix.isEmpty()) sb.append(prefix)
        sb.append(errs[i])
    }
    return sb.toString()
}

private fun linkAndVerifyParts(
    parts: ArrayList<ImgImage>,
    errPrefix: String
): CompileError!CompiledImage {
    val img = try linkImages(parts) catch { else -> return CompileError("$errPrefix${ex.message}") }
    val errs = verifyImage(img)
    if (!errs.isEmpty()) return CompileError(formatVerifyErrors("${errPrefix}invalid program: ", errs))
    return CompiledImage(img, encodeImage(img))
}

fun loadSingleKimg(path: String): CompileError!CompiledImage {
    val bytes = try readFileBytes(path) catch { else -> return CompileError("kit: cannot read '$path'") }
    val img = try readImage(bytes) catch { else -> return CompileError("$path: ${ex.message}") }
    val errs = verifyImage(img)
    if (!errs.isEmpty()) return CompileError(formatVerifyErrors("", errs))
    return CompiledImage(img, copyOfRange(bytes, 0, bytes.size))
}

fun linkKimgFiles(paths: ArrayList<String>): CompileError!CompiledImage {
    val parts = ArrayList<ImgImage>()
    for (p in paths) {
        if (!p.endsWith(".kimg")) return CompileError("kit: expected .kimg module part, got '$p'")
        val bytes = try readFileBytes(p) catch { else -> return CompileError("kit: cannot read '$p'") }
        parts.add(try readImage(bytes) catch { else -> return CompileError("$p: ${ex.message}") })
    }
    return try linkAndVerifyParts(parts, "kit: link: ")
}

fun compileKFiles(
    paths: ArrayList<String>,
    withTests: Boolean,
    testsOut: ArrayList<String>?
): CompileError!CompiledImage {
    val stdFiles = bundledStdFiles()
    val stdImg = bundledStdImage() ?: return CompileError("kit: bundled std.kimg resource is missing")

    val program = Program()
    program.addModule("std", false)
    val appModule = program.addModule("app", false)
    if (withTests) {
        program.addModule(testModule, true)
    }
    program.externalModule = 0

    val diags = Diagnostics()
    for (sf in stdFiles) addSource(sf.source, sf.filename, 0, diags, program)
    program.numStdlibFiles = stdFiles.size()

    if (withTests) {
        val testModIdx = program.moduleIndex(testModule)!!
        for (tf in bundledStdTestFiles()) {
            addSource(tf.source, tf.filename, testModIdx, diags, program)
        }
    }

    for (p in paths) {
        val bytes = try readFileBytes(p) catch { else -> return CompileError("kit: cannot read '$p'") }
        addSource(bytes, p, appModule, diags, program)
    }

    if (diags.hasErrors() || !checkProgram(program, diags)) return CompileError(diags.formatAll())
    if (testsOut != null) testsOut.addAll(testNames(program))

    val mod = lowerProgram(program)
    val partBytes = encodeImagePart(mod)
    val partImg = try readImage(partBytes) catch { else -> return CompileError("internal compiler error: ${ex.message}") }

    val parts = ArrayList<ImgImage>()
    parts.add(stdImg)
    parts.add(partImg)
    return try linkAndVerifyParts(parts, "internal compiler error: error: link: ")
}

fun loadProjectImage(
    path: String,
    withTests: Boolean,
    testsOut: ArrayList<String>?
): CompileError!ProjectImage {
    val stdFiles = bundledStdFiles()
    val stdImg = bundledStdImage() ?: return CompileError("kit: bundled std.kimg resource is missing")
    val testLib = if (withTests) bundledStdTestFiles() else null
    val build = try compileProjectInMemory(path, stdFiles, testLib)
    if (testsOut != null) testsOut.addAll(build.tests)

    val allParts = ArrayList<ImgImage>()
    allParts.add(stdImg)
    for (p in build.parts) allParts.add(p)

    val linked = try linkAndVerifyParts(allParts, "error: link: ")
    return ProjectImage(linked.image, linked.bytes, build.kind, build.rootPartBytes, build.project)
}

fun loadCliInputs(paths: ArrayList<String>, withTests: Boolean): CompileError!CompiledImage {
    if (paths.size() == 1 && isProjectPath(paths[0])) {
        val proj = try loadProjectImage(paths[0], withTests, null)
        return CompiledImage(proj.image, proj.bytes)
    }
    if (paths.size() == 1) {
        val p = paths[0]
        if (p.endsWith(".k")) return try compileKFiles(paths, withTests, null)
        if (p.endsWith(".kimg")) return try loadSingleKimg(p)
        return CompileError("kit: expected .k or .kimg file, got '$p'")
    }
    var kCount = 0
    for (p in paths) {
        if (p.endsWith(".k")) kCount++
    }
    if (kCount == 0) return try linkKimgFiles(paths)
    if (kCount != paths.size()) {
        return CompileError("kit: multiple inputs must be all .k sources or all .kimg module parts")
    }
    return try compileKFiles(paths, withTests, null)
}
