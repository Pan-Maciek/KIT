// `kitc --project`: compiles a kit.toml project and its dependencies, one
// module part each (docs/design/modules.md). Reading the project and its bundles is
// driver/; linking and verifying the parts is the caller's (src/cli/compile.cpp).

import driver.*

import kit.collection.*
import kit.core.*
import kit.io.*
import kit.json.*

// `testInfos`: the `@Test` functions of the root module.
class InMemoryProjectBuild(
    val kind: ModuleKind,
    val parts: ArrayList<ImgImage>,
    val rootPartBytes: ImmutableArray<UByte>?,
    val project: Project,
    val testInfos: ArrayList<TestInfo>
)

// `warningsOut`, when given, receives the JSON of the warnings of every module compiled here.
fun compileProjectInMemory(
    path: String,
    stdFiles: ArrayList<SourceFile>,
    testLibFiles: ArrayList<SourceFile>?,
    warningsOut: JsonArray?
): CompileError!InMemoryProjectBuild {
    val project = try loadProject(path, testLibFiles) catch { else -> return CompileError(ex.message, null) }
    val parts = ArrayList<ImgImage>()
    val testInfos = ArrayList<TestInfo>()
    var rootPartBytes: ImmutableArray<UByte>? = null
    val n = project.specs.size()
    for (i in 0 until n) {
        val m = project.modules[i]
        val prebuilt = m.prebuilt
        if (prebuilt != null) {
            val image = try readImage(prebuilt) catch {
                else -> return CompileError("${m.dir}: error: module.kimg: ${ex.message}", null)
            }
            parts.add(image)
            continue
        }
        val modTests: ArrayList<TestInfo>? = if (i + 1 == n) testInfos else null
        val part = try compilePartInMemory(project, project.specs[i], stdFiles, modTests, warningsOut)
        val partBytes = encodeImagePart(part)
        if (i + 1 == n) rootPartBytes = partBytes
        val image = try readImage(partBytes) catch {
            else -> return CompileError("internal compiler error: ${ex.message}", null)
        }
        parts.add(image)
    }
    return InMemoryProjectBuild(project.root.kind, parts, rootPartBytes, project, testInfos)
}

// Writes into `outDir` one file per module and a plan, `plan.txt`, of
// tab-separated lines in link order (std is not among them):
//   kind       app|library          the root module's
//   part       FILE.kir             a module part compiled here (when --emit-kir)
//   part-kimg  FILE.kimg            a module part compiled directly to .kimg
//   bundle     FILE.kimg  PATH      the part image of the bundle at PATH
//   test       NAME                 a `@Test` function of the root module
// `testLibPaths`: given (not empty) for a test build.
fun buildProject(
    path: String,
    outDir: String,
    stdPaths: ArrayList<String>,
    testLibPaths: ArrayList<String>,
    emitPartKimg: Boolean,
    emitKir: Boolean
) {
    var testLibrary: ArrayList<SourceFile>? = null
    if (!testLibPaths.isEmpty()) {
        val files = ArrayList<SourceFile>()
        for (p in testLibPaths) files.add(SourceFile(p, readSource(p), testModule, null))
        testLibrary = files
    }
    val project = openProject(path, testLibrary)
    val std = ArrayList<SourceFile>()
    for (p in stdPaths) std.add(SourceFile(p, readSource(p), "std", null))

    val plan = StringBuilder()
    plan.appendLine("kind\t${project.root.kind.text}")
    val n = project.specs.size()
    for (i in 0 until n) {
        val m = project.modules[i]
        val image = m.prebuilt
        if (image != null) {
            writeOutput("$outDir/$i.kimg", image)
            plan.appendLine("bundle\t$i.kimg\t${m.dir}")
            continue
        }
        // Only the root module's tests are listed.
        val tests: ArrayList<TestInfo>? = if (i + 1 == n) ArrayList<TestInfo>() else null
        val mod = compilePart(project, project.specs[i], std, tests)
        if (emitKir) {
            writeOutput("$outDir/$i.kir", IrPrinter.render(mod).toByteArray())
            if (emitPartKimg) writeOutput("$outDir/$i.kimg", encodeImagePart(mod))
            plan.appendLine("part\t$i.kir")
        } else {
            writeOutput("$outDir/$i.kimg", encodeImagePart(mod))
            plan.appendLine("part-kimg\t$i.kimg")
        }
        if (tests != null) {
            for (t in tests) plan.appendLine("test\t${t.irRef}")
        }
    }
    writeOutput("$outDir/plan.txt", plan.toString().toByteArray())
}

// `kitc --project --bundle`: the `.klib` of the root module, given the image
// of its compiled part.
fun bundleProject(path: String, imagePath: String, outPath: String) {
    val project = openProject(path, null)
    writeOutput(outPath, writeBundle(project, readSource(imagePath)))
}

private fun openProject(path: String, testLibrary: ArrayList<SourceFile>?): Project {
    return try loadProject(path, testLibrary) catch { else -> exitWithError(ex.message) }
}

private fun readSource(path: String): Array<UByte> {
    return try readFileBytes(path) catch { else -> exitWithError("kitc: cannot read '$path'") }
}

private fun writeOutput(path: String, data: ReadOnlyArray<UByte>) {
    try writeFile(path, data) catch { else -> exitWithError("kitc: cannot write '$path'") }
}

// The names of `spec`'s module and of everything it depends on, transitively.
private fun dependencyClosure(project: Project, spec: ModuleSpec): HashSet<String> {
    val needed = HashSet<String>()
    needed.add(spec.name)
    var grew = true
    while (grew) {
        grew = false
        for (s in project.specs) {
            if (s.name !in needed) continue
            for (d in s.deps) {
                if (needed.add(d)) grew = true
            }
        }
    }
    return needed
}

// The IR of one module part. The module and what it depends on are checked,
// from their sources, but only the module itself is lowered. `testInfos` and `warningsOut`
// are filled when given (the warnings only on success).
private fun compilePartInMemory(
    project: Project,
    spec: ModuleSpec,
    std: ArrayList<SourceFile>,
    testInfos: ArrayList<TestInfo>?,
    warningsOut: JsonArray?
): CompileError!IrModule {
    val needed = dependencyClosure(project, spec)
    val program = Program()
    program.addModule("std", false)
    for (s in project.specs) {
        if (s.name !in needed) continue
        val index = program.addModule(s.name, true)
        for (d in s.deps) program.moduleDeps[index].add(d)
    }
    val emitIndex = program.moduleIndex(spec.name)!!
    program.emitModule = emitIndex
    for (m in project.modules) {
        if (m.name == spec.name) program.moduleVersions[emitIndex] = m.version
    }

    val diags = Diagnostics()
    for (m in project.modules) program.sourceRoots.add(m.dir)
    for (f in std) addSource(f.source, f.filename, 0, diags, program)
    program.numStdlibFiles = std.size()
    for (s in project.specs) {
        if (s.name !in needed) continue
        for (f in project.files) {
            if (f.module == s.name) addSource(f.source, f.filename, program.moduleIndex(s.name)!!, diags, program)
        }
    }
    if (diags.hasErrors() || !checkProgram(program, diags)) {
        return CompileError(diags.formatAll(), diags)
    }
    if (testInfos != null) testInfos.addAll(collectTestInfos(program, diags))
    if (warningsOut != null) addWarningsJson(diags, warningsOut)
    return lowerProgram(program)
}

private fun compilePart(
    project: Project,
    spec: ModuleSpec,
    std: ArrayList<SourceFile>,
    tests: ArrayList<TestInfo>?
): IrModule {
    return try compilePartInMemory(project, spec, std, tests, null) catch { else -> exitWithError(ex.message) }
}
