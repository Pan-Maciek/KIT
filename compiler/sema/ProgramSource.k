// The one place a source file is registered into a `Program`, so that its file id, the parallel
// per-file arrays (`files`, `fileModule`, `fileNames`) and `Diagnostics.addSource` stay in step.

import driver.*
import kit.core.*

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
    program.fileNames.add(fileName(path))
    program.file.globals.addAll(parsed.globals)
    program.file.classes.addAll(parsed.classes)
    program.file.funs.addAll(parsed.funs)
    program.file.aliases.addAll(parsed.aliases)
    program.file.tuples.addAll(parsed.tuples)
    return fileId
}
