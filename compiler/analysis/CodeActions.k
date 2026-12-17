import kit.collection.*
import kit.core.*

class CodeActionItem(
    val title: String, val kind: String, val isPreferred: Boolean, val isSafeAutoFix: Boolean,
    val edits: ArrayList<SpanEdit>
)

internal class AnalysisFix(val diagnostic: Span, val title: String, val edit: SpanEdit)
internal class TraitStub(val name: Span, val range: Span, val brace: Span, val traitName: String,
                         val members: ArrayList<String>)

internal fun analysisFix(file: AnalysisFile, diags: Diagnostics, span: Span, code: String, title: String, edit: SpanEdit) {
    diags.warning(span, title, code)
    file.fixes.add(AnalysisFix(span, title, edit))
}

private fun lineAfter(src: SourceText, offset: Int): Int {
    val line = src.lineCol(offset).line
    return if (line == src.lineCount()) src.bytes.size else src.lineStartOffset(line + 1)
}

private fun blank(src: SourceText, start: Int, end: Int): Boolean {
    for (i in start until end) if (src.bytes[i].toInt() > 32) return false
    return true
}

private fun importRemoval(src: SourceText, span: Span): Span {
    val start = src.lineStartOffset(src.lineCol(span.start).line)
    val end = lineAfter(src, span.end())
    var stop = span.end()
    if (stop < end && src.bytes[stop].toInt() == 59) stop++
    if (blank(src, start, span.start) && blank(src, stop, end)) return Span(src.fileId, start, end - start)
    return Span(src.fileId, span.start, stop - span.start)
}

internal fun analysisUnused(index: AnalysisIndex, diags: Diagnostics, locals: ArrayList<Span>, stdCount: Int) {
    val used = HashSet<Int>()
    val names = HashSet<(file: Int, name: String)>()
    val packages = HashSet<(file: Int, pkg: String)>()
    val known = HashSet<String>()
    val underscored = HashMap<String, ArrayList<DefSite>>()
    for (d in index.defs) {
        if (d.name.startsWith("_")) {
            var peers = underscored[d.name]
            if (peers == null) {
                peers = ArrayList<DefSite>()
                underscored[d.name] = peers
            }
            peers.add(d)
        }
        if (isAnalysisTop(d.kind)) {
            known.add(d.qualifiedName)
            known.add(d.containerName)
        }
    }
    for (r in index.refs) {
        if (r.span.fileId < stdCount) continue
        used.add(r.symId)
        val d = index.defById(r.symId) ?: continue
        if (!isAnalysisTop(d.kind)) continue
        val id = r.span.fileId
        val file = index.files[id] ?: continue
        var inImport = false
        for (imp in file.imports) if (r.span.start in imp.span.start..<imp.span.end()) inImport = true
        if (inImport) continue
        names.add((id, d.qualifiedName))
        packages.add((id, d.containerName))
    }
    for (loc in locals) {
        val d = index.atLocation(loc) ?: continue
        if (d.id in used) continue
        val file = index.files[d.fileId] ?: continue
        val title = "Prefix unused variable '${d.name}' with '_'"
        var collision = false
        val peers = underscored["_${d.name}"]
        if (peers != null) for (other in peers) if (renameCollision(index, d, other)) collision = true
        for (imp in file.imports) if (imp.alias == "_${d.name}") collision = true
        if (collision) diags.warning(loc, title, "unused-variable")
        else analysisFix(file, diags, loc, "unused-variable", title,
            SpanEdit(d.fileId, Span(d.fileId, loc.start, 0), "_"))
    }
    for (id in index.files.keys()) {
        if (id < stdCount) continue
        val file = index.files[id] ?: continue
        val src = index.sources[id] ?: continue
        for (imp in file.imports) {
            if (imp.path !in known || (if (imp.star) (id, imp.path) in packages else (id, imp.path) in names)) continue
            val removal = importRemoval(src, imp.span)
            val text = src.textOf(imp.span.start, imp.span.end())
            if (text.contains("/*") || text.contains("//")) continue
            analysisFix(file, diags, imp.span, "unused-import", "Remove unused import '${imp.path}'",
                SpanEdit(id, removal, ""))
        }
    }
}

internal fun analysisAutoFixes(index: AnalysisIndex, fileId: Int): ArrayList<SpanEdit> {
    val result = ArrayList<SpanEdit>()
    val file = index.files[fileId] ?: return result
    val items = ArrayList<SpanEdit>()
    for (fix in file.fixes) items.add(fix.edit)
    sourceOrder(items, { e -> e.span })
    var end = 0
    for (e in items) {
        if (e.span.start < end) continue
        result.add(e)
        end = if (e.span.len == 0) e.span.start + 1 else e.span.end()
    }
    return result
}

internal fun traitMemberStub(t: ClassSym, fn: FunSym): String {
    val decl = fn.decl ?: return ""
    if (decl.isAccessor) {
        val name = fn.name.substring(4)
        val p = t.propsByName[name] ?: return ""
        val type = p.type ?: return ""
        val kind = if (p.isVal) "val" else "var"
        return "$kind $name: ${type.name()} = panic(\"TODO\")"
    }
    val params = ArrayList<String>()
    for (v in fn.params) params.add("${v.name}: ${v.type.name()}")
    val parts = ArrayList<String>()
    for (p in fn.ownTypeParams) {
        val bound = p.bound
        val suffix = if (bound != null) ": ${bound.name()}" else if (p.emptyDefault) " = {}" else ""
        parts.add((if (p.isError) "error " else "") + p.name + suffix)
    }
    val generic = if (parts.isEmpty()) "" else "<${joinToString(parts, ", ")}> "
    val type = fn.ret?.name() ?: "Unit"
    val sig = fn.errorSig()
    val errors = if (sig == null) "" else (sig.declared?.name() ?: "") + "!"
    val op = if (decl.isOperator) "operator " else ""
    val name = if (fn.name == "__equals") "equals" else fn.name
    return "override ${op}fun $generic$name(${joinToString(params, ", ")}): $errors$type { panic(\"TODO\") }"
}

private fun stubEdit(src: SourceText, stub: TraitStub): SpanEdit {
    val body = joinToString(stub.members, "\n\n    ")
    val end = if (stub.brace.isValid()) stub.brace.start else stub.range.end()
    val prefix = if (!stub.brace.isValid()) " {\n" else if (src.lineCol(end).col == 1) "" else "\n"
    val suffix = if (stub.brace.isValid()) "\n" else "\n}"
    return SpanEdit(src.fileId, Span(src.fileId, end, 0), prefix + "    " + body + suffix)
}

private fun action(title: String, edit: SpanEdit, preferred: Boolean, safe: Boolean): CodeActionItem {
    val edits = ArrayList<SpanEdit>()
    edits.add(edit)
    return CodeActionItem(title, "quickfix", preferred, safe, edits)
}

private fun organize(file: AnalysisFile, src: SourceText): CodeActionItem? {
    if (file.imports.isEmpty()) return null
    val first = file.imports[0].span
    val last = file.imports.last().span
    val stop = lineAfter(src, last.end())
    // Keep trailing comments attached to their import. Never include a same-line declaration.
    var at = last.end()
    while (at < stop && src.bytes[at].toInt() <= 32) at++
    val end = if (at == stop || src.textOf(at, stop).startsWith("//")) stop else last.end()
    val range = Span(src.fileId, first.start, end - first.start)
    val raw = src.textOf(first.start, end)
    val removals = ArrayList<SpanEdit>()
    for (fix in file.fixes) {
        val s = fix.diagnostic
        if (s.start < first.start || s.end() > last.end() || !fix.edit.newText.isEmpty()) continue
        removals.add(SpanEdit(src.fileId, Span(src.fileId, s.start - first.start, s.len), ""))
    }
    // Reuse the formatter's ordering, deduplication and comment attachment rules.
    val remaining = applySpanEdits(raw, removals, src.fileId)
    var text = formatText(src.path, remaining, Diagnostics()) ?: return null
    if (text == "\n") text = ""
    if (!raw.endsWith("\n") && text.endsWith("\n")) text = text.substring(0, text.length - 1)
    val edits = ArrayList<SpanEdit>()
    edits.add(SpanEdit(src.fileId, range, text))
    return CodeActionItem("Organize imports", "source.organizeImports", false, false, edits)
}

internal fun analysisImportEdit(src: SourceText, file: AnalysisFile, path: String): SpanEdit {
    val after = if (file.imports.isEmpty()) file.packageLoc else file.imports.last().span
    val at = if (after.isValid()) lineAfter(src, after.end()) else 0
    val prefix = if (at > 0 && src.bytes[at - 1].toInt() != 10) "\n" else ""
    return SpanEdit(src.fileId, Span(src.fileId, at, 0), "${prefix}import $path\n")
}

private fun unresolved(message: String): String {
    for (prefix in arrayOf("unresolved reference '", "unresolved type '", "unresolved supertype '")) {
        if (message.startsWith(prefix) && message.endsWith("'") && message.length > prefix.length + 1)
            return message.substring(prefix.length, message.length - 1)
    }
    return ""
}

// Diagnostics normally point at the first token of the call. For diagnostics inside
// an argument list, use the innermost open call at that position.
private fun callAt(file: AnalysisFile, src: SourceText, offset: Int): CallSite? {
    for (call in file.calls.values()) if (offset == call.start.start || offset == call.name.start) return call
    val stack = ArrayList<Int>()
    for (t in lexSource(src, Diagnostics())) {
        if (t.loc.start > offset) break
        if (t.kind == Tk.LParen || t.kind == Tk.LBrace) stack.add(t.loc.start)
        if ((t.kind == Tk.RParen || t.kind == Tk.RBrace) && t.loc.start < offset && !stack.isEmpty()) stack.pop()
    }
    while (!stack.isEmpty()) {
        val call = file.calls[stack.pop()]
        if (call != null) return call
    }
    return null
}

internal fun analysisActions(index: AnalysisIndex, fileId: Int, start: Int, end: Int,
                             diags: Diagnostics): ArrayList<CodeActionItem> {
    val out = ArrayList<CodeActionItem>()
    val src = index.sources[fileId] ?: return out
    val file = index.files[fileId] ?: return out
    for (fix in file.fixes) if (fix.diagnostic.start <= end && fix.diagnostic.end() >= start)
        out.add(action(fix.title, fix.edit, true, true))
    val offered = HashSet<String>()
    for (d in diags.errors) {
        val loc = d.loc
        if (loc.fileId != fileId || loc.start > end || loc.end() < start) continue
        val msg = d.message
        val name = unresolved(msg)
        if (!name.isEmpty()) for (def in index.defs) {
            if (def.name != name || !isAnalysisTop(def.kind) || def.containerName.isEmpty() ||
                def.containerName == file.pkg || !analysisAccessible(index, def, fileId, "") ||
                def.nameSpan in index.internalNames || !analysisVisibleName(file, def).isEmpty()) continue
            if (offered.add(def.qualifiedName)) out.add(action("Import ${def.qualifiedName}",
                analysisImportEdit(src, file, def.qualifiedName), false, false))
        }
        if (msg.contains("fallible") || msg.contains("must be handled") || msg.contains("cannot return error") ||
            msg.contains("can fail; handle the error")) {
            val call = callAt(file, src, loc.start) ?: continue
            val at = call.start.start
            if (!offered.add("try $at")) continue
            for (word in arrayOf("try", "try?", "try!")) out.add(action("Add '$word'",
                SpanEdit(fileId, Span(fileId, at, 0), "$word "), word == "try", false))
        }
        if (msg.contains("does not implement") || msg.contains("missing")) for (stub in file.stubs) {
            if (loc.start != stub.name.start || !offered.add("stub ${loc.start} ${stub.traitName}")) continue
            out.add(action("Implement missing members of ${stub.traitName}", stubEdit(src, stub), true, false))
        }
    }
    val imports = organize(file, src)
    if (imports != null) out.add(imports)
    return out
}
