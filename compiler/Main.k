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

    for (sp in stdPaths) {
        val text = readFileText(sp)
        if (text == null) {
            eprintln("kitc: cannot read '" + sp + "'")
            exitProcess(1)
        }
        val fid = diags.addFile(sp)
        val toks = lex(text, diags, fid)
        val parsed = parse(toks, diags)
        for (g in parsed.globals) program.file.globals.add(g)
        for (c in parsed.classes) program.file.classes.add(c)
        for (f in parsed.funs) program.file.funs.add(f)
    }
    program.numStdlibFiles = stdPaths.size()

    for (p in srcPaths) {
        val bytes = readFileBytes(p)
        if (bytes == null) {
            eprintln("kitc: cannot read '" + p + "'")
            exitProcess(1)
        }
        val fid = diags.addFile(p)
        val toks = lexBytes(bytes, diags, fid)
        val parsed = parse(toks, diags)
        for (g in parsed.globals) program.file.globals.add(g)
        for (c in parsed.classes) program.file.classes.add(c)
        for (f in parsed.funs) program.file.funs.add(f)
    }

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
