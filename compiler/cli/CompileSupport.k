// In-memory compilation, linking, and verification helpers for the unified `kit` CLI.

import driver.*

import kit.collection.*
import kit.core.*
import kit.io.*
import kit.json.*

// Why a program could not be compiled, linked or loaded: the complete message for the
// user. The lower layers (`DriverError`, `ImageError`, `LinkError`, `ExeError`) are caught
// where their message gets its context, such as the path of the file that was read.
// `diags` holds the source diagnostics of a parse or check failure (for `kit check --json`),
// and is null for the others.
error class CompileError(val message: String, val diags: Diagnostics?)

// A linked and verified program, as a model and as the bytes of its image.
class CompiledImage(
    val image: ImgImage,
    val bytes: ReadOnlyArray<UByte>,
    val staticLibs: ArrayList<String>?
)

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
    val img = try linkImages(parts) catch { else -> return CompileError("$errPrefix${ex.message}", null) }
    val errs = verifyImage(img)
    if (!errs.isEmpty()) return CompileError(formatVerifyErrors("${errPrefix}invalid program: ", errs), null)
    return CompiledImage(img, encodeImage(img), null)
}

fun loadSingleKimg(path: String): CompileError!CompiledImage {
    val bytes = try readFileBytes(path) catch { else -> return CompileError("kit: cannot read '$path'", null) }
    val img = try readImage(bytes) catch { else -> return CompileError("$path: ${ex.message}", null) }
    val errs = verifyImage(img)
    if (!errs.isEmpty()) return CompileError(formatVerifyErrors("", errs), null)
    return CompiledImage(img, copyOfRange(bytes, 0, bytes.size), null)
}

fun linkKimgFiles(paths: ArrayList<String>): CompileError!CompiledImage {
    val parts = ArrayList<ImgImage>()
    for (p in paths) {
        if (!p.endsWith(".kimg")) return CompileError("kit: expected .kimg module part, got '$p'", null)
        val bytes = try readFileBytes(p) catch { else -> return CompileError("kit: cannot read '$p'", null) }
        parts.add(try readImage(bytes) catch { else -> return CompileError("$p: ${ex.message}", null) })
    }
    return try linkAndVerifyParts(parts, "kit: link: ")
}

// The JSON form of one diagnostic, as `kit check --json` prints it. Lines and columns are 1-based;
// `endLine` and `endCol` give the place just after the diagnostic's text.
fun diagnosticToJson(diags: Diagnostics, d: Diagnostic): JsonObject {
    val file = if (d.loc.fileId in 0..<diags.files.size()) diags.files[d.loc.fileId] else ""
    val startLc = diags.lineColOf(d.loc)
    val endLc = if (d.loc.len > 0) diags.lineColOf(Span(d.loc.fileId, d.loc.end(), 0)) else startLc
    val sev = if (d.severity == DiagSeverity.Warning) "warning" else "error"
    val notesArr = jsonArray()
    for (n in d.notes) {
        val nFile = if (n.span.fileId in 0..<diags.files.size()) diags.files[n.span.fileId] else ""
        val nLc = diags.lineColOf(n.span)
        val note = jsonObject()
        note.put("file", nFile)
        note.put("start", n.span.start)
        note.put("len", n.span.len)
        note.put("line", nLc.line)
        note.put("col", nLc.col)
        note.put("message", n.message)
        notesArr.add(note)
    }
    val obj = jsonObject()
    obj.put("file", file)
    obj.put("start", d.loc.start)
    obj.put("len", d.loc.len)
    obj.put("line", startLc.line)
    obj.put("col", startLc.col)
    obj.put("endLine", endLc.line)
    obj.put("endCol", endLc.col)
    obj.put("severity", sev)
    obj.put("code", d.code)
    obj.put("message", d.message)
    obj.put("notes", notesArr)
    return obj
}

// Every diagnostic of `diags` (errors, then warnings) as JSON objects.
fun diagnosticsToJsonArray(diags: Diagnostics): JsonArray {
    val arr = jsonArray()
    for (d in diags.allDiagnostics()) arr.add(diagnosticToJson(diags, d))
    return arr
}

// Adds the warnings of a compile that succeeded to `out`.
fun addWarningsJson(diags: Diagnostics, out: JsonArray) {
    for (d in diags.warnings) out.add(diagnosticToJson(diags, d))
}

// One error with no source position (I/O, manifest, link or verification failure).
fun plainErrorJsonObject(msg: String): JsonObject {
    val obj = jsonObject()
    obj.put("file", "")
    obj.put("start", 0)
    obj.put("len", 0)
    obj.put("line", 0)
    obj.put("col", 0)
    obj.put("endLine", 0)
    obj.put("endCol", 0)
    obj.put("severity", "error")
    obj.put("code", "")
    obj.put("message", msg)
    obj.put("notes", jsonArray())
    return obj
}

// Adds what a failed compile reports to `out`: its diagnostics when it has errors, else one plain error.
fun appendCompileErrorJson(ex: CompileError, out: JsonArray) {
    val diags = ex.diags
    if (diags != null && diags.hasErrors()) {
        out.addAll(diagnosticsToJsonArray(diags).items)
    } else {
        out.add(plainErrorJsonObject(ex.message))
    }
}

// `testInfosOut` and `warningsOut`, when given, receive the `@Test` functions of the program and the
// JSON of its warnings (only on success).
fun compileKFiles(
    paths: ArrayList<String>,
    withTests: Boolean,
    testInfosOut: ArrayList<TestInfo>?,
    warningsOut: JsonArray?
): CompileError!CompiledImage {
    val stdFiles = bundledStdFiles()
    val stdImg = bundledStdImage() ?: return CompileError("kit: bundled std.kimg resource is missing", null)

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
        val bytes = try readFileBytes(p) catch { else -> return CompileError("kit: cannot read '$p'", null) }
        addSource(bytes, p, appModule, diags, program)
    }

    if (diags.hasErrors() || !checkProgram(program, diags)) return CompileError(diags.formatAll(), diags)
    if (testInfosOut != null) testInfosOut.addAll(collectTestInfos(program, diags))
    if (warningsOut != null) addWarningsJson(diags, warningsOut)

    val mod = lowerProgram(program)
    val partBytes = encodeImagePart(mod)
    val partImg = try readImage(partBytes) catch { else -> return CompileError("internal compiler error: ${ex.message}", null) }

    val parts = ArrayList<ImgImage>()
    parts.add(stdImg)
    parts.add(partImg)
    return try linkAndVerifyParts(parts, "internal compiler error: error: link: ")
}

// `testInfosOut` and `warningsOut`: as for `compileKFiles`. The `@Test` functions are those of the project's root module.
fun loadProjectImage(
    path: String,
    withTests: Boolean,
    testInfosOut: ArrayList<TestInfo>?,
    warningsOut: JsonArray?
): CompileError!ProjectImage {
    val stdFiles = bundledStdFiles()
    val stdImg = bundledStdImage() ?: return CompileError("kit: bundled std.kimg resource is missing", null)
    val testLib = if (withTests) bundledStdTestFiles() else null
    val build = try compileProjectInMemory(path, stdFiles, testLib, warningsOut)
    if (testInfosOut != null) testInfosOut.addAll(build.testInfos)

    val allParts = ArrayList<ImgImage>()
    allParts.add(stdImg)
    for (p in build.parts) allParts.add(p)

    val linked = try linkAndVerifyParts(allParts, "error: link: ")
    return ProjectImage(linked.image, linked.bytes, build.kind, build.rootPartBytes, build.project)
}

// `warningsOut`: as for `compileKFiles`.
fun loadCliInputs(paths: ArrayList<String>, withTests: Boolean, warningsOut: JsonArray?): CompileError!CompiledImage {
    if (paths.size() == 1 && isProjectPath(paths[0])) {
        val proj = try loadProjectImage(paths[0], withTests, null, warningsOut)
        return CompiledImage(proj.image, proj.bytes, proj.project.root.staticLibs)
    }
    if (paths.size() == 1) {
        val p = paths[0]
        if (p.endsWith(".k")) return try compileKFiles(paths, withTests, null, warningsOut)
        if (p.endsWith(".kimg")) return try loadSingleKimg(p)
        return CompileError("kit: expected .k or .kimg file, got '$p'", null)
    }
    var kCount = 0
    for (p in paths) {
        if (p.endsWith(".k")) kCount++
    }
    if (kCount == 0) return try linkKimgFiles(paths)
    if (kCount != paths.size()) {
        return CompileError("kit: multiple inputs must be all .k sources or all .kimg module parts", null)
    }
    return try compileKFiles(paths, withTests, null, warningsOut)
}
