// Subcommands for the unified `kit` CLI: run, build, test, check, fmt, javap, ir, help.

import driver.*

fun kitUsageText(): String =
    "usage:\n" +
    "  kit run   [file...] [--entry NAME] [GC options] [--] [args...]   run a function (default: main)\n" +
    "            GC options: --gc-stress (collect at every allocation; also KIT_GC_STRESS=1),\n" +
    "            --gc-stats (print GC statistics to stderr), --heap-size BYTES, --max-heap BYTES,\n" +
    "            --log gc,jit (log collections and compilations to stderr; also KIT_LOG)\n" +
    "            KIT_JIT_DUMP=fn|* prints the machine code compiled for a function\n" +
    "  kit test  [<file.k...>|project] [--filter TEXT] [--gc-stress]\n" +
    "            run the @Test functions of .k files or of a project (default: .)\n" +
    "  kit check [--module] [file...]                  compile or verify\n" +
    "  kit fmt   [--image-info] <file.kimg> [NAME]     inspect a binary .kimg module\n" +
    "  kit javap [-c] [-v] [-s] <file.kimg> [NAME]     inspect a binary .kimg module\n" +
    "  kit ir    <file.k>...                           print the IR lowered from .k source(s)\n" +
    "  kit build [file...] [-o OUT]                      build a self-contained executable OUT\n" +
    "            a project may omit -o: OUT is then NAME, NAME.kimg or NAME.klib in the current\n" +
    "            directory, after the module's name\n" +
    "            --image-only: write just the module image (run it with `kit run OUT.kimg`)\n" +
    "            a library project (kind = \"library\") builds a .klib bundle OUT instead\n" +
    "  kit compile [kitc flags...]                     low-level compiler interface\n" +
    "without inputs, `run`, `build` and `check` use the project in the current directory;\n" +
    "multiple .k files are compiled together into one module; .kimg files are module images;\n" +
    "multiple .kimg files are module parts, linked into one program;\n" +
    "a directory with a kit.toml (or the kit.toml itself) is a project, compiled with its\n" +
    "path dependencies, which may name .klib bundles (`run`/`check --with-tests` also compile its\n" +
    "test directories into it).\n"

fun printKitUsage(toStderr: Boolean) {
    if (toStderr) eprint(kitUsageText()) else print(kitUsageText())
}

private fun parseUnsignedLong(s: String): Long {
    if (s.isEmpty()) return -1L
    var acc = 0L
    for (i in 0 until s.length) {
        val d = s.byteAt(i).toInt() - '0'.code
        if (d < 0 || d > 9) return -1L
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

    val res = loadCliInputs(files, withTests)
    if (res.error != null) {
        eprintln(res.error!!)
        exitProcess(1)
    }
    val img = res.image!!
    val targetName = if (entry.isEmpty()) imageEntryName(img) else entry
    val resolved = resolveImageEntry(img, targetName)
    if (resolved.isEmpty()) {
        eprintln("kit: no function '$targetName' in ${files[0]}")
        exitProcess(1)
    }

    val rc = toolRunImage(res.bytes!!, resolved, fnArgs, heapInit, heapMax, flags, "kit")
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

    var img: ImgImage? = null
    var imgBytes: ReadOnlyArray<UByte>? = null

    if (isProject) {
        val proj = loadProjectImage(files[0], false, null)
        if (proj.error != null) {
            eprintln(proj.error!!)
            exitProcess(1)
        }
        if (out.isEmpty()) {
            val suffix = if (proj.kind == "library") ".klib" else if (imageOnly) ".kimg" else ""
            out = proj.project!!.root.name + suffix
        }
        if (proj.kind == "library") {
            if (imageOnly) {
                eprintln("kit: --image-only does not apply to a library (it builds a .klib bundle)")
                exitProcess(2)
            }
            val bundleBytes = writeBundle(proj.project!!, proj.rootPartBytes!!)
            val wErr = toolWriteFileAtomic(out, bundleBytes, 420)
            if (wErr != null) {
                eprintln("kit: $wErr")
                exitProcess(1)
            }
            return
        }
        img = proj.image
        imgBytes = proj.bytes
    } else {
        val res = loadCliInputs(files, false)
        if (res.error != null) {
            eprintln(res.error!!)
            exitProcess(1)
        }
        img = res.image
        imgBytes = res.bytes
    }

    val finalImg = img!!
    val finalImgBytes = imgBytes!!

    if (imageOnly) {
        val wErr = toolWriteFileAtomic(out, finalImgBytes, 420)
        if (wErr != null) {
            eprintln("kit: $wErr")
            exitProcess(1)
        }
        return
    }

    val entryName = imageEntryName(finalImg)
    if (resolveImageEntry(finalImg, entryName).isEmpty()) {
        eprintln("kit: ${files[0]} has no function 'main' (the entry point of an executable)")
        exitProcess(1)
    }

    val code = toolPrecompile(finalImgBytes)
    if (code == null) {
        eprintln("kit: failed to precompile image")
        exitProcess(1)
    }
    val precompiledBytes = encodeImage(finalImg, false, code)
    val rtRes = readSelfRuntimePrefix()
    if (rtRes.error != null) {
        eprintln("kit: ${rtRes.error!!}")
        exitProcess(1)
    }
    val wErr = writeExecutable(rtRes.bytes!!, precompiledBytes, out)
    if (wErr != null) {
        eprintln("kit: $wErr")
        exitProcess(1)
    }
}

fun cmdTest(args: Array<String>) {
    val paths = ArrayList<String>()
    var filter = ""
    var gcStress = false

    var i = 1
    while (i < args.size) {
        val a = args[i]
        if (a == "--filter" && i + 1 < args.size) {
            filter = args[i + 1]
            i += 2
        } else if (a == "--gc-stress") {
            gcStress = true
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
        eprintln("kit: no kit.toml in '${paths[0]}'")
        exitProcess(1)
    }

    val tests = ArrayList<String>()
    var kimgBytes: ReadOnlyArray<UByte>? = null

    if (paths.size() == 1 && isProjectPath(paths[0])) {
        val proj = loadProjectImage(paths[0], true, tests)
        if (proj.error != null) {
            eprintln(proj.error!!)
            exitProcess(1)
        }
        kimgBytes = proj.bytes
    } else {
        for (p in paths) {
            if (!p.endsWith(".k")) {
                eprintln("kit: test takes .k files or one project, not '$p'")
                exitProcess(1)
            }
        }
        val res = compileKFiles(paths, true, tests)
        if (res.error != null) {
            eprintln(res.error!!)
            exitProcess(1)
        }
        kimgBytes = res.bytes
    }

    val imageBytes = kimgBytes!!
    var passed = 0
    var failed = 0

    for (test in tests) {
        var name = test
        if (name.startsWith("[")) {
            val close = name.indexOf(']')
            if (close >= 0) name = name.substring(close + 1)
        }
        val sigStart = name.indexOf('[')
        if (sigStart >= 0) name = name.substring(0, sigStart)
        if (!filter.isEmpty() && !name.contains(filter)) continue

        val err = toolRunTest(imageBytes, test, gcStress)
        if (err == null) {
            println("PASS $name")
            passed++
        } else {
            println("FAIL $name")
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
            failed++
        }
    }

    if (passed + failed == 0) {
        eprintln("kit: no tests found")
        exitProcess(1)
    }
    println("$passed passed, $failed failed")
    if (failed != 0) exitProcess(1)
}

fun cmdCheck(args: Array<String>) {
    var asModule = false
    var withTests = false
    val files = ArrayList<String>()

    var i = 1
    while (i < args.size) {
        val a = args[i]
        if (a == "--module") {
            asModule = true
        } else if (a == "--with-tests") {
            withTests = true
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

    if (asModule) {
        val res = loadCliInputs(files, withTests)
        if (res.error != null) {
            eprintln(res.error!!)
            exitProcess(1)
        }
        println("${files[0]}: ok")
        return
    }

    var rc = 0
    for (file in files) {
        val single = ArrayList<String>()
        single.add(file)
        val res = loadCliInputs(single, withTests)
        if (res.error != null) {
            eprintln(res.error!!)
            rc = 1
        } else {
            println("$file: ok")
        }
    }
    if (rc != 0) exitProcess(rc)
}

fun cmdFmt(args: Array<String>) {
    if (args.size <= 1) {
        printKitUsage(true)
        exitProcess(2)
    }
    val start = if (args[1] == "--image-info") 2 else 1
    dumpKimgCommand(sliceArgs(args, start))
}

fun cmdJavap(args: Array<String>) {
    dumpKimgCommand(sliceArgs(args, 1))
}

fun cmdIr(args: Array<String>) {
    if (args.size <= 1) {
        printKitUsage(true)
        exitProcess(2)
    }
    val paths = ArrayList<String>()
    for (i in 1 until args.size) {
        val p = args[i]
        if (!p.endsWith(".k")) {
            eprintln("kit: ir takes .k files, not '$p'")
            exitProcess(2)
        }
        paths.add(p)
    }
    val res = compileKFilesToIr(paths)
    if (res.error != null) {
        eprintln(res.error!!)
        exitProcess(1)
    }
    print(res.text!!)
}

fun cmdHelp(args: Array<String>) {
    printKitUsage(false)
}
