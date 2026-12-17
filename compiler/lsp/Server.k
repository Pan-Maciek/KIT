import kit.collection.*
import kit.core.*
import kit.io.*
import kit.json.*

private fun rpcEnvelope(): JsonObject = jsonObject().put("jsonrpc", "2.0")

private fun rpcError(id: JsonValue, code: Int, message: String): String {
    val error = jsonObject().put("code", code).put("message", message)
    return rpcEnvelope().put("id", id).put("error", error).toJson()
}

private fun lspInitialize(): JsonObject {
    val types = jsonArray().add("namespace").add("type").add("class").add("struct").add("interface")
    types.add("enum").add("enumMember").add("typeParameter").add("function").add("method")
    types.add("property").add("variable").add("parameter")
    val mods =
        jsonArray()
            .add("declaration")
            .add("definition")
            .add("readonly")
            .add("defaultLibrary")
            .add("modification")
    val legend = jsonObject().put("tokenTypes", types).put("tokenModifiers", mods)
    val sync =
        jsonObject()
            .put("openClose", true)
            .put("change", 1)
            .put("save", jsonObject().put("includeText", true))
    val caps =
        jsonObject()
            .put("textDocumentSync", sync)
            .put("hoverProvider", true)
            .put("definitionProvider", true)
    caps.put("documentSymbolProvider", true).put("documentFormattingProvider", true)
    val tokens =
        jsonObject().put("legend", legend).put("range", true).put("full", jsonObject().put("delta", true))
    caps.put("semanticTokensProvider", tokens)
    caps.put("documentHighlightProvider", true).put("foldingRangeProvider", true)
    caps.put("callHierarchyProvider", true).put("typeHierarchyProvider", true)
    caps.put("completionProvider", jsonObject().put("triggerCharacters", jsonArray().add(".").add("?")))
    caps.put("signatureHelpProvider", jsonObject().put("triggerCharacters", jsonArray().add("(").add(",")))
    caps.put("referencesProvider", true)
    caps.put("renameProvider", jsonObject().put("prepareProvider", true))
    caps.put("inlayHintProvider", true)
    val kinds = jsonArray().add("quickfix").add("source.organizeImports").add("source.fixAll")
    caps.put("codeActionProvider", jsonObject().put("codeActionKinds", kinds))
    caps.put("codeLensProvider", jsonObject().put("resolveProvider", false))
    caps.put("typeDefinitionProvider", true)
    caps.put("implementationProvider", true)
    caps.put("workspaceSymbolProvider", true)
    val info = jsonObject().put("name", "kit").put("version", kKitVersion)
    return jsonObject().put("capabilities", caps).put("serverInfo", info)
}

internal fun lspPosition(pos: LspPos): JsonObject =
    jsonObject().put("line", pos.line).put("character", pos.character)

internal fun lspRange(src: SourceText, span: Span): JsonObject {
    val start = lspPosition(src.toLspPos(span.start))
    return jsonObject().put("start", start).put("end", lspPosition(src.toLspPos(span.end())))
}

internal fun lspLocation(s: WorkspaceSnapshot, span: Span): JsonObject? {
    if (!span.isValid()) return null
    val src = s.diags.sourceOf(span.fileId) ?: return null
    val uri = s.fileUris[span.fileId]
    if (uri.isEmpty()) return null
    return jsonObject().put("uri", uri).put("range", lspRange(src, span))
}

private fun lspDiagnostic(s: WorkspaceSnapshot, src: SourceText, d: Diagnostic): JsonObject {
    val severity = if (d.severity == DiagSeverity.Error) 1 else 2
    val obj = jsonObject().put("range", lspRange(src, d.loc)).put("severity", severity)
    obj.put("source", "kit").put("message", d.message)
    if (!d.code.isEmpty()) obj.put("code", d.code)
    // DiagnosticTag.Unnecessary: editors fade unused code.
    if (d.code == "unused-variable" || d.code == "unused-import")
        obj.put("tags", jsonArray().add(1))
    val notes = jsonArray()
    for (note in d.notes) {
        val location = lspLocation(s, note.span) ?: continue
        notes.add(jsonObject().put("location", location).put("message", note.message))
    }
    if (notes.size() > 0) obj.put("relatedInformation", notes)
    return obj
}

internal fun lspSymbolKind(kind: AnalysisSymKind): Int = when (kind) {
    AnalysisSymKind.Trait -> 11
    AnalysisSymKind.Struct -> 23
    AnalysisSymKind.Enum -> 10
    AnalysisSymKind.EnumMember -> 22
    AnalysisSymKind.Object -> 19
    AnalysisSymKind.TypeAlias, AnalysisSymKind.TypeParam -> 26
    AnalysisSymKind.Function -> 12
    AnalysisSymKind.Method -> 6
    AnalysisSymKind.ConstructorFun -> 9
    AnalysisSymKind.Property -> 7
    AnalysisSymKind.Global, AnalysisSymKind.Parameter, AnalysisSymKind.Local -> 13
    else -> 5
}

private fun lspSymbols(src: SourceText, symbols: ArrayList<DocSymbol>): JsonArray {
    val result = jsonArray()
    for (sym in symbols) {
        val obj =
            jsonObject()
                .put("name", sym.name)
                .put("detail", sym.detail)
                .put("kind", lspSymbolKind(sym.kind))
        obj.put("range", lspRange(src, sym.range.merge(sym.selectionRange)))
        obj.put("selectionRange", lspRange(src, sym.selectionRange))
        if (!sym.children.isEmpty()) obj.put("children", lspSymbols(src, sym.children))
        result.add(obj)
    }
    return result
}

// The flattened LSP encoding of the tokens that overlap the byte range `from` until `to`. Each token
// is relative to the previous emitted one, the first to the start of the document, so a range
// response is self-contained.
private fun lspTokenData(
    src: SourceText, tokens: ArrayList<SemToken>, from: Int, to: Int
): ArrayList<Int> {
    val data = ArrayList<Int>()
    var line = 0
    var column = 0
    for (token in tokens) {
        if (token.span.end() <= from || token.span.start >= to) continue
        val start = src.toLspPos(token.span.start)
        val end = src.toLspPos(token.span.end())
        if (start.line != end.line || end.character <= start.character) continue
        val delta = if (start.line == line) start.character - column else start.character
        if (start.line < line || delta < 0) continue
        data.add(start.line - line)
        data.add(delta)
        data.add(end.character - start.character)
        data.add(token.tokenType)
        data.add(token.modifiers)
        line = start.line
        column = start.character
    }
    return data
}

private fun lspIntArray(data: ArrayList<Int>, from: Int, to: Int): JsonArray {
    val array = jsonArray()
    for (i in from until to) array.add(data[i])
    return array
}

// The last tokens sent for a document, so that `full/delta` can answer with one edit.
private class TokenResult(val id: String, val data: ArrayList<Int>)

private fun lspFormat(src: SourceText): JsonArray {
    val edits = jsonArray()
    val formatted = formatSource(src, Diagnostics()) ?: return edits
    if (formatted != src.textOf(0, src.bytes.size)) {
        val range = lspRange(src, Span(src.fileId, 0, src.bytes.size))
        edits.add(jsonObject().put("range", range).put("newText", formatted))
    }
    return edits
}

private fun lspHover(src: SourceText, info: HoverInfo): JsonObject {
    var markdown = "```kit\n" + info.signature + "\n```"
    if (!info.errorSetText.isEmpty() && info.signature.indexOf(info.errorSetText) < 0)
        markdown = markdown + "\n\nErrors: `" + info.errorSetText + "`"
    if (!info.docComment.isEmpty()) markdown = markdown + "\n\n" + info.docComment
    val contents = jsonObject().put("kind", "markdown").put("value", markdown)
    return jsonObject().put("contents", contents).put("range", lspRange(src, info.span))
}

class LspServer {
    var exiting = false
    var exitCode = 0
    private var shutdownRequested = false
    private val workspace = LspWorkspace()
    private val published = ArrayList<String>()
    // While serving stdio, edits that arrive faster than they can be analyzed are batched: the
    // diagnostics are published once the queued input is drained, not after every keystroke.
    private var coalesce = false
    private var diagnosticsPending = false
    private val tokenResults = HashMap<String, TokenResult>()
    private var tokenSeq = 0
    // Set when the client can register for file-system events, so that disk changes (a checkout, a
    // `kit fmt` in a terminal) reach the analysis without a save in the editor.
    private var canWatchFiles = false

    fun runStdio() {
        val reader = LspReader()
        coalesce = true
        while (!exiting) {
            val raw = reader.readMessage() ?: break
            for (message in handleMessage(raw)) writeLspMessage(message)
            if (diagnosticsPending && !reader.hasBuffered()) {
                diagnosticsPending = false
                val out = ArrayList<String>()
                publishDiagnostics(out)
                for (message in out) writeLspMessage(message)
            }
        }
        exitProcess(exitCode)
    }

    fun handleMessage(rawJson: String): ArrayList<String> {
        val out = ArrayList<String>()
        val value = try parseJson(rawJson) catch {
            else -> {
                out.add(rpcError(JsonNull(), -32700, "Parse error"))
                return out
            }
        }
        val msg = value.asObject()
        val method = msg?.getString("method")
        // The client's answer to a request the server made (`client/registerCapability`).
        if (msg != null && method == null && msg["id"] != null &&
            (msg["result"] != null || msg["error"] != null)) return out
        if (msg == null || method == null) {
            out.add(rpcError(JsonNull(), -32600, "Invalid Request"))
            return out
        }
        val id = msg["id"]
        val params = msg.getObject("params") ?: jsonObject()
        if (id == null) {
            if (method == "exit") {
                exiting = true
                exitCode = if (shutdownRequested) 0 else 1
            } else if (!shutdownRequested) {
                notifyDocument(method, params, out)
            }
            return out
        }
        if (shutdownRequested) {
            out.add(rpcError(id, -32600, "Server has shut down"))
            return out
        }
        // A request builds the snapshot the diagnostics need anyway, so they go out ahead of its reply.
        if (diagnosticsPending) {
            diagnosticsPending = false
            publishDiagnostics(out)
        }
        val result = try request(method, params) catch {
            else -> {
                out.add(rpcError(id, -32602, ex.message))
                return out
            }
        }
        if (result == null) out.add(rpcError(id, -32601, "Method not found"))
        else out.add(rpcEnvelope().put("id", id).put("result", result).toJson())
        return out
    }

    // A missing dispatch result means unknown method. JsonNull is a successful null result.
    private fun request(method: String, params: JsonObject): LspInvalidParams!JsonValue? {
        if (method == "initialize") {
            workspace.rootPath = lspRootPath(params)
            workspace.invalidate()
            val watching =
                params.getObject("capabilities")?.getObject("workspace")?.getObject("didChangeWatchedFiles")
            canWatchFiles = watching?.getBool("dynamicRegistration") ?: false
            return lspInitialize()
        }
        if (method == "shutdown") {
            shutdownRequested = true
            return JsonNull()
        }
        if (method != "textDocument/hover" && method != "textDocument/definition" &&
            method != "textDocument/documentSymbol" && method != "textDocument/formatting" &&
            method != "textDocument/semanticTokens/full" &&
            method != "textDocument/semanticTokens/full/delta" &&
            method != "textDocument/semanticTokens/range")
            return try lspRequestV2(workspace, method, params)
        val uri = params.getObject("textDocument")?.getString("uri") ?: return JsonNull()
        val s = workspace.snapshot(uri) ?: return JsonNull()
        val fileId = s.uriToFileId[uri] ?: return JsonNull()
        val src = s.diags.sourceOf(fileId) ?: return JsonNull()
        if (method == "textDocument/formatting") return lspFormat(src)
        if (method == "textDocument/documentSymbol")
            return lspSymbols(src, s.index.documentSymbols(fileId))
        if (method == "textDocument/semanticTokens/range") {
            val range = params.getObject("range") ?: return JsonNull()
            val from = lspOffset(src, range.getObject("start") ?: return JsonNull())
            val to = lspOffset(src, range.getObject("end") ?: return JsonNull())
            val data = lspTokenData(src, s.index.semanticTokens(fileId), from, to)
            return jsonObject().put("data", lspIntArray(data, 0, data.size()))
        }
        if (method == "textDocument/semanticTokens/full" ||
            method == "textDocument/semanticTokens/full/delta")
            return semanticTokens(uri, src, s.index.semanticTokens(fileId), params.getString("previousResultId"))
        val pos = params.getObject("position") ?: return JsonNull()
        val offset = lspOffset(src, pos)
        if (method == "textDocument/hover") {
            val info = s.index.hoverAt(fileId, offset) ?: return JsonNull()
            return lspHover(src, info)
        }
        val target = s.index.definitionAt(fileId, offset) ?: return JsonNull()
        return lspLocation(s, target.nameSpan) ?: return JsonNull()
    }

    // `previousResultId` is only set for `full/delta`. With a matching earlier result the answer is
    // the one edit that turns it into the new tokens, else the full tokens.
    private fun semanticTokens(
        uri: String, src: SourceText, tokens: ArrayList<SemToken>, previousResultId: String?
    ): JsonObject {
        val previous = tokenResults[uri]
        val data = lspTokenData(src, tokens, 0, src.bytes.size)
        tokenSeq++
        val id = "$tokenSeq"
        tokenResults[uri] = TokenResult(id, data)
        if (previous == null || previousResultId == null || previous.id != previousResultId)
            return jsonObject().put("resultId", id).put("data", lspIntArray(data, 0, data.size()))
        val old = previous.data
        var prefix = 0
        while (prefix < old.size() && prefix < data.size() && old[prefix] == data[prefix]) prefix++
        var suffix = 0
        while (suffix < old.size() - prefix && suffix < data.size() - prefix &&
            old[old.size() - 1 - suffix] == data[data.size() - 1 - suffix]) suffix++
        val edits = jsonArray()
        if (prefix + suffix < old.size() || prefix + suffix < data.size()) {
            val edit = jsonObject().put("start", prefix).put("deleteCount", old.size() - prefix - suffix)
            edits.add(edit.put("data", lspIntArray(data, prefix, data.size() - suffix)))
        }
        return jsonObject().put("resultId", id).put("edits", edits)
    }

    private fun registerWatchers(out: ArrayList<String>) {
        val watchers = jsonArray()
        watchers.add(jsonObject().put("globPattern", "**/*.k"))
        watchers.add(jsonObject().put("globPattern", "**/kit.toml"))
        val registration =
            jsonObject()
                .put("id", "kit-watch")
                .put("method", "workspace/didChangeWatchedFiles")
                .put("registerOptions", jsonObject().put("watchers", watchers))
        val params = jsonObject().put("registrations", jsonArray().add(registration))
        out.add(
            rpcEnvelope()
                .put("id", "kit-watch-registration")
                .put("method", "client/registerCapability")
                .put("params", params)
                .toJson()
        )
    }

    private fun watchedFilesChanged(params: JsonObject, out: ArrayList<String>) {
        val changes = params.getArray("changes") ?: return
        var any = false
        for (i in 0 until changes.size()) {
            val uri = changes[i].asObject()?.getString("uri") ?: continue
            // An open document's text is the editor's, whatever the disk says.
            if (uri in workspace.openDocs) continue
            workspace.fileChanged(uri)
            any = true
        }
        if (!any) return
        if (coalesce) diagnosticsPending = true else publishDiagnostics(out)
    }

    private fun notifyDocument(method: String, params: JsonObject, out: ArrayList<String>) {
        if (method == "initialized") {
            if (canWatchFiles) registerWatchers(out)
            return
        }
        if (method == "workspace/didChangeWatchedFiles") {
            watchedFilesChanged(params, out)
            return
        }
        val doc = params.getObject("textDocument") ?: return
        val uri = doc.getString("uri") ?: return
        val version = doc.getInt("version") ?: workspace.openDocs[uri]?.version ?: 0
        if (method == "textDocument/didOpen") {
            val text = doc.getString("text") ?: return
            workspace.update(uri, version, text)
        } else if (method == "textDocument/didChange") {
            val changes = params.getArray("contentChanges") ?: return
            if (changes.size() == 0) return
            val text = changes[changes.size() - 1].asObject()?.getString("text") ?: return
            if (!workspace.update(uri, version, text)) return
        } else if (method == "textDocument/didSave") {
            val text = params.getString("text")
            if (text == null) workspace.invalidate()
            else if (!workspace.update(uri, version, text)) return
        } else if (method == "textDocument/didClose") {
            tokenResults.remove(uri)
            workspace.close(uri)
        } else return
        if (coalesce) diagnosticsPending = true else publishDiagnostics(out)
    }

    private fun publishDiagnostics(out: ArrayList<String>) {
        val groups = HashMap<String, JsonArray>()
        val seen = HashSet<String>()
        val reported = HashSet<String>()
        val uris = workspace.openDocs.keys()
        for (i in 0 until uris.size()) {
            val uri = uris[i]
            if (uri in seen) continue
            val s = workspace.snapshot(uri) ?: continue
            for (open in s.openUris) {
                seen.add(open)
                if (open !in groups) groups[open] = jsonArray()
            }
            for (d in s.diags.allDiagnostics()) {
                if (d.loc.fileId < s.firstUserFile) continue
                val src = s.diags.sourceOf(d.loc.fileId) ?: continue
                val target = s.fileUris[d.loc.fileId]
                if (target.isEmpty()) continue
                val items = groups[target] ?: jsonArray()
                // Shared dependencies may be checked in several project snapshots.
                val diagnostic = lspDiagnostic(s, src, d)
                if (!reported.add(target + "\n" + diagnostic.toJson())) continue
                items.add(diagnostic)
                groups[target] = items
            }
        }
        for (uri in published) if (uri !in groups) groups[uri] = jsonArray()
        published.clear()
        val targets = groups.keys()
        for (i in 0 until targets.size()) {
            val uri = targets[i]
            val items = groups[uri]!!
            if (items.size() > 0 || uri in workspace.openDocs) published.add(uri)
            val params = jsonObject().put("uri", uri).put("diagnostics", items)
            out.add(
                rpcEnvelope()
                    .put("method", "textDocument/publishDiagnostics")
                    .put("params", params)
                    .toJson()
            )
        }
    }
}
