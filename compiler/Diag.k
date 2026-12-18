// Source locations and diagnostic collection for the self-hosted kit compiler.

// Where a token, node or diagnostic is (syntax/SourceText.k).

import kit.collection.*
import kit.core.*

type SourceLoc = Span

enum class DiagSeverity { Error, Warning }

// A related location.
class DiagNote(val span: Span, val message: String)

class Diagnostic(
    val loc: Span,
    val message: String,
    val severity: DiagSeverity,
    val code: String,               // e.g. `unused-import`, or ""
    val notes: ArrayList<DiagNote>
)

class Diagnostics {
    // By file id: the name, and the contents if they were registered with `addSource`.
    val files: ArrayList<String> = ArrayList<String>()
    val sources: ArrayList<SourceText?> = ArrayList<SourceText?>()
    val errors: ArrayList<Diagnostic> = ArrayList<Diagnostic>()
    val warnings: ArrayList<Diagnostic> = ArrayList<Diagnostic>()
    // (loc, msg) of each entry in `errors` / `warnings`, for the duplicate check.
    private val errorKeys: HashSet<(span: Span, msg: String)> = HashSet<(span: Span, msg: String)>()
    private val warningKeys: HashSet<(span: Span, msg: String)> = HashSet<(span: Span, msg: String)>()

    fun addFile(name: String): Int {
        val id = files.size()
        files.add(name)
        sources.add(null)
        return id
    }

    fun addSource(path: String, bytes: ReadOnlyArray<UByte>): SourceText {
        val src = makeSourceText(files.size(), path, bytes)
        files.add(path)
        sources.add(src)
        return src
    }

    fun sourceOf(fileId: Int): SourceText? = if (fileId in 0..<sources.size()) sources[fileId] else null

    // `LineCol(0, 0)` if the span is in no known source.
    fun lineColOf(span: Span): LineCol {
        val s = sourceOf(span.fileId)
        if (s != null && span.start >= 0) return s.lineCol(span.start)
        return LineCol(0, 0)
    }

    // Passes that look at the same declaration may both find what is wrong
    // with it: each message is kept once per location.
    fun error(loc: Span, msg: String) {
        error(loc, msg, "")
    }

    fun error(loc: Span, msg: String, code: String) {
        error(loc, msg, code, ArrayList<DiagNote>())
    }

    fun error(loc: Span, msg: String, code: String, notes: ArrayList<DiagNote>) {
        if (!errorKeys.add((loc, msg))) return
        errors.add(Diagnostic(loc, msg, DiagSeverity.Error, code, notes))
    }

    fun warning(loc: Span, msg: String, code: String) {
        if (!warningKeys.add((loc, msg))) return
        warnings.add(Diagnostic(loc, msg, DiagSeverity.Warning, code, ArrayList<DiagNote>()))
    }

    // Errors, then warnings.
    fun allDiagnostics(): ArrayList<Diagnostic> {
        val all = ArrayList<Diagnostic>()
        all.addAll(errors)
        all.addAll(warnings)
        return all
    }

    fun hasErrors(): Boolean = !errors.isEmpty()
    // Errors only: passes compare it to tell whether they added one.
    fun count(): Int = errors.size()

    // The errors, one per line.
    fun formatAll(): String {
        val sb = StringBuilder()
        for (i in 0 until errors.size()) {
            if (i > 0) sb.append('\n')
            val d = errors[i]
            val at = lineColOf(d.loc)
            if (d.loc.fileId in 0..<files.size() && at.line > 0) {
                sb.append(files[d.loc.fileId])
                sb.append(":")
                sb.append(at.line)
                sb.append(":")
                sb.append(at.col)
                sb.append(": error: ")
            } else {
                sb.append("error: ")
            }
            sb.append(d.message)
        }
        return sb.toString()
    }
}
