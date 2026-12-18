// `kit query` and `kit refactor` (docs/design/tooling.md §5.2): semantic search and safe semantic
// edits from the command line, over the same AnalysisIndex and span edits as `kit lsp`.
//
// The commands only load a workspace into a SemanticSnapshot and print an outcome. The work is
// done by queryExecute and the refactor* functions, which tests call on in-memory programs.

import driver.*

import kit.collection.*
import kit.core.*
import kit.io.*
import kit.json.*

// ---------------------------------------------------------------------------------------------
// Snapshots

// A checked program with its analysis. `diags` holds every source, indexed by file id.
class SemanticSnapshot(val program: Program, val diags: Diagnostics, val index: AnalysisIndex)

fun semanticSnapshotOf(program: Program, diags: Diagnostics): SemanticSnapshot =
    SemanticSnapshot(program, diags, analyzeProgram(program, diags))

// Whether `fileId` is one of the user's sources: neither std nor the bundled assertion library.
fun semanticIsUserFile(program: Program, fileId: Int): Boolean {
    if (fileId < program.numStdlibFiles || fileId >= program.files.size()) return false
    val module = program.moduleOf(fileId)
    return module !in 0..<program.moduleNames.size() || program.moduleNames[module] != testModule
}

fun semanticSourceText(src: SourceText): String = src.textOf(0, src.bytes.size)

// Like addSource, retaining the trivia used for documentation and formatting.
private fun semAddSource(
    program: Program, diags: Diagnostics, path: String, bytes: ReadOnlyArray<UByte>, module: Int
): Int = addProgramSource(program, diags, path, bytes, module, true)

// A copy of a snapshot's program with some files replaced, parsed and checked again.
// `parseErrors` counts the syntax errors of each replaced file.
private class SemRebuild(val program: Program, val diags: Diagnostics, val parseErrors: HashMap<Int, Int>)

private fun semRebuild(base: SemanticSnapshot, overrides: HashMap<Int, String>): SemRebuild {
    val old = base.program
    val program = Program()
    val diags = Diagnostics()
    for (m in 0..<old.moduleNames.size()) {
        val id = program.addModule(old.moduleNames[m], old.moduleRestricted[m])
        program.moduleDeps[id].addAll(old.moduleDeps[m])
        program.moduleVersions[id] = old.moduleVersions[m]
    }
    program.externalModule = old.externalModule
    program.emitModule = old.emitModule
    program.numStdlibFiles = old.numStdlibFiles
    val parseErrors = HashMap<Int, Int>()
    for (id in 0..<old.files.size()) {
        val module = old.moduleOf(id)
        val src = base.diags.sourceOf(id)
        if (src == null) {
            val name = if (id < old.fileNames.size()) old.fileNames[id] else ""
            diags.addFile(name)
            program.files.add(AstFile())
            program.fileModule.add(module)
            program.fileNames.add(name)
            continue
        }
        val text = overrides[id]
        if (text == null) {
            semAddSource(program, diags, src.path, src.bytes, module)
        } else {
            val before = diags.errors.size()
            semAddSource(program, diags, src.path, text.toByteArray(), module)
            parseErrors[id] = diags.errors.size() - before
        }
    }
    checkProgram(program, diags)
    return SemRebuild(program, diags, parseErrors)
}

private fun semParseErrors(path: String, text: String): Int {
    val diags = Diagnostics()
    parseSourceWithTrivia(diags.addSource(path, text.toByteArray()), diags)
    return diags.errors.size()
}

private fun semFormatError(diags: Diagnostics, d: Diagnostic): String {
    val at = diags.lineColOf(d.loc)
    return "  ${qryPath(diags, d.loc.fileId)}:${at.line}:${at.col}: error: ${d.message}"
}

// The errors of `after` that `before` does not have (by file and message), at most ten.
private fun semNewErrors(before: Diagnostics, after: Diagnostics): String {
    val known = HashMap<String, Int>()
    for (d in before.errors) {
        val key = "${qryPath(before, d.loc.fileId)}: ${d.message}"
        known[key] = (known[key] ?: 0) + 1
    }
    val lines = ArrayList<String>()
    for (d in after.errors) {
        val key = "${qryPath(after, d.loc.fileId)}: ${d.message}"
        val left = known[key] ?: 0
        if (left > 0) {
            known[key] = left - 1
            continue
        }
        if (lines.size() < 10) lines.add(semFormatError(after, d))
    }
    return joinToString(lines, "\n")
}

private fun semErrorsIn(diags: Diagnostics, fileId: Int): String {
    val lines = ArrayList<String>()
    for (d in diags.errors) if (d.loc.fileId == fileId && lines.size() < 10) lines.add(semFormatError(diags, d))
    return joinToString(lines, "\n")
}

// ---------------------------------------------------------------------------------------------
// Files and targets

private class SemFileMatch(val fileId: Int, val error: String)

private fun semStripDot(path: String): String {
    var p = path
    while (p.startsWith("./")) p = p.substring(2)
    return p
}

// File ids with the user's sources first, so that they win over bundled ones.
private fun semFileOrder(snap: SemanticSnapshot): ArrayList<Int> {
    val order = ArrayList<Int>()
    val n = snap.diags.sources.size()
    for (id in 0..<n) if (semanticIsUserFile(snap.program, id)) order.add(id)
    for (id in 0..<n) if (!semanticIsUserFile(snap.program, id)) order.add(id)
    return order
}

// By exact path, then by canonical path, then by a unique path suffix.
private fun semFindFile(snap: SemanticSnapshot, path: String): SemFileMatch {
    val diags = snap.diags
    val want = semStripDot(path)
    val order = semFileOrder(snap)
    for (id in order) {
        val src = diags.sourceOf(id) ?: continue
        if (semStripDot(src.path) == want) return SemFileMatch(id, "")
    }
    val canonical = try? canonicalPath(path)
    if (canonical != null) for (id in order) {
        val src = diags.sourceOf(id) ?: continue
        val other = try? canonicalPath(src.path) ?: continue
        if (other == canonical) return SemFileMatch(id, "")
    }
    val matches = ArrayList<Int>()
    for (id in order) {
        val src = diags.sourceOf(id) ?: continue
        if (semStripDot(src.path).endsWith("/$want")) matches.add(id)
    }
    if (matches.size() == 1) return SemFileMatch(matches[0], "")
    if (matches.isEmpty()) return SemFileMatch(-1, "'$path' is not a source of the loaded workspace")
    val names = ArrayList<String>()
    for (id in matches) names.add("  " + qryPath(diags, id))
    return SemFileMatch(-1, "'$path' matches several sources:\n" + joinToString(names, "\n"))
}

// A resolved FILE:LINE:COL or symbol name. `def` is the symbol there (null if a position has none);
// `error` is not empty if the target could not be resolved.
class QueryTarget(val fileId: Int, val offset: Int, val def: DefSite?, val isPosition: Boolean, val error: String)

private fun qryTargetError(message: String): QueryTarget = QueryTarget(-1, 0, null, false, message)

private class QryPosition(val file: String, val line: Int, val col: Int)

// A decimal number of at most nine digits, or -1.
private fun qryDigits(s: String): Int {
    if (s.isEmpty() || s.length > 9) return -1
    var n = 0
    for (i in 0..<s.length) {
        val d = s.byteAt(i).toInt() - '0'.code
        if (d !in 0..9) return -1
        n = n * 10 + d
    }
    return n
}

private fun qryLastColon(s: String, end: Int): Int {
    var i = end - 1
    while (i >= 0 && s.byteAt(i).toInt() != ':'.code) i--
    return i
}

// FILE:LINE:COL, read from the right so that the file name may contain colons.
private fun qryParsePosition(target: String): QryPosition? {
    val last = qryLastColon(target, target.length)
    if (last <= 0) return null
    val col = qryDigits(target.substring(last + 1))
    val prev = qryLastColon(target, last)
    if (col < 0 || prev <= 0) return null
    val line = qryDigits(target.substring(prev + 1, last))
    if (line < 0) return null
    return QryPosition(target.substring(0, prev), line, col)
}

// The file of a FILE:LINE:COL target, or "" for a symbol name.
fun queryTargetFile(target: String): String = qryParsePosition(target)?.file ?: ""

private fun qryResolvePosition(snap: SemanticSnapshot, pos: QryPosition): QueryTarget {
    val match = semFindFile(snap, pos.file)
    if (!match.error.isEmpty()) return qryTargetError(match.error)
    val src = snap.diags.sourceOf(match.fileId) ?: return qryTargetError("'${pos.file}' has no source text")
    if (pos.line < 1 || pos.line > src.lineCount())
        return qryTargetError("line ${pos.line} is out of range: ${src.path} has ${src.lineCount()} lines")
    if (pos.col < 1) return qryTargetError("columns start at 1, not ${pos.col}")
    val start = src.lineStartOffset(pos.line)
    var end = if (pos.line < src.lineCount()) src.lineStartOffset(pos.line + 1) - 1 else src.bytes.size
    if (end > start && src.bytes[end - 1].toInt() == 13) end--
    if (pos.col - 1 > end - start)
        return qryTargetError("column ${pos.col} is past the end of line ${pos.line} of ${src.path} " +
            "(${end - start + 1} columns)")
    val offset = start + pos.col - 1
    return QueryTarget(match.fileId, offset, snap.index.definitionAt(match.fileId, offset), true, "")
}

private fun qrySymbolMatches(index: AnalysisIndex, name: String): ArrayList<DefSite> {
    val out = ArrayList<DefSite>()
    for (d in index.defs) if (!isAnalysisLocal(d.kind) && d.qualifiedName == name) out.add(d)
    if (!out.isEmpty()) return out
    val dot = lastDot(name)
    if (dot > 0) {
        val container = name.substring(0, dot)
        val member = name.substring(dot + 1)
        for (d in index.defs) {
            if (isAnalysisLocal(d.kind) || d.name != member) continue
            if (d.containerName == container || d.containerName.endsWith(".$container")) out.add(d)
        }
        return out
    }
    for (d in index.defs) if (!isAnalysisLocal(d.kind) && d.name == name) out.add(d)
    return out
}

private fun qryResolveSymbol(snap: SemanticSnapshot, name: String): QueryTarget {
    val all = qrySymbolMatches(snap.index, name)
    if (all.isEmpty()) return qryTargetError("no symbol named '$name'")
    // The user's own declarations shadow std's for an unqualified lookup.
    val user = ArrayList<DefSite>()
    for (d in all) if (semanticIsUserFile(snap.program, d.fileId)) user.add(d)
    val found = if (user.isEmpty()) all else user
    if (found.size() == 1) {
        val d = found[0]
        return QueryTarget(d.fileId, d.nameSpan.start, d, false, "")
    }
    qrySortDefs(found)
    val rows = ArrayList<ArrayList<String>>()
    for (d in found) rows.add(qryDefRow(snap, d))
    return qryTargetError("'$name' is ambiguous; use a qualified name or FILE:LINE:COL:\n" +
        qryIndent(qryTrimEnd(qryTable(rows)), "  "))
}

// Resolves FILE:LINE:COL (1-based) or a symbol: `Name`, `pkg.Name`, `Type.member`, `pkg.Type.member`.
fun queryResolveTarget(snap: SemanticSnapshot, target: String): QueryTarget {
    if (target.isEmpty()) return qryTargetError("missing target")
    val pos = qryParsePosition(target)
    if (pos != null) return qryResolvePosition(snap, pos)
    return qryResolveSymbol(snap, target)
}

// The target's symbol, or an error naming the target.
private fun qrySymbolOf(target: QueryTarget, text: String): QueryTarget =
    if (!target.error.isEmpty() || target.def != null) target else qryTargetError("no symbol at $text")

// ---------------------------------------------------------------------------------------------
// Presentation

fun queryKindName(k: AnalysisSymKind): String = when (k) {
    AnalysisSymKind.Class -> "class"
    AnalysisSymKind.Object -> "object"
    AnalysisSymKind.Trait -> "trait"
    AnalysisSymKind.Struct -> "struct"
    AnalysisSymKind.Enum -> "enum"
    AnalysisSymKind.EnumMember -> "enumMember"
    AnalysisSymKind.ErrorObject -> "errorObject"
    AnalysisSymKind.ErrorClass -> "errorClass"
    AnalysisSymKind.ErrorSet -> "errorSet"
    AnalysisSymKind.TypeAlias -> "typeAlias"
    AnalysisSymKind.Function -> "function"
    AnalysisSymKind.Method -> "method"
    AnalysisSymKind.ConstructorFun -> "constructor"
    AnalysisSymKind.Property -> "property"
    AnalysisSymKind.Global -> "global"
    AnalysisSymKind.Parameter -> "parameter"
    AnalysisSymKind.Local -> "local"
    AnalysisSymKind.TypeParam -> "typeParameter"
}

private fun qryVisibility(index: AnalysisIndex, d: DefSite): String =
    if (isAnalysisLocal(d.kind)) "local"
    else if (d.nameSpan in index.privateNames) "private"
    else if (d.nameSpan in index.protectedNames) "protected"
    else if (d.nameSpan in index.internalNames) "internal"
    else "public"

private fun qryPath(diags: Diagnostics, fileId: Int): String {
    val src = diags.sourceOf(fileId)
    if (src != null) return src.path
    return if (fileId in 0..<diags.files.size()) diags.files[fileId] else "<unknown>"
}

private fun qryWhere(diags: Diagnostics, span: Span): String {
    val at = diags.lineColOf(span)
    return "${qryPath(diags, span.fileId)}:${at.line}:${at.col}"
}

private fun qryPutLocation(obj: JsonObject, diags: Diagnostics, span: Span): JsonObject {
    val start = diags.lineColOf(span)
    val end = diags.lineColOf(Span(span.fileId, span.end(), 0))
    return obj.put("file", qryPath(diags, span.fileId)).put("line", start.line).put("col", start.col)
        .put("endLine", end.line).put("endCol", end.col)
}

private fun qryTrim(s: String): String {
    var a = 0
    var b = s.length
    while (a < b && s.byteAt(a).toInt() <= 32) a++
    while (b > a && s.byteAt(b - 1).toInt() <= 32) b--
    return s.substring(a, b)
}

private fun qryTrimEnd(s: String): String {
    var b = s.length
    while (b > 0 && s.byteAt(b - 1).toInt() <= 32) b--
    return s.substring(0, b)
}

// The source line of `span`, without surrounding whitespace.
private fun qryLineText(diags: Diagnostics, span: Span): String {
    val src = diags.sourceOf(span.fileId) ?: return ""
    return qryTrim(src.lineText(src.lineCol(span.start).line - 1))
}

private fun qryIndent(text: String, prefix: String): String {
    val sb = StringBuilder()
    var start = 0
    for (i in 0..text.length) {
        if (i < text.length && text.byteAt(i).toInt() != 10) continue
        if (i > start) sb.append(prefix).append(text.substring(start, i))
        if (i < text.length) sb.append("\n")
        start = i + 1
    }
    return sb.toString()
}

// Rows of cells as aligned columns (the last column is not padded), one line per row.
private fun qryTable(rows: ArrayList<ArrayList<String>>): String {
    val widths = ArrayList<Int>()
    for (row in rows) for (i in 0..<row.size() - 1) {
        while (widths.size() <= i) widths.add(0)
        if (row[i].length > widths[i]) widths[i] = row[i].length
    }
    val sb = StringBuilder()
    for (row in rows) {
        val line = StringBuilder()
        for (i in 0..<row.size()) {
            val cell = row[i]
            line.append(cell)
            if (i + 1 < row.size()) {
                var pad = widths[i] - cell.length + 2
                while (pad > 0) {
                    line.append(" ")
                    pad--
                }
            }
        }
        sb.append(qryTrimEnd(line.toString())).append("\n")
    }
    return sb.toString()
}

private fun qryDisplayName(d: DefSite): String = if (d.isStdlib) "${d.qualifiedName} [std]" else d.qualifiedName

// KIND  qualifiedName  file:line:col  signature
private fun qryDefRow(snap: SemanticSnapshot, d: DefSite): ArrayList<String> {
    val row = ArrayList<String>()
    row.add(queryKindName(d.kind))
    row.add(qryDisplayName(d))
    row.add(qryWhere(snap.diags, d.nameSpan))
    row.add(d.signature)
    return row
}

fun queryDefinitionJson(snap: SemanticSnapshot, d: DefSite): JsonObject {
    val obj = jsonObject().put("name", d.name).put("qualifiedName", d.qualifiedName)
        .put("kind", queryKindName(d.kind)).put("signature", d.signature).put("type", d.typeText)
        .put("errorSet", d.errorSetText).put("doc", d.docComment)
    qryPutLocation(obj, snap.diags, d.nameSpan)
    return obj.put("container", d.containerName).put("visibility", qryVisibility(snap.index, d))
        .put("stdlib", d.isStdlib)
}

// A stable merge sort.
private fun <T> qrySort(items: ArrayList<T>, less: (T, T) -> Boolean) {
    var width = 1
    val tmp = ArrayList<T>()
    val n = items.size()
    while (width < n) {
        tmp.clear()
        var start = 0
        while (start < n) {
            val mid = if (start + width < n) start + width else n
            val end = if (mid + width < n) mid + width else n
            var i = start
            var j = mid
            while (i < mid && j < end) {
                if (less(items[j], items[i])) {
                    tmp.add(items[j])
                    j++
                } else {
                    tmp.add(items[i])
                    i++
                }
            }
            while (i < mid) {
                tmp.add(items[i])
                i++
            }
            while (j < end) {
                tmp.add(items[j])
                j++
            }
            start = end
        }
        for (k in 0..<n) items[k] = tmp[k]
        width *= 2
    }
}

private fun qrySpanLess(a: Span, b: Span): Boolean =
    a.fileId < b.fileId || (a.fileId == b.fileId && (a.start < b.start || (a.start == b.start && a.len < b.len)))

private fun qrySortDefs(defs: ArrayList<DefSite>) {
    qrySort(defs, { a, b -> qrySpanLess(a.nameSpan, b.nameSpan) })
}

// ---------------------------------------------------------------------------------------------
// Queries

// One `kit query`: the subcommand (symbols, def, refs, callers, impls or type) and its target.
// For `symbols`, the target is a name filter, and `file` (with an empty filter) asks for the
// outline of that file.
class QueryRequest(val subcommand: String, val target: String) {
    var file = ""
    var showAll = false
    var includeDecl = false
    var asJson = false
}

// `output` is what to print on stdout (the JSON document with `asJson`, even for an error);
// `error` is the message when `ok` is false.
class QueryOutcome(val ok: Boolean, val exitCode: Int, val output: String, val error: String)

fun queryIsSubcommand(name: String): Boolean =
    name == "symbols" || name == "diagnostics" || name == "def" || name == "refs" ||
        name == "callers" || name == "impls" || name == "type"

fun queryExecute(snap: SemanticSnapshot, req: QueryRequest): QueryOutcome {
    val sub = req.subcommand
    if (sub == "symbols") return qrySymbols(snap, req)
    if (sub == "diagnostics") return qryDiagnostics(snap, req)
    if (!queryIsSubcommand(sub)) return qryError(req, "unknown query '$sub'")
    val target = queryResolveTarget(snap, req.target)
    if (!target.error.isEmpty()) return qryError(req, target.error)
    if (sub == "type") return qryType(snap, req, target)
    val resolved = qrySymbolOf(target, req.target)
    val def = resolved.def ?: return qryError(req, resolved.error)
    return when (sub) {
        "def" -> qryDefinition(snap, req, def)
        "refs" -> qryReferences(snap, req, def)
        "callers" -> qryCallers(snap, req, def)
        else -> qryImplementations(snap, req, target, def)
    }
}

// queryExecute with the options spelled out.
fun queryRun(snap: SemanticSnapshot, subcommand: String, target: String, showAll: Boolean,
             includeDecl: Boolean, asJson: Boolean): QueryOutcome {
    val req = QueryRequest(subcommand, target)
    req.showAll = showAll
    req.includeDecl = includeDecl
    req.asJson = asJson
    return queryExecute(snap, req)
}

private fun qryError(req: QueryRequest, message: String): QueryOutcome {
    val out = if (!req.asJson) ""
              else jsonObject().put("ok", false).put("subcommand", req.subcommand).put("error", message).toJson() + "\n"
    return QueryOutcome(false, 1, out, message)
}

private fun qryEnvelope(req: QueryRequest): JsonObject = jsonObject().put("ok", true).put("subcommand", req.subcommand)

private fun qryOk(req: QueryRequest, json: JsonObject, text: String): QueryOutcome =
    QueryOutcome(true, 0, if (req.asJson) json.toJson() + "\n" else text, "")

private fun qryOutline(snap: SemanticSnapshot, s: DocSymbol, depth: Int, out: JsonArray,
                       rows: ArrayList<ArrayList<String>>) {
    val d = snap.index.atLocation(s.selectionRange)
    val obj = if (d != null) queryDefinitionJson(snap, d)
              else qryPutLocation(jsonObject().put("name", s.name).put("qualifiedName", s.name)
                  .put("kind", queryKindName(s.kind)).put("signature", s.detail), snap.diags, s.selectionRange)
    val row = ArrayList<String>()
    val indent = StringBuilder()
    for (i in 0..<depth) indent.append("  ")
    row.add(indent.toString() + queryKindName(s.kind))
    row.add(s.name)
    row.add(qryWhere(snap.diags, s.selectionRange))
    row.add(s.detail)
    rows.add(row)
    val children = jsonArray()
    for (c in s.children) qryOutline(snap, c, depth + 1, children, rows)
    out.add(obj.put("children", children))
}

private fun qrySymbols(snap: SemanticSnapshot, req: QueryRequest): QueryOutcome {
    val json = qryEnvelope(req)
    val rows = ArrayList<ArrayList<String>>()
    val array = jsonArray()
    if (!req.file.isEmpty() && req.target.isEmpty()) {
        val match = semFindFile(snap, req.file)
        if (!match.error.isEmpty()) return qryError(req, match.error)
        for (s in snap.index.documentSymbols(match.fileId)) qryOutline(snap, s, 0, array, rows)
        json.put("file", qryPath(snap.diags, match.fileId)).put("symbols", array)
        return qryOk(req, json, qryTable(rows))
    }
    val defs = ArrayList<DefSite>()
    if (req.showAll) {
        val q = analysisLower(req.target)
        for (d in snap.index.defs) if (q.isEmpty() || analysisLower(d.name).contains(q)) defs.add(d)
    } else {
        for (d in snap.index.workspaceSymbols(req.target)) if (semanticIsUserFile(snap.program, d.fileId)) defs.add(d)
    }
    qrySortDefs(defs)
    for (d in defs) {
        array.add(queryDefinitionJson(snap, d))
        rows.add(qryDefRow(snap, d))
    }
    json.put("symbols", array)
    return qryOk(req, json, qryTable(rows))
}

private fun qryDefinition(snap: SemanticSnapshot, req: QueryRequest, d: DefSite): QueryOutcome {
    val text = StringBuilder()
    text.append("${qryWhere(snap.diags, d.nameSpan)}: ${queryKindName(d.kind)} ${qryDisplayName(d)}\n")
    text.append("  ${d.signature}\n")
    if (!d.docComment.isEmpty()) text.append(qryIndent(d.docComment, "  ")).append("\n")
    return qryOk(req, qryEnvelope(req).put("definition", queryDefinitionJson(snap, d)), text.toString())
}

private fun qryReferences(snap: SemanticSnapshot, req: QueryRequest, d: DefSite): QueryOutcome {
    val writes = HashSet<Span>()
    for (r in snap.index.refs) if (r.symId == d.id && r.isWrite) writes.add(r.span)
    val seen = HashSet<Span>()
    val spans = ArrayList<Span>()
    for (s in snap.index.referencesOf(d.id, req.includeDecl)) if (seen.add(s)) spans.add(s)
    qrySort(spans, { a, b -> qrySpanLess(a, b) })
    val array = jsonArray()
    val rows = ArrayList<ArrayList<String>>()
    for (s in spans) {
        val isDecl = s == d.nameSpan && s.fileId == d.fileId
        val isWrite = !isDecl && s in writes
        val line = qryLineText(snap.diags, s)
        array.add(qryPutLocation(jsonObject(), snap.diags, s).put("isWrite", isWrite).put("isDecl", isDecl)
            .put("text", line))
        val row = ArrayList<String>()
        row.add(qryWhere(snap.diags, s))
        row.add(if (isDecl) "decl" else if (isWrite) "write" else "read")
        row.add(line)
        rows.add(row)
    }
    val json = qryEnvelope(req).put("symbol", queryDefinitionJson(snap, d)).put("references", array)
    return qryOk(req, json, qryTable(rows))
}

private fun qryCallers(snap: SemanticSnapshot, req: QueryRequest, d: DefSite): QueryOutcome {
    val sites = ArrayList<Span>()
    val seen = HashSet<Span>()
    for (r in snap.index.refs) {
        if (r.symId != d.id || analysisInImport(snap.index, r.span) || !seen.add(r.span)) continue
        sites.add(r.span)
    }
    qrySort(sites, { a, b -> qrySpanLess(a, b) })
    val callables = HashMap<Int, ArrayList<DefSite>>()
    for (s in sites) if (s.fileId !in callables) callables[s.fileId] = ArrayList<DefSite>()
    for (c in snap.index.defs) {
        if (!analysisIsCaller(c.kind)) continue
        val list = callables[c.fileId] ?: continue
        list.add(c)
    }
    val array = jsonArray()
    val rows = ArrayList<ArrayList<String>>()
    for (s in sites) {
        val caller = analysisEnclosing(callables[s.fileId] ?: ArrayList<DefSite>(), s)
        val at = snap.diags.lineColOf(s)
        val line = qryLineText(snap.diags, s)
        val name = caller?.qualifiedName ?: "<top-level>"
        val kind = if (caller == null) "top-level" else queryKindName(caller.kind)
        val obj = jsonObject().put("callerName", name).put("callerKind", kind)
            .put("callerSignature", caller?.signature ?: "")
        if (caller != null) {
            val callerAt = snap.diags.lineColOf(caller.nameSpan)
            obj.put("callerFile", qryPath(snap.diags, caller.fileId)).put("callerLine", callerAt.line)
                .put("callerCol", callerAt.col)
        } else obj.put("callerFile", qryPath(snap.diags, s.fileId)).put("callerLine", 0).put("callerCol", 0)
        array.add(obj.put("file", qryPath(snap.diags, s.fileId)).put("line", at.line).put("col", at.col)
            .put("text", line))
        val row = ArrayList<String>()
        row.add(qryWhere(snap.diags, s))
        row.add(kind)
        row.add(name)
        row.add(line)
        rows.add(row)
    }
    val json = qryEnvelope(req).put("symbol", queryDefinitionJson(snap, d)).put("callers", array)
    return qryOk(req, json, qryTable(rows))
}

private fun qryImplementations(snap: SemanticSnapshot, req: QueryRequest, target: QueryTarget,
                               d: DefSite): QueryOutcome {
    val found = if (target.isPosition) snap.index.implementationsAt(target.fileId, target.offset)
                else snap.index.implementationsAt(d.fileId, d.nameSpan.start)
    val impls = ArrayList<DefSite>()
    val seen = HashSet<Int>()
    for (impl in found) if (seen.add(impl.id)) impls.add(impl)
    qrySortDefs(impls)
    val array = jsonArray()
    val rows = ArrayList<ArrayList<String>>()
    for (impl in impls) {
        array.add(queryDefinitionJson(snap, impl))
        rows.add(qryDefRow(snap, impl))
    }
    val json = qryEnvelope(req).put("symbol", queryDefinitionJson(snap, d)).put("implementations", array)
    return qryOk(req, json, qryTable(rows))
}

// Diagnostics of the workspace's own sources, sorted by file and position, without editing.
private fun qryDiagnostics(snap: SemanticSnapshot, req: QueryRequest): QueryOutcome {
    val found = ArrayList<Diagnostic>()
    for (d in snap.diags.allDiagnostics())
        if (semanticIsUserFile(snap.program, d.loc.fileId)) found.add(d)
    qrySort(found, { a, b ->
        a.loc.fileId < b.loc.fileId ||
        (a.loc.fileId == b.loc.fileId && (a.loc.start < b.loc.start ||
            (a.loc.start == b.loc.start && a.loc.len < b.loc.len)))
    })
    val text = StringBuilder()
    val array = jsonArray()
    var errors = 0
    for (d in found) {
        val isError = d.severity == DiagSeverity.Error
        if (isError) errors++
        array.add(diagnosticToJson(snap.diags, d))
        val at = snap.diags.lineColOf(d.loc)
        text.append(qryPath(snap.diags, d.loc.fileId)).append(":").append(at.line).append(":").append(at.col)
            .append(": ").append(if (isError) "error" else "warning").append(": ").append(d.message)
        if (!d.code.isEmpty()) text.append(" [").append(d.code).append("]")
        text.append("\n")
    }
    val json = jsonObject().put("ok", errors == 0).put("subcommand", req.subcommand).put("diagnostics", array)
    return QueryOutcome(true, if (errors > 0) 1 else 0,
        if (req.asJson) json.toJson() + "\n" else text.toString(), "")
}

private fun qryType(snap: SemanticSnapshot, req: QueryRequest, target: QueryTarget): QueryOutcome {
    val d = target.def
    val fileId = if (target.isPosition || d == null) target.fileId else d.fileId
    val offset = if (target.isPosition || d == null) target.offset else d.nameSpan.start
    val hover = snap.index.hoverAt(fileId, offset)
    val typeDef = snap.index.typeDefinitionAt(fileId, offset)
    if (hover == null && typeDef == null) return qryError(req, "no type information at ${req.target}")
    val signature = hover?.signature ?: d?.signature ?: ""
    val errors = hover?.errorSetText ?: d?.errorSetText ?: ""
    val doc = hover?.docComment ?: d?.docComment ?: ""
    val type = if (d != null && !d.typeText.isEmpty()) d.typeText else signature
    val obj = jsonObject().put("signature", signature).put("type", type).put("errorSet", errors).put("doc", doc)
    qryPutLocation(obj, snap.diags, hover?.span ?: Span(fileId, offset, 0))
    val text = StringBuilder()
    text.append("signature: $signature\n")
    if (type != signature) text.append("type:      $type\n")
    if (!errors.isEmpty()) text.append("errors:    $errors\n")
    if (typeDef != null) {
        obj.put("typeDefinition", jsonObject().put("name", typeDef.name).put("qualifiedName", typeDef.qualifiedName)
            .put("kind", queryKindName(typeDef.kind)).put("file", qryPath(snap.diags, typeDef.fileId))
            .put("line", snap.diags.lineColOf(typeDef.nameSpan).line)
            .put("col", snap.diags.lineColOf(typeDef.nameSpan).col))
        text.append("defined:   ${qryDisplayName(typeDef)}  ${qryWhere(snap.diags, typeDef.nameSpan)}\n")
    } else obj.putNull("typeDefinition")
    if (!doc.isEmpty()) text.append("doc:\n").append(qryIndent(doc, "  ")).append("\n")
    val json = qryEnvelope(req)
    if (d != null) json.put("symbol", queryDefinitionJson(snap, d))
    return qryOk(req, json.put("type", obj), text.toString())
}

// ---------------------------------------------------------------------------------------------
// Refactorings

// The new contents of one source file and the number of edits that made them.
class RefactorFileEdit(val fileId: Int, val path: String, val original: String, val updated: String,
                       val editCount: Int) {
    fun diff(): String = unifiedDiff(path, original, updated)
}

// The files a refactoring changes (only those whose text differs), already validated against
// the parser and the checker; or, if `ok` is false, why it was refused.
class RefactorOutcome(val ok: Boolean, val error: String, val files: ArrayList<RefactorFileEdit>) {
    fun changed(): Int = files.size()
}

private fun rfFail(message: String): RefactorOutcome = RefactorOutcome(false, message, ArrayList<RefactorFileEdit>())

// Rebuilds the program with the new texts. "" if the edits add no syntax error to a file they
// change and no error overall; otherwise why they are refused.
fun refactorValidate(snap: SemanticSnapshot, files: ArrayList<RefactorFileEdit>): String {
    if (files.isEmpty()) return ""
    val overrides = HashMap<Int, String>()
    for (f in files) overrides[f.fileId] = f.updated
    val rebuilt = semRebuild(snap, overrides)
    for (f in files) {
        val after = rebuilt.parseErrors[f.fileId] ?: 0
        if (after > semParseErrors(f.path, f.original))
            return "the edited ${f.path} would not parse:\n" + semErrorsIn(rebuilt.diags, f.fileId)
    }
    val before = snap.diags.errors.size()
    val after = rebuilt.diags.errors.size()
    if (after > before) {
        val detail = semNewErrors(snap.diags, rebuilt.diags)
        return "the edits would add ${after - before} error(s)" + (if (detail.isEmpty()) "" else ":\n$detail")
    }
    return ""
}

private fun rfChecked(snap: SemanticSnapshot, files: ArrayList<RefactorFileEdit>): RefactorOutcome {
    val error = refactorValidate(snap, files)
    return if (error.isEmpty()) RefactorOutcome(true, "", files) else rfFail("refusing to apply: $error")
}

// Groups span edits by file, applies them and validates the result. Every edit must be in one
// of the user's sources.
fun refactorApplyEdits(snap: SemanticSnapshot, edits: ArrayList<SpanEdit>): RefactorOutcome {
    val byFile = HashMap<Int, ArrayList<SpanEdit>>()
    val ids = ArrayList<Int>()
    for (e in edits) {
        if (!semanticIsUserFile(snap.program, e.fileId) || snap.diags.sourceOf(e.fileId) == null)
            return rfFail("refusing to edit ${qryPath(snap.diags, e.fileId)}: not one of the workspace's own sources")
        var list = byFile[e.fileId]
        if (list == null) {
            list = ArrayList<SpanEdit>()
            byFile[e.fileId] = list
            ids.add(e.fileId)
        }
        list.add(e)
    }
    qrySort(ids, { a, b -> a < b })
    val files = ArrayList<RefactorFileEdit>()
    for (id in ids) {
        val src = snap.diags.sourceOf(id) ?: continue
        val list = byFile[id] ?: continue
        val original = semanticSourceText(src)
        val updated = applySpanEdits(original, list, id)
        if (updated != original) files.add(RefactorFileEdit(id, src.path, original, updated, list.size()))
    }
    return rfChecked(snap, files)
}

private fun rfEditTarget(snap: SemanticSnapshot, target: String): QueryTarget {
    val resolved = queryResolveTarget(snap, target)
    if (!resolved.error.isEmpty()) return resolved
    val d = resolved.def
    if (resolved.isPosition || d == null) return resolved
    return QueryTarget(d.fileId, d.nameSpan.start, d, false, "")
}

// Renames the symbol at a FILE:LINE:COL or with a name, with its declaration, references and
// imports, and the whole dispatch slot of a trait member.
fun refactorRename(snap: SemanticSnapshot, target: String, newName: String): RefactorOutcome {
    val at = rfEditTarget(snap, target)
    if (!at.error.isEmpty()) return rfFail(at.error)
    val d = at.def
    if (d != null && !semanticIsUserFile(snap.program, d.fileId))
        return rfFail("cannot rename '${d.qualifiedName}': it is declared in ${qryPath(snap.diags, d.fileId)}, " +
            "not in the workspace's own sources")
    val result = snap.index.renameAt(at.fileId, at.offset, newName)
    if (!result.error.isEmpty()) return rfFail(result.error)
    return refactorApplyEdits(snap, result.edits)
}

// Every source of the user's, in file id order.
fun refactorUserFiles(snap: SemanticSnapshot): ArrayList<Int> {
    val ids = ArrayList<Int>()
    for (id in 0..<snap.program.files.size())
        if (semanticIsUserFile(snap.program, id) && snap.diags.sourceOf(id) != null) ids.add(id)
    return ids
}

// Sorts, deduplicates and removes the unused imports of each file, like the editor's
// "Organize imports".
fun refactorOrganizeImports(snap: SemanticSnapshot, fileIds: ArrayList<Int>): RefactorOutcome {
    val edits = ArrayList<SpanEdit>()
    for (id in fileIds) {
        val src = snap.diags.sourceOf(id) ?: return rfFail("no source with file id $id")
        if (!semanticIsUserFile(snap.program, id))
            return rfFail("refusing to edit ${src.path}: not one of the workspace's own sources")
        for (action in snap.index.codeActions(id, 0, src.bytes.size, snap.diags)) {
            if (action.kind == "source.organizeImports") edits.addAll(action.edits)
        }
    }
    return refactorApplyEdits(snap, edits)
}

private fun rfIsStubTarget(k: AnalysisSymKind): Boolean = k == AnalysisSymKind.Class ||
    k == AnalysisSymKind.Struct || k == AnalysisSymKind.Enum || k == AnalysisSymKind.ErrorClass ||
    k == AnalysisSymKind.ErrorObject || k == AnalysisSymKind.Object

// The body of one stub insertion, without what opens or closes the class body around it.
private class RfStubParts(val prefix: String, val body: String, val suffix: String)

private fun rfStubParts(text: String): RfStubParts {
    if (text.startsWith(" {\n") && text.endsWith("\n}"))
        return RfStubParts(" {\n", text.substring(3, text.length - 2), "\n}")
    val prefix = if (text.startsWith("\n")) "\n" else ""
    val suffix = if (text.length > prefix.length && text.endsWith("\n")) "\n" else ""
    return RfStubParts(prefix, text.substring(prefix.length, text.length - suffix.length), suffix)
}

// Stubs the members a class or struct is missing from its traits. Each trait's stubs are inserted
// at the same place, so they are joined into one insertion. A file that was formatted is
// formatted again; the stubs of an unformatted file keep their four-space indentation.
fun refactorStubTrait(snap: SemanticSnapshot, target: String): RefactorOutcome {
    val at = rfEditTarget(snap, target)
    if (!at.error.isEmpty()) return rfFail(at.error)
    val d = at.def ?: return rfFail("no class or struct at $target")
    if (!rfIsStubTarget(d.kind)) return rfFail("'${d.qualifiedName}' is a ${queryKindName(d.kind)}, not a class or struct")
    val src = snap.diags.sourceOf(d.fileId) ?: return rfFail("no source for '${d.qualifiedName}'")
    if (!semanticIsUserFile(snap.program, d.fileId))
        return rfFail("refusing to edit ${src.path}: not one of the workspace's own sources")
    val stubs = ArrayList<SpanEdit>()
    for (action in snap.index.codeActions(d.fileId, d.nameSpan.start, d.nameSpan.end(), snap.diags)) {
        if (action.title.startsWith("Implement missing members of ")) stubs.addAll(action.edits)
    }
    if (stubs.isEmpty()) return RefactorOutcome(true, "", ArrayList<RefactorFileEdit>())
    val first = stubs[0]
    val edits = ArrayList<SpanEdit>()
    var sameSpot = true
    for (e in stubs) if (e.span != first.span || e.fileId != d.fileId) sameSpot = false
    if (sameSpot) {
        val head = rfStubParts(first.newText)
        val bodies = ArrayList<String>()
        for (e in stubs) bodies.add(rfStubParts(e.newText).body)
        edits.add(SpanEdit(d.fileId, first.span, head.prefix + joinToString(bodies, "\n\n") + head.suffix))
    } else edits.addAll(stubs)
    val original = semanticSourceText(src)
    var updated = applySpanEdits(original, edits, d.fileId)
    if (updated == original) return RefactorOutcome(true, "", ArrayList<RefactorFileEdit>())
    if (formatText(src.path, original, Diagnostics()) == original) {
        val formatted = formatText(src.path, updated, Diagnostics())
        if (formatted != null) updated = formatted
    }
    val files = ArrayList<RefactorFileEdit>()
    files.add(RefactorFileEdit(d.fileId, src.path, original, updated, stubs.size()))
    return rfChecked(snap, files)
}

// ---------------------------------------------------------------------------------------------
// Loading a workspace from disk

// A loaded workspace, or why it could not be loaded.
class SemanticLoadResult(val snapshot: SemanticSnapshot?, val error: String)

private fun semLoadError(message: String): SemanticLoadResult = SemanticLoadResult(null, message)

// std (module 0), then the files of the user.
private fun semStart(program: Program, diags: Diagnostics): Boolean {
    val std = bundledStdFiles()
    if (std.isEmpty()) return false
    val stdModule = program.addModule("std", false)
    program.externalModule = stdModule
    for (f in std) semAddSource(program, diags, f.filename, f.source, stdModule)
    program.numStdlibFiles = std.size()
    return true
}

// `path` relative to the working directory when it is inside it, without a leading "./".
private fun semRelativePath(cwd: String, path: String): String {
    val p = semStripDot(path)
    if (!cwd.isEmpty() && p.startsWith("$cwd/")) return p.substring(cwd.length + 1)
    return p
}

private fun semLoadProject(root: String, extra: String): SemanticLoadResult {
    val project = try loadProject(root, bundledStdTestFiles()) catch {
        else -> return semLoadError(ex.message)
    }
    val program = Program()
    val diags = Diagnostics()
    if (!semStart(program, diags)) return semLoadError("this kit has no bundled standard library")
    for (spec in project.specs) {
        val id = program.addModule(spec.name, true)
        program.moduleDeps[id].addAll(spec.deps)
    }
    val cwd = try? currentDir() ?: ""
    val wanted = if (extra.isEmpty()) "" else try? canonicalPath(extra) ?: extra
    var found = wanted.isEmpty()
    for (f in project.files) {
        val module = program.moduleIndex(f.module) ?: return semLoadError("unknown module '${f.module}'")
        val path = if (f.module == testModule) f.filename else semRelativePath(cwd, f.filename)
        semAddSource(program, diags, path, f.source, module)
        if (!found && f.module != testModule && (try? canonicalPath(f.filename) ?: f.filename) == wanted) found = true
    }
    if (!found) {
        // A file under the project that is not one of its sources: analyze it with the root module.
        val bytes = try? readFileBytes(extra) ?: return semLoadError("cannot read '$extra'")
        val main = program.moduleIndex(project.root.name) ?: return semLoadError("unknown module '${project.root.name}'")
        semAddSource(program, diags, semRelativePath(cwd, extra), bytes, main)
    }
    return SemanticLoadResult(semanticSnapshotOf(program, diags), "")
}

private fun semLoadFiles(files: ArrayList<String>): SemanticLoadResult {
    val program = Program()
    val diags = Diagnostics()
    if (!semStart(program, diags)) return semLoadError("this kit has no bundled standard library")
    val tests = program.addModule(testModule, true)
    for (f in bundledStdTestFiles()) semAddSource(program, diags, f.filename, f.source, tests)
    val app = program.addModule("app", false)
    val cwd = try? currentDir() ?: ""
    for (path in files) {
        val bytes = try? readFileBytes(path) ?: return semLoadError("cannot read '$path'")
        semAddSource(program, diags, semRelativePath(cwd, path), bytes, app)
    }
    return SemanticLoadResult(semanticSnapshotOf(program, diags), "")
}

// Loads what `path` names: a project (a directory with a kit.toml, or the kit.toml), a .k file
// (with the project it is in, if any) or a directory of .k files (or the project it is in).
// std and the assertion library are always loaded.
fun semanticLoadWorkspace(path: String): SemanticLoadResult {
    val p = if (path.isEmpty()) "." else path
    if (fileName(p) == "kit.toml" && isFile(p)) return semLoadProject(p, "")
    if (isDirectory(p)) {
        if (isProjectPath(p)) return semLoadProject(p, "")
        val canonical = try? canonicalPath(p) ?: p
        val root = findProjectRoot(joinPath(canonical, "kit.toml"))
        if (root != null) return semLoadProject(root, "")
        val files = ArrayList<String>()
        try collectKitFiles(p, true, files) catch { else -> return semLoadError("'$p': cannot list directory") }
        qrySort(files, { a, b -> a.compareTo(b) < 0 })
        return semLoadFiles(files)
    }
    if (isFile(p)) {
        if (!hasExtension(p, ".k")) return semLoadError("'$p' is not a .k file, a directory or a kit.toml")
        val root = findProjectRoot(p)
        if (root != null) return semLoadProject(root, p)
        val files = ArrayList<String>()
        files.add(p)
        return semLoadFiles(files)
    }
    return semLoadError("'$p': no such file or directory")
}

// ---------------------------------------------------------------------------------------------
// The commands

fun queryUsageText(): String = """
    usage:
      kit query symbols [FILTER] [--path P] [--all] [--json]   symbols of the workspace whose name contains FILTER;
                with a .k file as P and no FILTER, the outline of that file; --all adds std and locals
      kit query diagnostics [--path P] [--json]  errors and warnings of the workspace's own sources, including
                redundant '!!', casts and safe calls, and unused imports or variables
      kit query def     TARGET [--path P] [--json]      where a symbol is declared, its signature and documentation
      kit query refs    TARGET [--include-decl] [--path P] [--json]   every reference to a symbol
      kit query callers TARGET [--path P] [--json]      the declarations that use a symbol
      kit query impls   TARGET [--path P] [--json]      the implementations of a trait or trait member
      kit query type    TARGET [--path P] [--json]      the type, error set and type declaration at a target
    TARGET is FILE:LINE:COL (1-based) or a symbol: Name, pkg.Name, Type.member or pkg.Type.member.
    P is a project, a .k file or a directory (default: the target's file, or .).

    """

fun refactorUsageText(): String = """
    usage:
      kit refactor rename TARGET NEW_NAME [--path P] [--check] [--diff] [--json]   rename a symbol everywhere
      kit refactor organize-imports [PATH...] [--path P] [--check] [--diff] [--json]   sort and prune imports
      kit refactor stub-trait TARGET [--path P] [--check] [--diff] [--json]   stub the missing trait members of a class
    TARGET is FILE:LINE:COL (1-based) or a symbol name (see `kit query help`).
    Every edit is checked with the parser and the type checker before anything is written.
    --check lists the files that would change (exit 1 if any); --diff prints unified diffs;
    neither writes. --json prints {"ok", "changed", "applied", "files": [{"file", "diff", "editCount"}]}.

    """

private class QryArgs {
    val positional = ArrayList<String>()
    var path = ""
    var hasPath = false
    var asJson = false
    var showAll = false
    var includeDecl = false
    var check = false
    var diff = false
    var error = ""
}

private fun qryParseArgs(args: Array<String>, from: Int): QryArgs {
    val a = QryArgs()
    var flags = true
    var i = from
    while (i < args.size) {
        val arg = args[i]
        i++
        if (!flags || !arg.startsWith("-") || arg == "-") {
            a.positional.add(arg)
        } else if (arg == "--") {
            flags = false
        } else if (arg == "--path" || arg == "-p") {
            if (i >= args.size) {
                if (a.error.isEmpty()) a.error = "$arg needs a path"
            } else {
                a.path = args[i]
                a.hasPath = true
                i++
            }
        } else if (arg.startsWith("--path=")) {
            a.path = arg.substring(7)
            a.hasPath = true
        } else if (arg == "--json") {
            a.asJson = true
        } else if (arg == "--all") {
            a.showAll = true
        } else if (arg == "--include-decl") {
            a.includeDecl = true
        } else if (arg == "--check") {
            a.check = true
        } else if (arg == "--diff") {
            a.diff = true
        } else if (a.error.isEmpty()) {
            a.error = "unknown flag '$arg'"
        }
    }
    return a
}

// Reports an error (a JSON document on stdout with --json) and exits.
private fun qryExit(command: String, asJson: Boolean, sub: String, message: String, code: Int): Nothing {
    if (asJson) println(jsonObject().put("ok", false).put("subcommand", sub).put("error", message).toJson())
    else {
        eprintln("kit $command: $message")
        if (code == 2) eprint(if (command == "query") queryUsageText() else refactorUsageText())
    }
    flushStdout()
    exitProcess(code)
}

// The workspace: --path, else the file of a FILE:LINE:COL target, else `fallback`.
private fun qryWorkspacePath(a: QryArgs, target: String, fallback: String): String {
    if (a.hasPath) return a.path
    val file = queryTargetFile(target)
    return if (!file.isEmpty()) file else fallback
}

private fun qryLoad(command: String, a: QryArgs, sub: String, where: String): SemanticSnapshot {
    val loaded = semanticLoadWorkspace(where)
    return loaded.snapshot ?: qryExit(command, a.asJson, sub, loaded.error, 1)
}

// `kit query SUBCOMMAND ...`.
fun cmdQuery(args: Array<String>) {
    if (args.size < 2) {
        eprint(queryUsageText())
        flushStdout()
        exitProcess(2)
    }
    val sub = args[1]
    if (sub == "help" || sub == "--help" || sub == "-h") {
        print(queryUsageText())
        flushStdout()
        return
    }
    val a = qryParseArgs(args, 2)
    if (!a.error.isEmpty()) qryExit("query", a.asJson, sub, a.error, 2)
    if (!queryIsSubcommand(sub)) qryExit("query", a.asJson, sub, "unknown query '$sub'", 2)
    if (a.check || a.diff) qryExit("query", a.asJson, sub, "--check and --diff are options of `kit refactor`", 2)
    if (a.showAll && sub != "symbols") qryExit("query", a.asJson, sub, "--all is an option of `kit query symbols`", 2)
    if (a.includeDecl && sub != "refs") qryExit("query", a.asJson, sub, "--include-decl is an option of `kit query refs`", 2)
    if (sub == "symbols" && a.positional.size() > 1) qryExit("query", a.asJson, sub, "symbols takes at most one FILTER", 2)
    if (sub == "diagnostics" && !a.positional.isEmpty())
        qryExit("query", a.asJson, sub, "diagnostics takes no TARGET (use --path P)", 2)
    if (sub != "symbols" && sub != "diagnostics" && a.positional.size() != 1)
        qryExit("query", a.asJson, sub, "$sub takes one TARGET (FILE:LINE:COL or a symbol name)", 2)
    val target = if (a.positional.isEmpty()) "" else a.positional[0]
    val where = qryWorkspacePath(a, if (sub == "symbols" || sub == "diagnostics") "" else target, ".")
    val snap = qryLoad("query", a, sub, where)
    val req = QueryRequest(sub, target)
    req.showAll = a.showAll
    req.includeDecl = a.includeDecl
    req.asJson = a.asJson
    if (sub == "symbols" && a.hasPath && isFile(a.path) && hasExtension(a.path, ".k")) req.file = a.path
    val outcome = queryExecute(snap, req)
    if (!outcome.ok && !a.asJson) eprintln("kit query: ${outcome.error}")
    else print(outcome.output)
    flushStdout()
    if (outcome.exitCode != 0) exitProcess(outcome.exitCode)
}

fun todosUsageText(): String = """
    usage: kit todos [--path P] [--json]
    lists every call of the std `TODO(...)` function and every `TODO: text` comment (the same as
    `TODO("text")`) in the workspace's own sources, sorted by location.
    --json prints {"ok", "count", "todos": [{"file", "line", "col", "kind", "message", "text", "function"}]};
    kind is "call" or "comment", message the reason ("" for `TODO()`).

    """

private class TodoSite(val span: Span, val kind: String, val message: String)

private fun todoIsWordByte(b: Int): Boolean =
    (b in 48..57) || (b in 65..90) || (b in 97..122) || b == 95

// The reason of the call `TODO("reason")` starting at the line of `span`: the first string literal after `TODO(`.
private fun todoCallMessage(line: String): String {
    val open = line.indexOf("TODO(\"")
    if (open < 0) return ""
    val from = open + 6
    var end = from
    while (end < line.length && line.byteAt(end).toInt() != 34) end++
    return line.substring(from, end)
}

// The `TODO: text` entries inside the comment at `t` (one per line of a block comment).
private fun todoCommentSites(src: SourceText, t: Trivia, out: ArrayList<TodoSite>) {
    val text = src.textOf(t.span)
    var i = 0
    while (i + 5 <= text.length) {
        val isTodo = text.byteAt(i).toInt() == 84 && text.substring(i, i + 5) == "TODO:" &&
            (i == 0 || !todoIsWordByte(text.byteAt(i - 1).toInt()))
        if (!isTodo) {
            i++
            continue
        }
        var end = i + 5
        while (end < text.length && text.byteAt(end).toInt() != 10 &&
            !(text.byteAt(end).toInt() == 42 && end + 1 < text.length && text.byteAt(end + 1).toInt() == 47)) end++
        out.add(TodoSite(Span(t.span.fileId, t.span.start + i, 5), "comment", qryTrim(text.substring(i + 5, end))))
        i = end
    }
}

// The calls of std's `TODO` and the `TODO:` comments in the user's own files, sorted by location.
fun todosOutcome(snap: SemanticSnapshot, asJson: Boolean): QueryOutcome {
    val todoIds = HashSet<Int>()
    for (d in snap.index.defs) if (d.isStdlib && d.name == "TODO" && d.containerName == "kit.core") todoIds.add(d.id)
    val sites = ArrayList<TodoSite>()
    val seen = HashSet<Span>()
    for (r in snap.index.refs) {
        if (r.symId !in todoIds || !semanticIsUserFile(snap.program, r.span.fileId)) continue
        if (analysisInImport(snap.index, r.span) || !seen.add(r.span)) continue
        sites.add(TodoSite(r.span, "call", todoCallMessage(qryLineText(snap.diags, r.span))))
    }
    for (id in 0..<snap.program.files.size()) {
        if (!semanticIsUserFile(snap.program, id)) continue
        val src = snap.diags.sourceOf(id) ?: continue
        for (t in lexSourceWithTrivia(src, Diagnostics()).trivia) {
            if (t.kind != TriviaKind.BlankLine) todoCommentSites(src, t, sites)
        }
    }
    qrySort(sites, { a, b -> qrySpanLess(a.span, b.span) })
    val array = jsonArray()
    val rows = ArrayList<ArrayList<String>>()
    val callables = HashMap<Int, ArrayList<DefSite>>()
    for (s in sites) if (s.span.fileId !in callables) callables[s.span.fileId] = ArrayList<DefSite>()
    for (c in snap.index.defs) {
        if (!analysisIsCaller(c.kind)) continue
        val list = callables[c.fileId] ?: continue
        list.add(c)
    }
    for (s in sites) {
        val text = if (s.kind == "call") qryLineText(snap.diags, s.span) else "TODO: ${s.message}"
        val owner = analysisEnclosing(callables[s.span.fileId] ?: ArrayList<DefSite>(), s.span)?.qualifiedName ?: ""
        array.add(qryPutLocation(jsonObject(), snap.diags, s.span).put("kind", s.kind).put("message", s.message)
            .put("text", text).put("function", owner))
        val row = ArrayList<String>()
        row.add(qryWhere(snap.diags, s.span))
        row.add(text)
        rows.add(row)
    }
    val out = if (asJson) jsonObject().put("ok", true).put("count", sites.size()).put("todos", array).toJson() + "\n"
              else qryTable(rows)
    return QueryOutcome(true, 0, out, "")
}

// `kit todos [--path P] [--json]`.
fun cmdTodos(args: Array<String>) {
    val a = qryParseArgs(args, 1)
    if (!a.error.isEmpty() || !a.positional.isEmpty() || a.showAll || a.includeDecl || a.check || a.diff) {
        val message = if (!a.error.isEmpty()) a.error else "unexpected argument"
        if (a.asJson) println(jsonObject().put("ok", false).put("error", message).toJson())
        else {
            eprintln("kit todos: $message")
            eprint(todosUsageText())
        }
        flushStdout()
        exitProcess(2)
    }
    val loaded = semanticLoadWorkspace(if (a.hasPath) a.path else ".")
    val snap = loaded.snapshot ?: qryExit("todos", a.asJson, "todos", loaded.error, 1)
    print(todosOutcome(snap, a.asJson).output)
    flushStdout()
}

// The user's sources under the PATH arguments of `organize-imports` (all of them if none).
private fun rfSelectFiles(snap: SemanticSnapshot, paths: ArrayList<String>, a: QryArgs): ArrayList<Int> {
    val all = refactorUserFiles(snap)
    if (paths.isEmpty()) {
        val onDisk = ArrayList<Int>()
        for (id in all) if (isFile(qryPath(snap.diags, id))) onDisk.add(id)
        return onDisk
    }
    val chosen = HashSet<Int>()
    val ids = ArrayList<Int>()
    for (p in paths) {
        val dir = if (fileName(p) == "kit.toml" && isFile(p)) parentPath(p) else p
        if (isDirectory(dir)) {
            val root = try? canonicalPath(dir) ?: qryExit("refactor", a.asJson, "organize-imports", "'$p': cannot resolve", 1)
            var any = false
            for (id in all) {
                val c = try? canonicalPath(qryPath(snap.diags, id)) ?: continue
                if (!c.startsWith("$root/")) continue
                any = true
                if (chosen.add(id)) ids.add(id)
            }
            if (!any) qryExit("refactor", a.asJson, "organize-imports", "'$p' has no sources in the loaded workspace", 1)
        } else if (isFile(p)) {
            val match = semFindFile(snap, p)
            if (!match.error.isEmpty()) qryExit("refactor", a.asJson, "organize-imports", match.error, 1)
            if (!semanticIsUserFile(snap.program, match.fileId))
                qryExit("refactor", a.asJson, "organize-imports", "'$p' is not one of the workspace's own sources", 1)
            if (chosen.add(match.fileId)) ids.add(match.fileId)
        } else qryExit("refactor", a.asJson, "organize-imports", "'$p': no such file or directory", 1)
    }
    qrySort(ids, { x, y -> x < y })
    return ids
}

// Prints (or writes) a refactoring's outcome and exits on failure.
private fun rfReport(sub: String, outcome: RefactorOutcome, a: QryArgs) {
    if (!outcome.ok) qryExit("refactor", a.asJson, sub, outcome.error, 1)
    val write = !a.check && !a.diff
    if (write) for (f in outcome.files) {
        if (!isFile(f.path)) qryExit("refactor", a.asJson, sub, "refusing to write '${f.path}': not a file on disk", 1)
    }
    val failures = ArrayList<String>()
    var written = 0
    if (write) for (f in outcome.files) {
        val err = toolWriteFileAtomic(f.path, f.updated.toByteArray(), 420)
        if (err != null) failures.add("${f.path}: $err") else written++
    }
    if (a.asJson) {
        val files = jsonArray()
        for (f in outcome.files)
            files.add(jsonObject().put("file", f.path).put("diff", f.diff()).put("editCount", f.editCount))
        val obj = jsonObject().put("ok", failures.isEmpty()).put("subcommand", sub)
            .put("changed", outcome.files.size()).put("applied", written > 0).put("files", files)
        if (!failures.isEmpty()) obj.put("error", joinToString(failures, "\n"))
        println(obj.toJson())
    } else {
        for (f in outcome.files) {
            if (a.diff) print(f.diff())
            else if (a.check) println(f.path)
        }
        if (write && written > 0) for (f in outcome.files)
            println("updated ${f.path} (${f.editCount} edit${if (f.editCount == 1) "" else "s"})")
        for (message in failures) eprintln("kit refactor: $message")
    }
    flushStdout()
    if (!failures.isEmpty() || (a.check && !outcome.files.isEmpty())) exitProcess(1)
}

// `kit refactor SUBCOMMAND ...`.
fun cmdRefactor(args: Array<String>) {
    if (args.size < 2) {
        eprint(refactorUsageText())
        flushStdout()
        exitProcess(2)
    }
    val sub = args[1]
    if (sub == "help" || sub == "--help" || sub == "-h") {
        print(refactorUsageText())
        flushStdout()
        return
    }
    val a = qryParseArgs(args, 2)
    if (!a.error.isEmpty()) qryExit("refactor", a.asJson, sub, a.error, 2)
    if (sub != "rename" && sub != "organize-imports" && sub != "stub-trait")
        qryExit("refactor", a.asJson, sub, "unknown refactoring '$sub'", 2)
    if (a.showAll || a.includeDecl) qryExit("refactor", a.asJson, sub, "--all and --include-decl are options of `kit query`", 2)
    if (sub == "rename") {
        if (a.positional.size() != 2) qryExit("refactor", a.asJson, sub, "rename takes a TARGET and a NEW_NAME", 2)
        val target = a.positional[0]
        val snap = qryLoad("refactor", a, sub, qryWorkspacePath(a, target, "."))
        rfReport(sub, refactorRename(snap, target, a.positional[1]), a)
    } else if (sub == "stub-trait") {
        if (a.positional.size() != 1) qryExit("refactor", a.asJson, sub, "stub-trait takes one TARGET", 2)
        val target = a.positional[0]
        val snap = qryLoad("refactor", a, sub, qryWorkspacePath(a, target, "."))
        rfReport(sub, refactorStubTrait(snap, target), a)
    } else {
        val where = if (a.hasPath) a.path else if (a.positional.isEmpty()) "." else a.positional[0]
        val snap = qryLoad("refactor", a, sub, where)
        rfReport(sub, refactorOrganizeImports(snap, rfSelectFiles(snap, a.positional, a)), a)
    }
}
