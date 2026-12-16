// `kit new`: a project from a template. Each directory under templates/ is
// bundled as `templates/KIND.zip` (cmake/build_kit.cmake); its files are copied
// with `{{name}}` and `{{package}}` replaced.

import driver.*

import kit.core.*
import kit.io.*

// `text` with every `from` replaced by `to`.
private fun substitute(text: String, from: String, to: String): String {
    val out = StringBuilder()
    var start = 0
    while (true) {
        val at = text.indexOf(from, start)
        if (at < 0) break
        out.append(text.substring(start, at))
        out.append(to)
        start = at + from.length
    }
    out.append(text.substring(start))
    return out.toString()
}

// A module name as a package name: '-' is not allowed there.
private fun packageName(name: String): String {
    val out = StringBuilder()
    for (i in 0 until name.length) {
        val c = name.byteAt(i)
        if (c.toInt() == '-'.code) out.append('_') else out.appendByte(c)
    }
    return out.toString()
}

private fun newError(message: String): Nothing {
    eprintln("kit: $message")
    exitProcess(1)
}

fun cmdNew(args: Array<String>) {
    if (args.size != 3 || (args[1] != "app" && args[1] != "lib")) {
        printKitUsage(true)
        exitProcess(2)
    }
    val kind = args[1]
    val name = args[2]
    if (!validModuleName(name))
        newError("invalid module name '$name' (letters, digits, '_' and '-'; not 'std' or 'app')")
    if (isFile(name) || isDirectory(name)) newError("'$name' already exists")

    val zip = bundledTemplate(kind) ?: newError("the bundled '$kind' template is missing")
    val entries = try readZip(zip) catch { else -> newError("the bundled '$kind' template: ${ex.message}") }
    val pkg = packageName(name)
    for (i in 0 until entries.size()) {
        val e = entries[i]
        val raw = try stringFromBytes(e.data, e.data.size) catch { else -> newError("template file '${e.name}' is not UTF-8") }
        val text = substitute(substitute(raw, "{{name}}", name), "{{package}}", pkg)
        val path = joinPath(name, e.name)
        if (!toolMakeDirectories(parentPath(path))) newError("cannot create directory '${parentPath(path)}'")
        try writeFile(path, text) catch { else -> newError("cannot write '$path'") }
    }
    println("created ${if (kind == "app") "app" else "library"} '$name' in $name/")
}
