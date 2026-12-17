// Subcommands for the unified `kit` CLI: run, build, test, check, ir, help (`new` is in New.k).

import driver.*

import kit.collection.*
import kit.core.*
import kit.io.*
import kit.json.*

// The version and architecture that `kit version` reports.
val kKitVersion = "0.1.0"
val kKitArch = "x86_64"

fun kitUsageText(): String = """
    usage:
      kit version [--json]                            print the kit version (also --version, -V)
      kit run   [file...] [--entry NAME] [GC options] [--] [args...]   run a function (default: main)
                GC options: --gc-stress (collect at every allocation; also KIT_GC_STRESS=1),
                --gc-stats (print GC statistics to stderr), --heap-size BYTES, --max-heap BYTES,
                --log gc,jit (log collections and compilations to stderr; also KIT_LOG)
                KIT_JIT_DUMP=fn|* prints the machine code compiled for a function
      kit test  [<file.k...>|project] [--filter TEXT] [--gc-stress] [--list] [--json]
                run the @Test functions of .k files or of a project (default: .)
                --list prints each test as NAME, a tab, then FILE:LINE, without running it
                --json prints one JSON object (the results, or the error) instead of PASS/FAIL lines
      kit check [--module] [--with-tests] [--json] [file...]     compile or verify
                --json prints {"ok": BOOL, "diagnostics": [...]} and nothing else
      kit lsp   [--stdio]                             run the language server over standard input and output
      kit fmt   [--fix] [--check] [--diff] [--stdin | --stdout] [path...]   format .k files in place (default: the project or .)
                --fix applies safe semantic fixes before formatting
                --check prints each file that would change and exits 1 if any; --diff prints unified diffs
                --stdin reads standard input, --stdout prints one file to standard output (no writing)
      kit doc   [--all] [--json] [--path PATH] [QUERY]   show API documentation for a project, package, or symbol
      kit query <symbols|diagnostics|def|refs|callers|impls|type> [TARGET] [--path PATH] [--json]   semantic code queries and diagnostics
      kit refactor <rename|organize-imports|stub-trait> ... [--check] [--diff] [--json]   verified semantic edits
      kit ir inspect [-c] [-v] [-s] <file.kimg> [NAME]   inspect a binary .kimg module
      kit new   app|lib NAME                          create a project in the directory NAME
      kit build [file...] [-o OUT]                      build a self-contained executable OUT
                a project may omit -o: OUT is then NAME, NAME.kimg or NAME.klib in the current
                directory, after the module's name
                --image-only: write just the module image (run it with `kit run OUT.kimg`)
                a library project (kind = "library") builds a .klib bundle OUT instead
      kit compile [kitc flags...]                     low-level compiler interface
                --emit-kir FILE.k... prints the textual IR lowered from the sources
    without inputs, `run`, `build` and `check` use the project in the current directory;
    multiple .k files are compiled together into one module; .kimg files are module images;
    multiple .kimg files are module parts, linked into one program;
    a directory with a kit.toml (or the kit.toml itself) is a project, compiled with its
    path dependencies, which may name .klib bundles (`run`/`check --with-tests` also compile its
    test directories into it).

    """

fun printKitUsage(toStderr: Boolean) {
    if (toStderr) eprint(kitUsageText()) else print(kitUsageText())
}

private fun parseUnsignedLong(s: String): Long {
    if (s.isEmpty()) return -1L
    var acc = 0L
    for (i in 0 until s.length) {
        val d = s.byteAt(i).toInt() - '0'.code
        if (d !in 0..9) return -1L
        if (acc > (9223372036854775807L - d.toLong()) / 10L) return -1L
        acc = acc * 10L + d.toLong()
    }
    return acc
}

// Without inputs, a command works on the project in the current directory.
private fun useCurrentProject(files: ArrayList<String>) {
    if (files.isEmpty() && isProjectPath(".")) files.add(".")
}

fun sliceArgs(args: Array<String>, start: Int): Array<String> {
    val n = if (start < args.size) args.size - start else 0
    return Array<String>(n) { idx -> args[start + idx] }
}

// `kit version [--json]`: the version and architecture of this kit.
fun cmdVersion(args: Array<String>) {
    var asJson = false
    var i = 1
    while (i < args.size) {
        if (args[i] == "--json") {
            asJson = true
        } else {
            eprintln("kit version: unknown argument '${args[i]}'")
            exitProcess(2)
        }
        i++
    }
    if (asJson) {
        println(jsonObject().put("version", kKitVersion).put("arch", kKitArch).toJson())
    } else {
        println("kit $kKitVersion ($kKitArch)")
    }
}

// The parent compiles once. Only the linked child can load the image into a VM.
private fun linkProject(
    image: ImgImage, bytes: ReadOnlyArray<UByte>, libs: ArrayList<String>, request: JsonObject
): CompileError!Unit {
    val source = try nativeBindingSource(image)
    val result = toolLinkProject(source, libs, bytes, request.toJson())
    val status = parseUnsignedLong(result)
    if (status >= 0L) exitProcess(status.toInt())
    return CompileError("kit: $result", null)
}

private fun invalidRequest(): Nothing = exitWithError("kit: invalid native project request")

// Private continuation: never rediscover a manifest, recompile sources or relink.
fun resumeNative(path: String, requestPath: String) {
    val text = try? readFileText(requestPath) ?: invalidRequest()
    val value = try? parseJson(text) ?: invalidRequest()
    val req = value.asObject() ?: invalidRequest()
    val op = req.getString("op")
    if (op == "build") {
        val built = try loadSingleKimg(path) catch { else -> exitWithError(ex.message) }
        packageExecutable(built.image, built.bytes, req.getString("out") ?: invalidRequest())
        return
    }
    val bytes = try? readFileBytes(path) ?: exitWithError("kit: cannot read '$path'")
    if (op == "run") {
        val args = ArrayList<String>()
        val values = req.getArray("args") ?: invalidRequest()
        for (arg in values.items) args.add(arg.asString() ?: invalidRequest())
        val entry = req.getString("entry") ?: invalidRequest()
        val init = req.getLong("heapInit") ?: invalidRequest()
        val max = req.getLong("heapMax") ?: invalidRequest()
        val flags = req.getInt("flags") ?: invalidRequest()
        exitProcess(toolRunImage(bytes, entry, args, init, max, flags, "kit"))
    }
    if (op != "test") invalidRequest()
    val tests = ArrayList<TestInfo>()
    val rows = req.getArray("tests") ?: invalidRequest()
    for (row in rows.items) {
        val t = row.asObject() ?: invalidRequest()
        tests.add(TestInfo(
            t.getString("ref") ?: invalidRequest(), t.getString("name") ?: invalidRequest(),
            t.getString("file") ?: invalidRequest(), t.getInt("line") ?: invalidRequest(),
            t.getInt("col") ?: invalidRequest()
        ))
    }
    runTests(bytes, tests, req.getBool("gcStress") ?: invalidRequest(), req.getBool("json") ?: invalidRequest())
}

fun cmdRun(args: Array<String>) {
    val files = ArrayList<String>()
    var entry = ""
    val fnArgs = ArrayList<String>()
    var withTests = false
    var heapInit = 0L
    var heapMax = 0L
    var flags = 0
    var takingArgs = false

    var i = 1
    while (i < args.size) {
        val a = args[i]
        if (takingArgs) {
            fnArgs.add(a)
            i++
            continue
        }
        if (a == "--") {
            takingArgs = true
            i++
        } else if (a == "--entry" && i + 1 < args.size) {
            entry = args[i + 1]
            i += 2
        } else if (a == "--with-tests" && files.isEmpty()) {
            withTests = true
            i++
        } else if (a == "--gc-stress") {
            flags = flags or 1
            i++
        } else if (a == "--gc-stats") {
            flags = flags or 2
            i++
        } else if ((a == "--log" || a.startsWith("--log=")) && (a != "--log" || i + 1 < args.size)) {
            val spec = if (a == "--log") {
                val s = args[i + 1]
                i += 2
                s
            } else {
                val s = a.substring(6)
                i++
                s
            }
            var start = 0
            var j = 0
            while (j <= spec.length) {
                if (j == spec.length || spec.byteAt(j).toInt() == ','.code) {
                    if (j > start) {
                        val tag = spec.substring(start, j)
                        if (tag == "gc") flags = flags or 4
                        else if (tag == "jit") flags = flags or 8
                        else if (tag == "all") flags = flags or 12
                        else {
                            eprintln("kit: --log: unknown tag '$tag' (tags: gc, jit, all)")
                            exitProcess(2)
                        }
                    }
                    start = j + 1
                }
                j++
            }
        } else if ((a == "--heap-size" || a == "--max-heap") && i + 1 < args.size) {
            val v = parseUnsignedLong(args[i + 1])
            if (v < 0L) {
                eprintln("kit: $a expects a number of bytes")
                exitProcess(2)
            }
            if (a == "--heap-size") heapInit = v else heapMax = v
            i += 2
        } else if (files.isEmpty()) {
            files.add(a)
            i++
        } else if ((files[0].endsWith(".k") && a.endsWith(".k")) ||
                   (files[0].endsWith(".kimg") && a.endsWith(".kimg"))) {
            files.add(a)
            i++
        } else {
            takingArgs = true
            fnArgs.add(a)
            i++
        }
    }

    useCurrentProject(files)
    if (files.isEmpty()) {
        printKitUsage(true)
        exitProcess(2)
    }

    val built = try loadCliInputs(files, withTests, null) catch { else -> exitWithError(ex.message) }
    val img = built.image
    val targetName = if (entry.isEmpty()) imageEntryName(img) else entry
    val resolved = resolveImageEntry(img, targetName)
    if (resolved.isEmpty()) {
        eprintln("kit: no function '$targetName' in ${files[0]}")
        exitProcess(1)
    }

    val libs = built.staticLibs
    if (libs != null && !libs.isEmpty()) {
        val values = jsonArray()
        for (arg in fnArgs) values.add(arg)
        val request = jsonObject().put("op", "run").put("entry", resolved).put("args", values)
        request.put("heapInit", heapInit).put("heapMax", heapMax).put("flags", flags)
        try linkProject(img, built.bytes, libs, request) catch { else -> exitWithError(ex.message) }
    }
    val rc = toolRunImage(built.bytes, resolved, fnArgs, heapInit, heapMax, flags, "kit")
    exitProcess(rc)
}

fun cmdBuild(args: Array<String>) {
    val files = ArrayList<String>()
    var out = ""
    var imageOnly = false

    var i = 1
    while (i < args.size) {
        val a = args[i]
        if (a == "-o" && i + 1 < args.size) {
            out = args[i + 1]
            i += 2
        } else if (a == "--image-only") {
            imageOnly = true
            i++
        } else if (!a.startsWith("-")) {
            files.add(a)
            i++
        } else {
            printKitUsage(true)
            exitProcess(2)
        }
    }

    useCurrentProject(files)
    // A project names its own output; loose inputs need -o.
    val isProject = files.size() == 1 && isProjectPath(files[0])
    if (files.isEmpty() || (out.isEmpty() && !isProject)) {
        printKitUsage(true)
        exitProcess(2)
    }

    val built = if (isProject) {
        val proj = try loadProjectImage(files[0], false, null, null) catch { else -> exitWithError(ex.message) }
        if (out.isEmpty()) {
            val suffix = if (proj.kind == ModuleKind.Library) ".klib" else if (imageOnly) ".kimg" else ""
            out = proj.project.root.name + suffix
        }
        if (proj.kind == ModuleKind.Library) {
            if (imageOnly) {
                eprintln("kit: --image-only does not apply to a library (it builds a .klib bundle)")
                exitProcess(2)
            }
            val bundleBytes = writeBundle(proj.project, proj.rootPartBytes!!)
            val wErr = toolWriteFileAtomic(out, bundleBytes, 420)
            if (wErr != null) {
                eprintln("kit: $wErr")
                exitProcess(1)
            }
            return
        }
        CompiledImage(proj.image, proj.bytes, proj.project.root.staticLibs)
    } else {
        try loadCliInputs(files, false, null) catch { else -> exitWithError(ex.message) }
    }

    val finalImg = built.image

    if (imageOnly) {
        val wErr = toolWriteFileAtomic(out, built.bytes, 420)
        if (wErr != null) {
            eprintln("kit: $wErr")
            exitProcess(1)
        }
        return
    }

    val entryName = imageEntryName(finalImg)
    val entry = resolveImageEntry(finalImg, entryName)
    if (entry.isEmpty()) {
        eprintln("kit: ${files[0]} has no function 'main' (the entry point of an executable)")
        exitProcess(1)
    }

    // Precompile and package exactly the same function indices.
    pruneExecutableFunctions(finalImg, entry)
    val bytes = encodeImage(finalImg)
    val libs = built.staticLibs
    if (libs != null && !libs.isEmpty()) {
        val request = jsonObject().put("op", "build").put("out", out)
        try linkProject(finalImg, bytes, libs, request) catch { else -> exitWithError(ex.message) }
    }
    packageExecutable(finalImg, bytes, out)
}

private fun packageExecutable(finalImg: ImgImage, bytes: ReadOnlyArray<UByte>, out: String) {
    val code = toolPrecompile(bytes)
    if (code == null) {
        eprintln("kit: failed to precompile image")
        exitProcess(1)
    }
    val precompiledBytes = encodeImage(finalImg, false, code)
    val runtime = try readSelfRuntimePrefix() catch { else -> exitWithError("kit: ${ex.message}") }
    try writeExecutable(runtime, precompiledBytes, out) catch { else -> exitWithError("kit: ${ex.message}") }
}

// Ends `kit test` with a failure. With `--json` the message becomes the `error` of a JSON object on stdout (the
// shape `--list` or a run reports); otherwise it goes to stderr.
private fun testFailure(asJson: Boolean, listOnly: Boolean, message: String): Nothing {
    if (!asJson) exitWithError(message)
    if (listOnly) {
        println(jsonObject().put("error", message).put("tests", jsonArray()).toJson())
    } else {
        println(jsonObject().put("error", message).put("passed", 0).put("failed", 0).put("tests", jsonArray()).toJson())
    }
    exitProcess(1)
}

// The lines of a failure's message, each indented under its FAIL line.
private fun printFailureLines(err: String) {
    var pos = 0
    while (pos < err.length) {
        var nl = -1
        for (k in pos until err.length) {
            if (err.byteAt(k).toInt() == '\n'.code) {
                nl = k
                break
            }
        }
        val end = if (nl < 0) err.length else nl
        println("     ${err.substring(pos, end)}")
        pos = end + 1
    }
}

// `kit test`: runs the `@Test` functions of .k files or of a project. `--list` prints them without running;
// `--json` prints one JSON object (the results, or the error) instead of the PASS/FAIL lines.
fun cmdTest(args: Array<String>) {
    val paths = ArrayList<String>()
    var filter = ""
    var gcStress = false
    var listOnly = false
    var asJson = false

    var i = 1
    while (i < args.size) {
        val a = args[i]
        if (a == "--filter" && i + 1 < args.size) {
            filter = args[i + 1]
            i += 2
        } else if (a == "--gc-stress") {
            gcStress = true
            i++
        } else if (a == "--list") {
            listOnly = true
            i++
        } else if (a == "--json") {
            asJson = true
            i++
        } else if (!a.startsWith("-")) {
            paths.add(a)
            i++
        } else {
            printKitUsage(true)
            exitProcess(2)
        }
    }

    if (paths.isEmpty()) paths.add(".")
    if (paths.size() == 1 && isDirectory(paths[0]) && !isProjectPath(paths[0])) {
        testFailure(asJson, listOnly, "kit: no kit.toml in '${paths[0]}'")
    }

    val tests = ArrayList<TestInfo>()
    val built = if (paths.size() == 1 && isProjectPath(paths[0])) {
        val proj = try loadProjectImage(paths[0], true, tests, null) catch { else -> testFailure(asJson, listOnly, ex.message) }
        CompiledImage(proj.image, proj.bytes, proj.project.root.staticLibs)
    } else {
        for (p in paths) {
            if (!p.endsWith(".k")) testFailure(asJson, listOnly, "kit: test takes .k files or one project, not '$p'")
        }
        try compileKFiles(paths, true, tests, null) catch { else -> testFailure(asJson, listOnly, ex.message) }
    }

    val selected = ArrayList<TestInfo>()
    for (t in tests) {
        if (!filter.isEmpty() && filter !in t.name) continue
        selected.add(t)
    }

    if (listOnly) {
        if (asJson) {
            val arr = jsonArray()
            for (t in selected) {
                arr.add(testMetadata(t))
            }
            println(jsonObject().put("tests", arr).toJson())
        } else {
            for (t in selected) println("${t.name}\t${t.file}:${t.line}")
        }
        exitProcess(0)
    }

    val libs = built.staticLibs
    if (libs != null && !libs.isEmpty()) {
        val rows = jsonArray()
        for (t in selected) rows.add(testMetadata(t).put("ref", t.irRef))
        val request = jsonObject().put("op", "test").put("tests", rows).put("gcStress", gcStress).put("json", asJson)
        try linkProject(built.image, built.bytes, libs, request) catch { else -> testFailure(asJson, false, ex.message) }
    }
    runTests(built.bytes, selected, gcStress, asJson)
}

private fun testMetadata(t: TestInfo): JsonObject =
    jsonObject().put("name", t.name).put("file", t.file).put("line", t.line).put("col", t.col)

private fun runTests(imageBytes: ReadOnlyArray<UByte>, selected: ArrayList<TestInfo>, gcStress: Boolean, asJson: Boolean) {
    var passed = 0
    var failed = 0
    val results = jsonArray()
    for (t in selected) {
        val err = toolRunTest(imageBytes, t.irRef, gcStress)
        if (err == null) {
            passed++
        } else {
            failed++
        }
        if (asJson) {
            val obj = testMetadata(t)
            if (err == null) {
                obj.put("status", "pass")
            } else {
                obj.put("status", "fail").put("message", err)
            }
            results.add(obj)
        } else if (err == null) {
            println("PASS ${t.name}")
        } else {
            println("FAIL ${t.name}")
            printFailureLines(err)
        }
    }

    if (passed + failed == 0) testFailure(asJson, false, "kit: no tests found")
    if (asJson) {
        println(jsonObject().put("passed", passed).put("failed", failed).put("tests", results).toJson())
    } else {
        println("$passed passed, $failed failed")
    }
    if (failed != 0) exitProcess(1)
}

// `kit check`: compiles or verifies the inputs. `--json` prints one JSON object instead of the text.
fun cmdCheck(args: Array<String>) {
    var asModule = false
    var withTests = false
    var asJson = false
    val files = ArrayList<String>()

    var i = 1
    while (i < args.size) {
        val a = args[i]
        if (a == "--module") {
            asModule = true
        } else if (a == "--with-tests") {
            withTests = true
        } else if (a == "--json") {
            asJson = true
        } else {
            files.add(a)
        }
        i++
    }

    useCurrentProject(files)
    if (files.isEmpty()) {
        printKitUsage(true)
        exitProcess(2)
    }

    if (asJson) exitProcess(checkJson(files, asModule, withTests))

    if (asModule) {
        try loadCliInputs(files, withTests, null) catch { else -> exitWithError(ex.message) }
        println("${files[0]}: ok")
        return
    }

    var rc = 0
    for (file in files) {
        val single = ArrayList<String>()
        single.add(file)
        try loadCliInputs(single, withTests, null) catch {
            else -> {
                eprintln(ex.message)
                rc = 1
                continue
            }
        }
        println("$file: ok")
    }
    if (rc != 0) exitProcess(rc)
}

// `kit check --json`: one JSON object on stdout with every diagnostic, and nothing on stderr. Returns the status.
private fun checkJson(files: ArrayList<String>, asModule: Boolean, withTests: Boolean): Int {
    val diags = jsonArray()
    var allOk = true
    if (asModule) {
        if (!checkOneJson(files, withTests, diags)) allOk = false
    } else {
        for (file in files) {
            val single = ArrayList<String>()
            single.add(file)
            if (!checkOneJson(single, withTests, diags)) allOk = false
        }
    }
    println(jsonObject().put("ok", allOk).put("diagnostics", diags).toJson())
    return if (allOk) 0 else 1
}

// Checks `paths` as one input, adding its diagnostics to `out`. True when it compiles without errors.
private fun checkOneJson(paths: ArrayList<String>, withTests: Boolean, out: JsonArray): Boolean {
    val warnings = jsonArray()
    try loadCliInputs(paths, withTests, warnings) catch {
        else -> {
            out.addAll(warnings.items)
            appendCompileErrorJson(ex, out)
            return false
        }
    }
    out.addAll(warnings.items)
    return true
}

// `kit ir inspect`: prints what a built image holds.
fun cmdIr(args: Array<String>) {
    if (args.size <= 2 || args[1] != "inspect") {
        printKitUsage(true)
        exitProcess(2)
    }
    dumpKimgCommand(sliceArgs(args, 2))
}

fun cmdHelp(args: Array<String>) {
    printKitUsage(false)
}
