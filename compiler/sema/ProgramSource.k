// The one place a source file is registered into a `Program`, so that its file id, the parallel
// per-file arrays (`files`, `fileModule`, `fileNames`) and `Diagnostics.addSource` stay in step.
// Lives in `sema/` (not `entry/` / `driver`) so the verifier test can compile it with the rest of
// `compiler/` excluding `entry/`, `cli/` and `lsp/`.

import kit.collection.*
import kit.core.*

private fun lastSlash(path: String): Int {
    var i = path.length - 1
    while (i >= 0 && path.byteAt(i).toInt() != '/'.code) i--
    return i
}

// What follows the last '/'.
private fun sourceFileName(path: String): String = path.substring(lastSlash(path) + 1)

// How stack traces name the file at `path`, so that images do not depend on where the sources lie:
// std's from `std/`, a file below one of `roots` (module directories and `--source-root`s) from there,
// else the path as given.
fun sourceDisplayName(path: String, isStd: Boolean, roots: ArrayList<String>): String {
    var cut = 0
    if (isStd) {
        var at = path.indexOf("/std/", 0)
        while (at >= 0) {
            cut = at + 1
            at = path.indexOf("/std/", at + 1)
        }
    } else {
        for (r in roots) {
            val dir = if (r.endsWith("/")) r else "$r/"
            if (dir.length > cut && path.startsWith(dir)) cut = dir.length
        }
    }
    var name = path.substring(cut, path.length)
    while (name.startsWith("./")) name = name.substring(2, name.length)
    var dot = name.indexOf("/./", 0)
    while (dot >= 0) {
        name = name.substring(0, dot) + name.substring(dot + 2, name.length)
        dot = name.indexOf("/./", dot)
    }
    return name
}

// Registers `bytes` (read from `path`) as a file of `module`: adds it to `diags`, lexes and parses it,
// pads `program` up to its file id, and merges its declarations into `program.file`. With `trivia`,
// the file keeps its comments and blank lines, for tools. Returns the file id.
fun addProgramSource(
    program: Program, diags: Diagnostics, path: String, bytes: ReadOnlyArray<UByte>, module: Int,
    trivia: Boolean
): Int {
    val src = diags.addSource(path, bytes)
    val fileId = src.fileId
    val parsed =
        if (trivia) parseSourceWithTrivia(src, diags) else parse(lexSource(src, diags), src, diags)
    parsed.source = src
    parsed.displayName = sourceDisplayName(path, module == 0, program.sourceRoots)
    while (program.files.size() < fileId) {
        program.files.add(AstFile())
        program.fileModule.add(0)
        program.fileNames.add("")
    }
    program.files.add(parsed)
    program.fileModule.add(module)
    program.fileNames.add(sourceFileName(path))
    program.file.globals.addAll(parsed.globals)
    program.file.classes.addAll(parsed.classes)
    program.file.funs.addAll(parsed.funs)
    program.file.aliases.addAll(parsed.aliases)
    program.file.tuples.addAll(parsed.tuples)
    return fileId
}
