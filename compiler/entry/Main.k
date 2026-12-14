// Entry point of the self-hosted kit compiler (`kitc`).
//
// Usage:
//   kitc [--std STD.k]... SOURCE.k... -o OUT.kimg [--part]
//   kitc [--std STD.k]... SOURCE.k... -o OUT.kir
//   kitc [--std STD.k]... SOURCE.k...            (prints .kir to stdout)
//   kitc [--std STD.k]... [--module NAME [--deps A,B] SOURCE.k...]... -o OUT.kimg
//   kitc [--std STD.k]... [--emit-kimg OUT.kimg [--part]] [--emit-kir] ...
//   kitc [--std STD.k]... [--test-lib LIB.k]... --project PATH --out-dir DIR [--emit-kir] [--emit-part-kimg]
//   kitc --project PATH --bundle PART.kimg -o OUT.klib
//   kitc --dump-kimg [-c] [-v] [-s] [NAME] FILE.kimg
//
// Without `--std`, sources are compiled against the std bundled in `kit`, so
// `kit compile --emit-kir FILE.k` prints a program's textual IR.
//
// `--project` compiles a kit.toml project (compiler/entry/ProjectBuild.k).
// `--std` files form the module `std`. Sources before any `--module` form the
// implicit module `app`, which sees every module; a named module sees only
// itself, `std` and the modules listed in its `--deps`.
// `--emit-module NAME` checks every module but lowers only NAME (all of its
// declarations), for separate compilation; the parts are linked by `kit`.
// `--list-tests PATH` writes the IR names of the lowered `@Test` functions,
// one per line.

import driver.*

fun main(args: Array<String>) {
    if (args.size == 0) {
        printKitUsage(true)
        exitProcess(2)
    }
    val cmd = args[0]
    if (cmd == "run") {
        cmdRun(args)
        return
    }
    if (cmd == "build") {
        cmdBuild(args)
        return
    }
    if (cmd == "test") {
        cmdTest(args)
        return
    }
    if (cmd == "check") {
        cmdCheck(args)
        return
    }
    if (cmd == "ir") {
        cmdIr(args)
        return
    }
    if (cmd == "new") {
        cmdNew(args)
        return
    }
    if (cmd == "help" || cmd == "-h" || cmd == "--help") {
        cmdHelp(args)
        return
    }
    if (cmd == "compile") {
        runCompileCommand(sliceArgs(args, 1))
        return
    }
    if (cmd.startsWith("--") || cmd.endsWith(".k")) {
        runCompileCommand(args)
        return
    }
    eprintln("kit: unknown command '$cmd'")
    printKitUsage(true)
    exitProcess(2)
}

fun runCompileCommand(args: Array<String>) {
    val stdPaths = ArrayList<String>()
    val srcPaths = ArrayList<String>()
    val srcModules = ArrayList<Int>()
    val program = Program()
    program.addModule("std", false)
    var curModule = -1
    var emitName = ""
    var externalName = ""
    var outPath = ""
    var emitKimgPath = ""
    var emitPart = false
    var emitPartKimg = false
    var emitKir = false
    var dumpKimg = false
    var verifyMode = false
    var linkMode = false
    var packageMode = false
    var precompileFlag = false
    var runtimePath = ""
    var kimgPath = ""
    val resourceSpecs = ArrayList<String>()
    val zipSpecs = ArrayList<String>()
    var codePath = ""
    var testsPath = ""
    var projectPath = ""
    var outDir = ""
    var bundleImage = ""
    val testLibPaths = ArrayList<String>()
    var i = 0
    while (i < args.size) {
        val a = args[i]
        if (a == "--std" && i + 1 < args.size) {
            stdPaths.add(args[i + 1])
            i += 2
        } else if (a == "--module" && i + 1 < args.size) {
            val name = args[i + 1]
            if (program.moduleIndex(name) != null) {
                eprintln("kitc: module '$name' is given twice")
                exitProcess(2)
            }
            curModule = program.addModule(name, true)
            i += 2
        } else if (a == "--deps" && i + 1 < args.size) {
            if (curModule < 0) {
                eprintln("kitc: '--deps' must follow '--module NAME'")
                exitProcess(2)
            }
            for (d in splitComma(args[i + 1])) program.moduleDeps[curModule].add(d)
            i += 2
        } else if (a == "--emit-module" && i + 1 < args.size) {
            emitName = args[i + 1]
            i += 2
        } else if (a == "--external" && i + 1 < args.size) {
            externalName = args[i + 1]
            i += 2
        } else if (a == "--list-tests" && i + 1 < args.size) {
            testsPath = args[i + 1]
            i += 2
        } else if (a == "--project" && i + 1 < args.size) {
            projectPath = args[i + 1]
            i += 2
        } else if (a == "--out-dir" && i + 1 < args.size) {
            outDir = args[i + 1]
            i += 2
        } else if (a == "--bundle" && i + 1 < args.size) {
            bundleImage = args[i + 1]
            i += 2
        } else if (a == "--test-lib" && i + 1 < args.size) {
            testLibPaths.add(args[i + 1])
            i += 2
        } else if (a == "--emit-kimg" && i + 1 < args.size) {
            emitKimgPath = args[i + 1]
            i += 2
        } else if (a == "--part") {
            emitPart = true
            i++
        } else if (a == "--emit-part-kimg") {
            emitPartKimg = true
            i++
        } else if (a == "--emit-kir") {
            emitKir = true
            i++
        } else if (a == "--dump-kimg") {
            dumpKimg = true
            i++
        } else if (a == "--verify") {
            verifyMode = true
            i++
        } else if (a == "--link") {
            linkMode = true
            i++
        } else if (a == "--package") {
            packageMode = true
            i++
        } else if (a == "--precompile") {
            precompileFlag = true
            i++
        } else if (a == "--runtime" && i + 1 < args.size) {
            runtimePath = args[i + 1]
            i += 2
        } else if (a == "--kimg" && i + 1 < args.size) {
            kimgPath = args[i + 1]
            i += 2
        } else if (a == "--resource" && i + 1 < args.size) {
            resourceSpecs.add(args[i + 1])
            i += 2
        } else if (a == "--resource-zip" && i + 1 < args.size) {
            zipSpecs.add(args[i + 1])
            i += 2
        } else if (a == "--code" && i + 1 < args.size) {
            codePath = args[i + 1]
            i += 2
        } else if (a == "-o" && i + 1 < args.size) {
            outPath = args[i + 1]
            i += 2
        } else if (a == "-h" || a == "--help") {
            println("usage: kitc [--std STD.k]... SOURCE.k... [--emit-kir] [-o OUT.kir]")
            return
        } else {
            if (curModule < 0) curModule = program.addModule("app", false)
            srcPaths.add(a)
            srcModules.add(curModule)
            i++
        }
    }
    if (dumpKimg) {
        dumpKimgCommand(args)
        return
    }
    if (verifyMode) {
        verifyCommand(srcPaths)
        return
    }
    if (linkMode) {
        linkCommand(srcPaths, outPath, emitPart, codePath)
        return
    }
    if (packageMode) {
        packageCommand(runtimePath, kimgPath, resourceSpecs, zipSpecs, precompileFlag, outPath)
        return
    }
    if (!projectPath.isEmpty()) {
        if (!bundleImage.isEmpty()) bundleProject(projectPath, bundleImage, outPath)
        else buildProject(projectPath, outDir, stdPaths, testLibPaths, emitPartKimg, emitKir)
        return
    }
    if (srcPaths.isEmpty() && emitName.isEmpty()) {
        eprintln("kitc: no input files")
        exitProcess(2)
    }
    if (!emitName.isEmpty()) {
        program.emitModule = program.moduleIndex(emitName)
        if (program.emitModule == null) {
            eprintln("kitc: '--emit-module $emitName' names no module")
            exitProcess(2)
        }
    }

    if (!externalName.isEmpty()) {
        program.externalModule = program.moduleIndex(externalName)
        if (program.externalModule == null) {
            eprintln("kitc: '--external $externalName' names no module")
            exitProcess(2)
        }
    }

    checkModuleGraph(program)
    val diags = Diagnostics()

    for (sp in stdPaths) loadFile(sp, 0, diags, program)
    program.numStdlibFiles = stdPaths.size()
    if (stdPaths.isEmpty()) {
        val bundled = bundledStdFiles()
        for (f in bundled) addSource(f.source, f.filename, 0, diags, program)
        program.numStdlibFiles = bundled.size()
    }
    for (k in 0 until srcPaths.size()) loadFile(srcPaths[k], srcModules[k], diags, program)

    checkSources(program, diags)

    if (!testsPath.isEmpty()) writeTestList(program, testsPath)

    val mod = lowerProgram(program)
    val kimgDest = if (!emitKimgPath.isEmpty()) emitKimgPath
                   else if (outPath.endsWith(".kimg") && !emitKir) outPath
                   else ""
    if (!kimgDest.isEmpty()) {
        val kimg = if (emitPart) encodeImagePart(mod) else encodeImage(mod)
        if (!writeFile(kimgDest, kimg)) {
            eprintln("kitc: cannot write '$kimgDest'")
            exitProcess(1)
        }
    }
    val wantKir = emitKir || (outPath != kimgDest && (!outPath.isEmpty() || kimgDest.isEmpty()))
    if (!wantKir) return
    val irText = mod.printToString()
    if (outPath.isEmpty()) {
        print(irText)
    } else {
        if (!writeFile(outPath, irText)) {
            eprintln("kitc: cannot write '$outPath'")
            exitProcess(1)
        }
    }
}

private fun verifyCommand(files: ArrayList<String>) {
    if (files.size() != 1) {
        eprintln("usage: kitc --verify FILE.kimg")
        exitProcess(2)
    }
    val path = files[0]
    val bytes = readFileBytes(path)
    if (bytes == null) {
        eprintln("kitc: cannot read '$path'")
        exitProcess(1)
    }
    val res = readImage(bytes)
    val img = res.image
    if (img == null) {
        eprintln("$path: ${res.error!!}")
        exitProcess(1)
    }
    val errs = verifyImage(img)
    if (!errs.isEmpty()) {
        for (e in errs) eprintln(e)
        exitProcess(1)
    }
}

private fun linkCommand(
    partPaths: ArrayList<String>,
    outPath: String,
    emitPart: Boolean,
    codePath: String
) {
    if (partPaths.isEmpty()) {
        eprintln("kitc: no input files")
        exitProcess(2)
    }
    if (outPath.isEmpty()) {
        eprintln("kitc: '--link' requires '-o OUT.kimg'")
        exitProcess(2)
    }
    val parts = ArrayList<ImgImage>()
    for (p in partPaths) {
        val bytes = readFileBytes(p)
        if (bytes == null) {
            eprintln("kitc: cannot read '$p'")
            exitProcess(1)
        }
        val res = readImage(bytes)
        val img = res.image
        if (img == null) {
            eprintln("$p: ${res.error!!}")
            exitProcess(1)
        }
        parts.add(img)
    }
    val linked = linkImages(parts)
    val img = linked.image
    if (img == null) {
        eprintln("kitc: ${linked.error!!}")
        exitProcess(1)
    }
    var codeBytes: Array<UByte>? = null
    if (!codePath.isEmpty()) {
        codeBytes = readFileBytes(codePath)
        if (codeBytes == null) {
            eprintln("kitc: cannot read '$codePath'")
            exitProcess(1)
        }
    }
    val outBytes = encodeImage(img, emitPart, codeBytes)
    if (!writeFile(outPath, outBytes)) {
        eprintln("kitc: cannot write '$outPath'")
        exitProcess(1)
    }
}

// The two sides of a NAME=PATH resource argument.
private fun splitResource(spec: String, expected: String): (name: String, path: String) {
    val eq = spec.indexOf("=")
    if (eq <= 0 || eq + 1 >= spec.length) {
        eprintln("kitc: expected $expected, got '$spec'")
        exitProcess(2)
    }
    return (spec.substring(0, eq), spec.substring(eq + 1, spec.length))
}

// Every file under `dir`, in path order; `prefix` is its path inside the archive.
private fun addZipEntries(dir: String, prefix: String, out: ArrayList<ZipEntry>) {
    val listing = listDirectory(dir)
    if (listing == null) {
        eprintln("kitc: cannot list '$dir'")
        exitProcess(1)
    }
    for (i in 0 until listing.size()) {
        val e = listing.get(i)
        val path = joinPath(dir, e.name)
        if (e.isDirectory) {
            addZipEntries(path, "$prefix${e.name}/", out)
        } else if (e.isFile) {
            val data = readFileBytes(path)
            if (data == null) {
                eprintln("kitc: cannot read '$path'")
                exitProcess(1)
            }
            out.add(ZipEntry("$prefix${e.name}", data))
        }
    }
}

private fun packageCommand(
    runtimePath: String,
    kimgPath: String,
    resourceSpecs: ArrayList<String>,
    zipSpecs: ArrayList<String>,
    precompileFlag: Boolean,
    outPath: String
) {
    if (runtimePath.isEmpty() || kimgPath.isEmpty() || outPath.isEmpty()) {
        eprintln("usage: kitc --package --runtime RUNTIME --kimg IN.kimg [--resource NAME=FILE]... [--resource-zip NAME=DIR]... [--precompile] -o OUT")
        exitProcess(2)
    }
    val runtimeBytes = readFileBytes(runtimePath)
    if (runtimeBytes == null) {
        eprintln("kitc: cannot read runtime '$runtimePath'")
        exitProcess(1)
    }
    val kimgBytes = readFileBytes(kimgPath)
    if (kimgBytes == null) {
        eprintln("kitc: cannot read image '$kimgPath'")
        exitProcess(1)
    }
    val resources = ArrayList<ImgResource>()
    for (spec in resourceSpecs) {
        val (name, file) = splitResource(spec, "--resource NAME=FILE")
        val data = readFileBytes(file)
        if (data == null) {
            eprintln("kitc: cannot read resource '$file'")
            exitProcess(1)
        }
        resources.add(ImgResource(name, data))
    }
    for (spec in zipSpecs) {
        val (name, dir) = splitResource(spec, "--resource-zip NAME=DIR")
        val entries = ArrayList<ZipEntry>()
        addZipEntries(dir, "", entries)
        resources.add(ImgResource(name, writeZip(entries)))
    }

    var finalKimg: ReadOnlyArray<UByte> = kimgBytes
    if (precompileFlag || !resources.isEmpty()) {
        val res = readImage(kimgBytes)
        val img = res.image
        if (img == null) {
            eprintln("$kimgPath: ${res.error!!}")
            exitProcess(1)
        }
        var codeBytes: ReadOnlyArray<UByte>? = null
        if (precompileFlag) {
            val pre = toolPrecompile(kimgBytes)
            if (pre == null) {
                eprintln("kitc: failed to precompile '$kimgPath'")
                exitProcess(1)
            }
            codeBytes = pre
        }
        val resToWrite = if (resources.isEmpty()) readImageResources(kimgBytes) else resources
        finalKimg = encodeImage(img, false, codeBytes, resToWrite)
    }

    val err = writeExecutable(runtimeBytes, finalKimg, outPath)
    if (err != null) {
        eprintln("kitc: $err")
        exitProcess(1)
    }
}

fun dumpKimgCommand(args: Array<String>) {
    var hasC = false
    var hasV = false
    var hasS = false
    var filePath = ""
    var filter = ""
    for (a in args) {
        if (a == "--dump-kimg") {
            continue
        } else if (a == "-c") {
            hasC = true
        } else if (a == "-v") {
            hasV = true
        } else if (a == "-s") {
            hasS = true
        } else if (a.startsWith("-")) {
            eprintln("kit ir inspect: unknown flag '$a'")
            exitProcess(2)
        } else if (a.endsWith(".kimg") && filePath.isEmpty()) {
            filePath = a
        } else if (filePath.isEmpty()) {
            filePath = a
        } else if (filter.isEmpty()) {
            filter = a
        } else {
            eprintln("kit ir inspect: unexpected argument '$a'")
            exitProcess(2)
        }
    }
    if (filePath.isEmpty()) {
        eprintln("usage: kit ir inspect [-c] [-v] [-s] <file.kimg> [NAME]")
        exitProcess(2)
    }
    val bytes = readFileBytes(filePath)
    if (bytes == null) {
        eprintln("kit ir inspect: cannot read '$filePath'")
        exitProcess(1)
    }
    val res = readImage(bytes)
    val img = res.image
    if (img == null) {
        eprintln("$filePath: ${res.error!!}")
        exitProcess(1)
    }
    val opts = if (!hasC && !hasV && !hasS) ImagePrintOptions(true, true, false, filter)
               else ImagePrintOptions(hasC, hasV, hasS, filter)
    print(printImage(img, opts))
}

// Type-checks the parsed sources; prints the diagnostics and exits on errors.
fun checkSources(program: Program, diags: Diagnostics) {
    if (diags.hasErrors() || !checkProgram(program, diags)) {
        eprintln(diags.formatAll())
        exitProcess(1)
    }
}

// The signed IR references of the `@Test` functions that are lowered.
fun testNames(program: Program): ArrayList<String> {
    val names = ArrayList<String>()
    for (fn in program.funs) {
        val decl = fn.decl
        if (decl != null && decl.isTest && !fn.isInstance && program.emits(fn.fileId)) names.add(irFunctionRef(fn))
    }
    return names
}

private fun writeTestList(program: Program, path: String) {
    val sb = StringBuilder()
    for (name in testNames(program)) sb.appendLine(name)
    if (!writeFile(path, sb.toString())) {
        eprintln("kitc: cannot write '$path'")
        exitProcess(1)
    }
}

// Reads, lexes and parses one source file into `program`.
private fun loadFile(path: String, module: Int, diags: Diagnostics, program: Program) {
    val bytes = readFileBytes(path)
    if (bytes == null) {
        eprintln("kitc: cannot read '$path'")
        exitProcess(1)
    }
    addSource(bytes, path, module, diags, program)
}

// Lexes and parses the contents of one source file into `program`.
fun addSource(bytes: ReadOnlyArray<UByte>, path: String, module: Int, diags: Diagnostics, program: Program) {
    val fileId = diags.addFile(path)
    val parsed = parse(lexBytes(bytes, diags, fileId), diags)
    while (program.files.size() < fileId) {
        program.files.add(AstFile())
        program.fileModule.add(0)
        program.fileNames.add("")
    }
    program.files.add(parsed)
    program.fileModule.add(module)
    var slash = path.length
    while (slash > 0 && path.byteAt(slash - 1).toInt() != '/'.code) slash--
    program.fileNames.add(path.substring(slash, path.length))
    program.file.globals.addAll(parsed.globals)
    program.file.classes.addAll(parsed.classes)
    program.file.funs.addAll(parsed.funs)
    program.file.aliases.addAll(parsed.aliases)
    program.file.tuples.addAll(parsed.tuples)
}

private fun splitComma(s: String): ArrayList<String> {
    val out = ArrayList<String>()
    var start = 0
    var j = 0
    while (j <= s.length) {
        if (j == s.length || s.byteAt(j).toInt() == ','.code) {
            if (j > start) out.add(s.substring(start, j))
            start = j + 1
        }
        j++
    }
    return out
}

// Every `--deps` entry names a given module, and dependencies have no cycles.
private fun checkModuleGraph(program: Program) {
    val n = program.moduleNames.size()
    for (m in 0 until n) {
        for (d in program.moduleDeps[m]) {
            val k = program.moduleIndex(d)
            if (k == null) {
                eprintln("kitc: module '${program.moduleNames[m]}' depends on unknown module '$d'")
                exitProcess(2)
            }
        }
    }
    // 0: unvisited, 1: on the current path, 2: done.
    val state = Array<Int>(n)
    for (m in 0 until n) {
        val cycle = findCycle(program, m, state)
        if (!cycle.isEmpty()) {
            eprintln("kitc: module dependency cycle: $cycle")
            exitProcess(2)
        }
    }
}

private fun findCycle(program: Program, m: Int, state: Array<Int>): String {
    if (state[m] == 2) return ""
    if (state[m] == 1) return program.moduleNames[m]
    state[m] = 1
    for (d in program.moduleDeps[m]) {
        val k = program.moduleIndex(d)!!  // every dependency was checked by checkModuleGraph
        val c = findCycle(program, k, state)
        if (!c.isEmpty()) return "${program.moduleNames[m]} -> $c"
    }
    state[m] = 2
    return ""
}
