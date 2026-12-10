// Entry point of the self-hosted kit compiler (`kitc`).
//
// Usage:
//   kitc [--std STD.k]... SOURCE.k... -o OUT.kir
//   kitc [--std STD.k]... SOURCE.k...            (prints .kir to stdout)

fun main(args: Array<String>) {
    val stdPaths = ArrayList<String>()
    val srcPaths = ArrayList<String>()
    var outPath = ""
    var i = 0
    while (i < args.size) {
        val a = args[i]
        if (a == "--std" && i + 1 < args.size) {
            stdPaths.add(args[i + 1])
            i += 2
        } else if (a == "-o" && i + 1 < args.size) {
            outPath = args[i + 1]
            i += 2
        } else if (a == "-h" || a == "--help") {
            println("usage: kitc [--std STD.k]... SOURCE.k... [-o OUT.kir]")
            return
        } else {
            srcPaths.add(a)
            i++
        }
    }
    if (srcPaths.isEmpty()) {
        eprintln("kitc: no input files")
        exitProcess(2)
    }

    val diags = Diagnostics()
    val program = Program()

    for (sp in stdPaths) loadFile(sp, diags, program)
    program.numStdlibFiles = stdPaths.size()
    for (p in srcPaths) loadFile(p, diags, program)

    if (diags.hasErrors()) {
        eprintln(diags.formatAll())
        exitProcess(1)
    }
    if (!checkProgram(program, diags)) {
        eprintln(diags.formatAll())
        exitProcess(1)
    }

    val mod = lowerProgram(program)
    val irText = mod.printToString()
    if (outPath.isEmpty()) {
        print(irText)
    } else {
        if (!writeFileText(outPath, irText)) {
            eprintln("kitc: cannot write '" + outPath + "'")
            exitProcess(1)
        }
    }
}

// Reads, lexes and parses one source file into `program`.
private fun loadFile(path: String, diags: Diagnostics, program: Program) {
    val bytes = readFileBytes(path)
    if (bytes == null) {
        eprintln("kitc: cannot read '" + path + "'")
        exitProcess(1)
    }
    val fileId = diags.addFile(path)
    val parsed = parse(lexBytes(bytes, diags, fileId), diags)
    while (program.files.size() < fileId) program.files.add(AstFile())
    program.files.add(parsed)
    program.file.globals.addAll(parsed.globals)
    program.file.classes.addAll(parsed.classes)
    program.file.funs.addAll(parsed.funs)
}
