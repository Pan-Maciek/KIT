// Subcommands for the unified `kit` CLI: run, build, test, check, ir (`new` is in New.k). Their
// arguments are declared in RegisterCore.k; these functions take the parsed values.

import driver.*
import kit.collection.*
import kit.console.*
import kit.core.*
import kit.io.*
import kit.json.*

// The version and architecture that `kit version` reports.
val kKitVersion = "0.1.0"
val kKitArch = "x86_64"

private fun parseUnsignedLong(s: String): Long {
    if (s.isEmpty()) return -1L
    var acc = 0L
    for (i in 0..<s.length) {
        val d = s.byteAt(i).toInt() - '0'.code
        if (d !in 0..9) return -1L
        if (acc > (9223372036854775807L - d.toLong()) / 10L) return -1L
        acc = acc * 10L + d.toLong()
    }
    return acc
}

// The value parser of `--heap-size` and `--max-heap`: decimal digits that fit a Long.
fun parseByteCount(s: String): InvalidValue!Long {
    val v = parseUnsignedLong(s)
    if (v < 0L) return InvalidValue(s, "a number of bytes")
    return v
}

// The value parser of `--log`: a comma separated list of gc, jit and all, as the `toolRunImage` flag bits.
fun parseLogSpec(spec: String): InvalidChoice!Int {
    var flags = 0
    var start = 0
    var j = 0
    while (j <= spec.length) {
        if (j == spec.length || spec.byteAt(j).toInt() == ','.code) {
            if (j > start) {
                val tag = spec.substring(start, j)
                if (tag == "gc") flags = flags or 4
                else if (tag == "jit") flags = flags or 8
                else if (tag == "all") flags = flags or 12
                else return InvalidChoice(tag, arrayOf("gc", "jit", "all"))
            }
            start = j + 1
        }
        j++
    }
    return flags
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
fun versionCommand(asJson: Boolean) {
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
    val status = try runLinkedCompiler(source, libs, bytes, request.toJson())
    exitProcess(status)
}

private fun invalidRequest(): Nothing = exitWithError("kit: invalid native project request")

// Private continuation: never rediscover a manifest, recompile sources or relink.
fun resumeNative(path: String, requestPath: String) {
    val text = try? readFileText(requestPath) ?: invalidRequest()
    val value = try? parseJson(text) ?: invalidRequest()
    val req = value.asObject() ?: invalidRequest()
    val op = req.getString("op")
    if (op == "build") {
        val built = try loadSingleKimg(path) catch {
            else -> exitWithError(ex.message)
        }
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
        tests.add(
            TestInfo(
                t.getString("ref") ?: invalidRequest(), t.getString("name") ?: invalidRequest(),
                t.getString("file") ?: invalidRequest(), t.getInt("line") ?: invalidRequest(),
                t.getInt("col") ?: invalidRequest()
            )
        )
    }
    runTests(
        bytes, tests, req.getBool("gcStress") ?: invalidRequest(),
        req.getBool("json") ?: invalidRequest()
    )
}

// `kit run`: runs a function of the inputs. `words` are the positional words before any `--`: the leading
// inputs (all .k files, or all .kimg files, as the first is), then the first word of another kind and every
// later one are arguments of the function, followed by `trailing` (the arguments after `--`). `flags` are the
// `toolRunImage` flag bits (1 gc-stress, 2 gc-stats, 4 gc log, 8 jit log).
fun runCommand(
    words: List<String>, entry: String, withTests: Boolean, flags: Int, heapInit: Long,
    heapMax: Long, trailing: List<String>
) {
    val files = ArrayList<String>()
    val fnArgs = ArrayList<String>()
    for (w in words) {
        if (!fnArgs.isEmpty()) {
            fnArgs.add(w)
        } else if (files.isEmpty()) {
            files.add(w)
        } else if (files[0].endsWith(".k") && w.endsWith(".k") ||
            files[0].endsWith(".kimg") && w.endsWith(".kimg")) {
            files.add(w)
        } else {
            fnArgs.add(w)
        }
    }
    for (w in trailing) fnArgs.add(w)

    useCurrentProject(files)
    if (files.isEmpty()) {
        eprintln("kit run: no inputs and no kit.toml in the current directory")
        exitProcess(2)
    }

    val built = try loadCliInputs(files, withTests, null) catch {
        else -> exitWithError(ex.message)
    }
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
        try linkProject(img, built.bytes, libs, request) catch {
            else -> exitWithError(ex.message)
        }
    }
    val rc = toolRunImage(built.bytes, resolved, fnArgs, heapInit, heapMax, flags, "kit")
    exitProcess(rc)
}

// `kit build`: builds a self-contained executable, a module image (`imageOnly`) or a library bundle.
fun buildCommand(files: ArrayList<String>, outArg: String, imageOnly: Boolean) {
    var out = outArg
    useCurrentProject(files)
    if (files.isEmpty()) {
        eprintln("kit build: no inputs and no kit.toml in the current directory")
        exitProcess(2)
    }
    // A project names its own output; loose inputs need -o.
    val isProject = files.size() == 1 && isProjectPath(files[0])
    if (out.isEmpty() && !isProject) {
        eprintln("kit build: -o OUT is required unless the input is a project")
        exitProcess(2)
    }

    val built = if (isProject) {
        val proj = try loadProjectImage(files[0], false, null, null) catch {
            else -> exitWithError(ex.message)
        }
        if (out.isEmpty()) {
            val suffix =
                if (proj.kind == ModuleKind.Library) ".klib" else if (imageOnly) ".kimg" else ""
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
        try loadCliInputs(files, false, null) catch {
            else -> exitWithError(ex.message)
        }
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
        try linkProject(finalImg, bytes, libs, request) catch {
            else -> exitWithError(ex.message)
        }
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
    val runtime = try readSelfRuntimePrefix() catch {
        else -> exitWithError("kit: ${ex.message}")
    }
    try writeExecutable(runtime, precompiledBytes, out) catch {
        else -> exitWithError("kit: ${ex.message}")
    }
}

// Ends `kit test` with a failure. With `--json` the message becomes the `error` of a JSON object on stdout (the
// shape `--list` or a run reports); otherwise it goes to stderr.
private fun testFailure(asJson: Boolean, listOnly: Boolean, message: String): Nothing {
    if (!asJson) exitWithError(message)
    if (listOnly) {
        println(jsonObject().put("error", message).put("tests", jsonArray()).toJson())
    } else {
        println(
            jsonObject()
                .put("error", message)
                .put("passed", 0)
                .put("failed", 0)
                .put("tests", jsonArray())
                .toJson()
        )
    }
    exitProcess(1)
}

// The lines of a failure's message, each indented under its FAIL line.
private fun printFailureLines(err: String) {
    var pos = 0
    while (pos < err.length) {
        var nl = -1
        for (k in pos..<err.length) {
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
fun testCommand(
    paths: ArrayList<String>, filter: String, gcStress: Boolean, listOnly: Boolean, asJson: Boolean
) {
    if (paths.isEmpty()) paths.add(".")
    if (paths.size() == 1 && isDirectory(paths[0]) && !isProjectPath(paths[0])) {
        testFailure(asJson, listOnly, "kit: no kit.toml in '${paths[0]}'")
    }

    val tests = ArrayList<TestInfo>()
    val built = if (paths.size() == 1 && isProjectPath(paths[0])) {
        val proj = try loadProjectImage(paths[0], true, tests, null) catch {
            else -> testFailure(asJson, listOnly, ex.message)
        }
        CompiledImage(proj.image, proj.bytes, proj.project.root.staticLibs)
    } else {
        for (p in paths) {
            if (!p.endsWith(".k"))
                testFailure(asJson, listOnly, "kit: test takes .k files or one project, not '$p'")
        }
        try compileKFiles(paths, true, tests, null) catch {
            else -> testFailure(asJson, listOnly, ex.message)
        }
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
        val request =
            jsonObject()
                .put("op", "test")
                .put("tests", rows)
                .put("gcStress", gcStress)
                .put("json", asJson)
        try linkProject(built.image, built.bytes, libs, request) catch {
            else -> testFailure(asJson, false, ex.message)
        }
    }
    runTests(built.bytes, selected, gcStress, asJson)
}

private fun testMetadata(t: TestInfo): JsonObject =
    jsonObject().put("name", t.name).put("file", t.file).put("line", t.line).put("col", t.col)

private fun runTests(
    imageBytes: ReadOnlyArray<UByte>, selected: ArrayList<TestInfo>, gcStress: Boolean,
    asJson: Boolean
) {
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
        println(
            jsonObject().put("passed", passed).put("failed", failed).put("tests", results).toJson()
        )
    } else {
        println("$passed passed, $failed failed")
    }
    if (failed != 0) exitProcess(1)
}

// `kit check`: compiles or verifies the inputs. `--json` prints one JSON object instead of the text.
fun checkCommand(files: ArrayList<String>, asModule: Boolean, withTests: Boolean, asJson: Boolean) {
    useCurrentProject(files)
    if (files.isEmpty()) {
        eprintln("kit check: no inputs and no kit.toml in the current directory")
        exitProcess(2)
    }

    if (asJson) exitProcess(checkJson(files, asModule, withTests))

    if (asModule) {
        try loadCliInputs(files, withTests, null) catch {
            else -> exitWithError(ex.message)
        }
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
fun irInspectCommand(
    code: Boolean, verbose: Boolean, summary: Boolean, file: String, filter: String
) {
    val args = ArrayList<String>()
    if (code) args.add("-c")
    if (verbose) args.add("-v")
    if (summary) args.add("-s")
    args.add(file)
    if (!filter.isEmpty()) args.add(filter)
    dumpKimgCommand(Array<String>(args.size()) { idx -> args[idx] })
}
