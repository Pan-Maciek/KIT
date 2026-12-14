// `kitc --project`: compiles a kit.toml project and its dependencies, one
// module part each (docs/design/modules.md). Reading the project and its bundles is
// driver/; linking and verifying the parts is the caller's (src/cli/compile.cpp).

import driver.*

class InMemoryProjectBuild(
    val kind: ModuleKind,
    val parts: ArrayList<ImgImage>,
    val rootPartBytes: ImmutableArray<UByte>?,
    val project: Project,
    val tests: ArrayList<String>
)

class InMemoryProjectResult(val build: InMemoryProjectBuild?, val error: String?)

private class PartCompileResult(val module: IrModule?, val error: String?)

fun compileProjectInMemory(
    path: String,
    stdFiles: ArrayList<SourceFile>,
    testLibFiles: ArrayList<SourceFile>?
): InMemoryProjectResult {
    val loaded = loadProject(path, testLibFiles)
    val project = when (loaded) {
        is Ok -> loaded.value
        is Fail -> return InMemoryProjectResult(null, loaded.message)
    }
    val parts = ArrayList<ImgImage>()
    val tests = ArrayList<String>()
    var rootPartBytes: ImmutableArray<UByte>? = null
    val n = project.specs.size()
    for (i in 0 until n) {
        val m = project.modules[i]
        val prebuilt = m.prebuilt
        if (prebuilt != null) {
            val res = readImage(prebuilt)
            val img = res.image
            if (img == null) {
                return InMemoryProjectResult(null, "${m.dir}: error: module.kimg: ${res.error!!}")
            }
            parts.add(img)
            continue
        }
        val modTests: ArrayList<String>? = if (i + 1 == n) tests else null
        val partRes = compilePartInMemory(project, project.specs[i], stdFiles, modTests)
        if (partRes.error != null) return InMemoryProjectResult(null, partRes.error)
        val partBytes = encodeImagePart(partRes.module!!)
        if (i + 1 == n) rootPartBytes = partBytes
        val decoded = readImage(partBytes)
        val img = decoded.image
        if (img == null) {
            return InMemoryProjectResult(null, "internal compiler error: ${decoded.error!!}")
        }
        parts.add(img)
    }
    return InMemoryProjectResult(
        InMemoryProjectBuild(project.root.kind, parts, rootPartBytes, project, tests),
        null
    )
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
        val tests: ArrayList<String>? = if (i + 1 == n) ArrayList<String>() else null
        val mod = compilePart(project, project.specs[i], std, tests)
        if (emitKir) {
            writeOutput("$outDir/$i.kir", mod.printToString().toByteArray())
            if (emitPartKimg) writeOutput("$outDir/$i.kimg", encodeImagePart(mod))
            plan.appendLine("part\t$i.kir")
        } else {
            writeOutput("$outDir/$i.kimg", encodeImagePart(mod))
            plan.appendLine("part-kimg\t$i.kimg")
        }
        if (tests != null) {
            for (t in tests) plan.appendLine("test\t$t")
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
    val loaded = loadProject(path, testLibrary)
    return when (loaded) {
        is Ok -> loaded.value
        is Fail -> {
            eprintln(loaded.message)
            exitProcess(1)
        }
    }
}

private fun readSource(path: String): Array<UByte> {
    val bytes = readFileBytes(path)
    if (bytes == null) {
        eprintln("kitc: cannot read '$path'")
        exitProcess(1)
    }
    return bytes
}

private fun writeOutput(path: String, data: ReadOnlyArray<UByte>) {
    if (!writeFile(path, data)) {
        eprintln("kitc: cannot write '$path'")
        exitProcess(1)
    }
}

// The names of `spec`'s module and of everything it depends on, transitively.
private fun dependencyClosure(project: Project, spec: ModuleSpec): HashSet<String> {
    val needed = HashSet<String>()
    needed.add(spec.name)
    var grew = true
    while (grew) {
        grew = false
        for (s in project.specs) {
            if (!needed.contains(s.name)) continue
            for (d in s.deps) {
                if (needed.add(d)) grew = true
            }
        }
    }
    return needed
}

// The IR of one module part. The module and what it depends on are checked,
// from their sources, but only the module itself is lowered.
private fun compilePartInMemory(
    project: Project,
    spec: ModuleSpec,
    std: ArrayList<SourceFile>,
    tests: ArrayList<String>?
): PartCompileResult {
    val needed = dependencyClosure(project, spec)
    val program = Program()
    program.addModule("std", false)
    for (s in project.specs) {
        if (!needed.contains(s.name)) continue
        val index = program.addModule(s.name, true)
        for (d in s.deps) program.moduleDeps[index].add(d)
    }
    val emitIndex = program.moduleIndex(spec.name)!!
    program.emitModule = emitIndex
    for (m in project.modules) {
        if (m.name == spec.name) program.moduleVersions[emitIndex] = m.version
    }

    val diags = Diagnostics()
    for (f in std) addSource(f.source, f.filename, 0, diags, program)
    program.numStdlibFiles = std.size()
    for (s in project.specs) {
        if (!needed.contains(s.name)) continue
        for (f in project.files) {
            if (f.module == s.name) addSource(f.source, f.filename, program.moduleIndex(s.name)!!, diags, program)
        }
    }
    if (diags.hasErrors() || !checkProgram(program, diags)) {
        return PartCompileResult(null, diags.formatAll())
    }
    if (tests != null) tests.addAll(testNames(program))
    return PartCompileResult(lowerProgram(program), null)
}

private fun compilePart(
    project: Project,
    spec: ModuleSpec,
    std: ArrayList<SourceFile>,
    tests: ArrayList<String>?
): IrModule {
    val res = compilePartInMemory(project, spec, std, tests)
    if (res.error != null) {
        eprintln(res.error!!)
        exitProcess(1)
    }
    return res.module!!
}
