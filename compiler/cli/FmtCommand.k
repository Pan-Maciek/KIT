// `kit fmt` (docs/design/tooling.md §3.4): formats .k files in place, or checks, diffs
// or prints them. The formatting itself is compiler/fmt (formatText).

import driver.*

import kit.collection.*
import kit.core.*
import kit.io.*

// A usage error: the message, then exit 2.
private fun fmtUsage(message: String): Nothing {
    eprintln("kit fmt: $message")
    flushStdout()
    exitProcess(2)
}

// A failure while working: the message, then exit 1.
private fun fmtFail(message: String): Nothing {
    eprintln("kit fmt: $message")
    flushStdout()
    exitProcess(1)
}

// Reports a file that could not be read and returns null.
private fun fmtReadError(path: String, message: String): String? {
    eprintln("kit fmt: $path: $message")
    return null
}

// The contents of `path`, or null after reporting why it could not be read.
private fun fmtReadFile(path: String): String? {
    val text = try readFileText(path) catch {
        is NotFound -> return fmtReadError(path, "no such file or directory")
        is PermissionDenied -> return fmtReadError(path, "permission denied")
        is IsDirectory -> return fmtReadError(path, "is a directory")
        is NotDirectory -> return fmtReadError(path, "not a directory")
        is IoFailure -> return fmtReadError(path, ex.message)
        else -> return fmtReadError(path, "stream did not contain valid UTF-8")
    }
    return text
}

// Whether a directory entry is skipped when walking for sources.
private fun fmtSkipsDirectory(name: String): Boolean =
    name == "stage" || name == "target" || name == "node_modules" ||
        name.startsWith(".") || name.startsWith("build")

// Adds every .k file under `dir` to `out`.
private fun collectFmtFiles(dir: String, out: ArrayList<String>) {
    val entries = try listDirectory(dir) catch {
        else -> fmtFail("'$dir': cannot list directory")
    }
    for (i in 0 until entries.size()) {
        val e = entries[i]
        val path = joinPath(dir, e.name)
        if (e.isDirectory) {
            if (!fmtSkipsDirectory(e.name)) collectFmtFiles(path, out)
        } else if (e.isFile && hasExtension(e.name, ".k")) {
            out.add(path)
        }
    }
}

// Adds the sources and tests of the project whose kit.toml is in `dir`.
private fun collectProjectFmtFiles(dir: String, out: ArrayList<String>) {
    val m = try readManifest(dir) catch {
        else -> fmtFail(ex.message)
    }
    for (src in m.sources) {
        val sourceDir = joinPath(dir, src)
        if (!isDirectory(sourceDir)) fmtFail("'$sourceDir': no such file or directory")
        collectFmtFiles(sourceDir, out)
    }
    for (test in m.tests) {
        val testDir = joinPath(dir, test)
        if (isDirectory(testDir)) collectFmtFiles(testDir, out)  // a project may have no tests
    }
}

// Sorts `files` by path (insertion sort: the lists are short) and drops duplicates.
private fun sortedUniqueFiles(files: ArrayList<String>): ArrayList<String> {
    val sorted = ArrayList<String>()
    for (i in 0 until files.size()) {
        val f = files[i]
        var at = sorted.size()
        while (at > 0 && sorted[at - 1].compareTo(f) > 0) at--
        sorted.addAt(at, f)
    }
    val out = ArrayList<String>()
    for (i in 0 until sorted.size()) {
        if (out.isEmpty() || out[out.size() - 1] != sorted[i]) out.add(sorted[i])
    }
    return out
}

// The files named on the command line (or the project in the working directory).
private fun fmtInputFiles(paths: ArrayList<String>): ArrayList<String> {
    val files = ArrayList<String>()
    if (paths.isEmpty()) {
        if (isProjectPath(".")) {
            collectProjectFmtFiles(".", files)
        } else {
            collectFmtFiles(".", files)
        }
        return sortedUniqueFiles(files)
    }
    for (p in paths) {
        if (fileName(p) == "kit.toml" && isFile(p)) {
            val dir = parentPath(p)
            collectProjectFmtFiles(if (dir.isEmpty()) "." else dir, files)
        } else if (isFile(p)) {
            if (!hasExtension(p, ".k")) fmtUsage("'$p' is not a .k file")
            files.add(p)
        } else if (isDirectory(p)) {
            collectFmtFiles(p, files)
        } else {
            fmtFail("'$p': no such file or directory")
        }
    }
    return sortedUniqueFiles(files)
}

// Adds a source with trivia so the autofix engine can preserve comments.
private fun addFmtSource(
    program: Program, diags: Diagnostics, path: String, bytes: ReadOnlyArray<UByte>, module: Int
): Int {
    val source = diags.addSource(path, bytes)
    val parsed = parseSourceWithTrivia(source, diags)
    program.files.add(parsed)
    program.fileModule.add(module)
    program.fileNames.add(fileName(path))
    program.file.globals.addAll(parsed.globals)
    program.file.classes.addAll(parsed.classes)
    program.file.funs.addAll(parsed.funs)
    program.file.aliases.addAll(parsed.aliases)
    program.file.tuples.addAll(parsed.tuples)
    return source.fileId
}

// Load fresh project sources for each target, using the original input bytes for its edit spans.
private fun fmtAutoFix(path: String, original: String): String? {
    // Stdin has no on-disk counterpart. Analyze it as an extra file in the working directory.
    val targetPath = if (path == "<stdin>") null else try? canonicalPath(path) ?: path
    val root = findProjectRoot(targetPath ?: joinPath(try? canonicalPath(".") ?: ".", path))
    val stdTests = bundledStdTestFiles()
    val project =
        if (root == null) null
        else try loadProject(root, stdTests) catch {
            else -> {
                eprintln("kit fmt: $path: ${ex.message}")
                return null
            }
        }

    val program = Program()
    val diags = Diagnostics()
    val stdModule = program.addModule("std", false)
    program.externalModule = stdModule
    val std = bundledStdFiles()
    for (f in std) addFmtSource(program, diags, f.filename, f.source, stdModule)
    program.numStdlibFiles = std.size()

    val bytes = original.toByteArray()
    var fileId: Int? = null
    val mainModule = if (project == null) {
        val tests = program.addModule(testModule, true)
        for (f in stdTests) addFmtSource(program, diags, f.filename, f.source, tests)
        program.addModule("app", false)
    } else {
        for (spec in project.specs) {
            val id = program.addModule(spec.name, true)
            program.moduleDeps[id].addAll(spec.deps)
        }
        for (f in project.files) {
            val module = program.moduleIndex(f.module)!!
            val canonical =
                if (targetPath == null || f.module == testModule) null
                else try? canonicalPath(f.filename) ?: f.filename
            if (canonical != null && canonical == targetPath) {
                if (fileId == null) fileId = addFmtSource(program, diags, path, bytes, module)
            } else {
                addFmtSource(program, diags, f.filename, f.source, module)
            }
        }
        program.moduleIndex(project.root.name)!!
    }
    val id = fileId ?: addFmtSource(program, diags, path, bytes, mainModule)
    val index = analyzeProgram(program, diags)
    val edits = index.safeAutoFixes(id)
    return if (edits.isEmpty()) original else applySpanEdits(original, edits, id)
}

private fun fmtInputText(path: String, original: String, fix: Boolean): String? {
    val diags = Diagnostics()
    val formatted = formatText(path, original, diags)
    if (formatted == null) {
        eprintln(diags.formatAll())
        return null
    }
    if (!fix) return formatted

    val fixed = fmtAutoFix(path, original) ?: return null
    if (fixed == original) return formatted
    val fixDiags = Diagnostics()
    val result = formatText(path, fixed, fixDiags)
    if (result == null) eprintln(fixDiags.formatAll())
    return result
}

// `kit fmt [--fix] [--check] [--diff] [--stdin | --stdout] [paths...]`.
fun cmdFmt(args: Array<String>) {
    var check = false
    var diff = false
    var stdin = false
    var stdout = false
    var fix = false
    val paths = ArrayList<String>()
    var i = 1
    while (i < args.size) {
        val a = args[i]
        if (a == "--check") {
            check = true
        } else if (a == "--diff") {
            diff = true
        } else if (a == "--stdin") {
            stdin = true
        } else if (a == "--stdout") {
            stdout = true
        } else if (a == "--fix") {
            fix = true
        } else if (a.startsWith("-")) {
            eprintln("kit fmt: unknown flag '$a'")
            printKitUsage(true)
            exitProcess(2)
        } else {
            paths.add(a)
        }
        i++
    }

    if (stdin && stdout) fmtUsage("--stdin and --stdout cannot be combined")
    if (stdin && !paths.isEmpty()) fmtUsage("--stdin takes no file arguments")
    if (stdout && (check || diff)) fmtUsage("--stdout cannot be combined with --check or --diff")
    if (stdout) {
        if (paths.size() != 1) fmtUsage("--stdout takes exactly one .k file")
        val p = paths[0]
        if (!isFile(p) || !hasExtension(p, ".k")) fmtUsage("--stdout takes exactly one .k file, not '$p'")
    }

    if (stdin) {
        fmtStdin(check, diff, fix)
        flushStdout()
        return
    }

    val files = fmtInputFiles(paths)
    var hadError = false
    var changedCount = 0
    for (path in files) {
        val original = fmtReadFile(path)
        if (original == null) {
            hadError = true
            continue
        }
        val formatted = fmtInputText(path, original, fix)
        if (formatted == null) {
            hadError = true
            continue
        }
        if (formatted == original) {
            if (stdout) print(formatted)
            continue
        }
        changedCount++
        if (stdout) {
            print(formatted)
        } else if (diff) {
            print(unifiedDiff(path, original, formatted))
        } else if (check) {
            println(path)
        } else {
            val err = toolWriteFileAtomic(path, formatted.toByteArray(), 420)
            if (err != null) {
                eprintln("kit fmt: $path: $err")
                hadError = true
            }
        }
    }
    flushStdout()
    if (hadError || (check && changedCount > 0)) exitProcess(1)
}

// `kit fmt --stdin`: formats standard input to standard output (with --check or --diff, reports only).
private fun fmtStdin(check: Boolean, diff: Boolean, fix: Boolean) {
    val original = try readStdinText() catch {
        is IoFailure -> fmtFail("<stdin>: ${ex.message}")
        else -> fmtFail("<stdin>: stream did not contain valid UTF-8")
    }
    val formatted = fmtInputText("<stdin>", original, fix)
    if (formatted == null) {
        flushStdout()
        exitProcess(1)
    }
    if (formatted == original) {
        if (!check && !diff) print(formatted)
        return
    }
    if (diff) {
        print(unifiedDiff("<stdin>", original, formatted))
    } else if (check) {
        println("<stdin>")
    } else {
        print(formatted)
    }
    if (check) {
        flushStdout()
        exitProcess(1)
    }
}
