// In-memory compilation, linking, and verification helpers for the unified `kit` CLI.

import driver.*

class CompileImageResult(
    val image: ImgImage?,
    val bytes: ReadOnlyArray<UByte>?,
    val error: String?
)

class ProjectImageResult(
    val image: ImgImage?,
    val bytes: ReadOnlyArray<UByte>?,
    val kind: String,
    val rootPartBytes: ImmutableArray<UByte>?,
    val project: Project?,
    val error: String?
)

class IrTextResult(val text: String?, val error: String?)

fun isProjectPath(path: String): Boolean {
    if (fileName(path) == "kit.toml") return isFile(path)
    return isDirectory(path) && isFile(joinPath(path, "kit.toml"))
}

fun imageEntryName(img: ImgImage): String =
    if (img.entry.isEmpty()) "main" else img.entry

private fun findImageFunction(img: ImgImage, ref: String): Int {
    var start = 0
    if (ref.startsWith("[")) {
        val close = ref.indexOf(']')
        if (close >= 0) start = close + 1
    }
    val b = ref.indexOf("[", start)
    val name = if (b < 0) ref else ref.substring(0, b)
    val sig = if (b < 0) "" else ref.substring(b)
    var found = -1
    for (i in 0 until img.functions.size()) {
        val f = img.functions[i]
        if (f.name != name) continue
        if (!sig.isEmpty()) {
            if (verifyFnSig(f) == sig) return i
            continue
        }
        if (found >= 0) return -1
        found = i
    }
    return found
}

fun resolveImageEntry(img: ImgImage, name: String): String {
    if (findImageFunction(img, name) >= 0) return name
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
): CompileImageResult {
    val linked = linkImages(parts)
    val img = linked.image
    if (img == null) {
        return CompileImageResult(null, null, "$errPrefix${linked.error!!}")
    }
    val errs = verifyImage(img)
    if (!errs.isEmpty()) {
        return CompileImageResult(null, null, formatVerifyErrors("${errPrefix}invalid program: ", errs))
    }
    return CompileImageResult(img, encodeImage(img), null)
}

fun loadSingleKimg(path: String): CompileImageResult {
    val bytes = readFileBytes(path)
        ?: return CompileImageResult(null, null, "kit: cannot read '$path'")
    val res = readImage(bytes)
    val img = res.image
    if (img == null) {
        return CompileImageResult(null, null, "$path: ${res.error!!}")
    }
    val errs = verifyImage(img)
    if (!errs.isEmpty()) {
        return CompileImageResult(null, null, formatVerifyErrors("", errs))
    }
    return CompileImageResult(img, copyOfRange(bytes, 0, bytes.size), null)
}

fun linkKimgFiles(paths: ArrayList<String>): CompileImageResult {
    val parts = ArrayList<ImgImage>()
    for (p in paths) {
        if (!p.endsWith(".kimg")) {
            return CompileImageResult(null, null, "kit: expected .kimg module part, got '$p'")
        }
        val bytes = readFileBytes(p)
            ?: return CompileImageResult(null, null, "kit: cannot read '$p'")
        val res = readImage(bytes)
        val img = res.image
        if (img == null) {
            return CompileImageResult(null, null, "$p: ${res.error!!}")
        }
        parts.add(img)
    }
    return linkAndVerifyParts(parts, "kit: link: ")
}

fun compileKFiles(
    paths: ArrayList<String>,
    withTests: Boolean,
    testsOut: ArrayList<String>?
): CompileImageResult {
    val stdFiles = bundledStdFiles()
    val stdImg = bundledStdImage()
    if (stdImg == null) {
        return CompileImageResult(null, null, "kit: bundled std.kimg resource is missing")
    }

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
        val testModIdx = program.moduleIndex(testModule)
        for (tf in bundledStdTestFiles()) {
            addSource(tf.source, tf.filename, testModIdx, diags, program)
        }
    }

    for (p in paths) {
        val bytes = readFileBytes(p)
            ?: return CompileImageResult(null, null, "kit: cannot read '$p'")
        addSource(bytes, p, appModule, diags, program)
    }

    if (diags.hasErrors() || !checkProgram(program, diags)) {
        return CompileImageResult(null, null, diags.formatAll())
    }
    if (testsOut != null) testsOut.addAll(testNames(program))

    val mod = lowerProgram(program)
    val partBytes = encodeImagePart(mod)
    val decoded = readImage(partBytes)
    val partImg = decoded.image
        ?: return CompileImageResult(null, null, "internal compiler error: ${decoded.error!!}")

    val parts = ArrayList<ImgImage>()
    parts.add(stdImg)
    parts.add(partImg)
    return linkAndVerifyParts(parts, "internal compiler error: error: link: ")
}

fun compileKFilesToIr(paths: ArrayList<String>): IrTextResult {
    val stdFiles = bundledStdFiles()
    val program = Program()
    program.addModule("std", false)
    val appModule = program.addModule("app", false)

    val diags = Diagnostics()
    for (sf in stdFiles) addSource(sf.source, sf.filename, 0, diags, program)
    program.numStdlibFiles = stdFiles.size()

    for (p in paths) {
        val bytes = readFileBytes(p)
            ?: return IrTextResult(null, "kit: cannot read '$p'")
        addSource(bytes, p, appModule, diags, program)
    }

    if (diags.hasErrors() || !checkProgram(program, diags)) {
        return IrTextResult(null, diags.formatAll())
    }
    val mod = lowerProgram(program)
    return IrTextResult(mod.printToString(), null)
}

fun loadProjectImage(
    path: String,
    withTests: Boolean,
    testsOut: ArrayList<String>?
): ProjectImageResult {
    val stdFiles = bundledStdFiles()
    val stdImg = bundledStdImage()
    if (stdImg == null) {
        return ProjectImageResult(null, null, "", null, null, "kit: bundled std.kimg resource is missing")
    }
    val testLib = if (withTests) bundledStdTestFiles() else null
    val projRes = compileProjectInMemory(path, stdFiles, testLib)
    if (projRes.error != null) {
        return ProjectImageResult(null, null, "", null, null, projRes.error)
    }
    val build = projRes.build!!
    if (testsOut != null) testsOut.addAll(build.tests)

    val allParts = ArrayList<ImgImage>()
    allParts.add(stdImg)
    for (p in build.parts) allParts.add(p)

    val linked = linkAndVerifyParts(allParts, "error: link: ")
    if (linked.error != null) {
        return ProjectImageResult(null, null, build.kind, build.rootPartBytes, build.project, linked.error)
    }
    return ProjectImageResult(linked.image, linked.bytes, build.kind, build.rootPartBytes, build.project, null)
}

fun loadCliInputs(paths: ArrayList<String>, withTests: Boolean): CompileImageResult {
    if (paths.size() == 1 && isProjectPath(paths[0])) {
        val proj = loadProjectImage(paths[0], withTests, null)
        return CompileImageResult(proj.image, proj.bytes, proj.error)
    }
    if (paths.size() == 1) {
        val p = paths[0]
        if (p.endsWith(".k")) return compileKFiles(paths, withTests, null)
        if (p.endsWith(".kimg")) return loadSingleKimg(p)
        return CompileImageResult(null, null, "kit: expected .k or .kimg file, got '$p'")
    }
    var kCount = 0
    for (p in paths) {
        if (p.endsWith(".k")) kCount++
    }
    if (kCount == 0) return linkKimgFiles(paths)
    if (kCount != paths.size()) {
        return CompileImageResult(null, null, "kit: multiple inputs must be all .k sources or all .kimg module parts")
    }
    return compileKFiles(paths, withTests, null)
}
