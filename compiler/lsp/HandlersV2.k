import kit.collection.*
import kit.json.*

import kit.core.*

internal error class LspInvalidParams(val message: String)

internal fun lspOffset(src: SourceText, pos: JsonObject): Int =
    src.fromLspPos(pos.getInt("line") ?: 0, pos.getInt("character") ?: 0)

private fun lspDocumentation(item: JsonObject, comment: String) {
    if (!comment.isEmpty())
        item.put("documentation", jsonObject().put("kind", "markdown").put("value", comment))
}

private fun snippetEscape(text: String): String {
    val sb = StringBuilder()
    for (i in 0 until text.length) {
        val b = text.byteAt(i)
        val c = b.toInt()
        if (c == '\\'.code || c == '$'.code || c == '}'.code) sb.append("\\")
        sb.appendByte(b)
    }
    return sb.toString()
}

// A snippet like `name(${1:left}, ${2:right})`: the cursor lands on the first parameter, inside the
// parentheses. `$`, `}` and `\` in the text are escaped.
private fun lspCallSnippet(name: String, params: ArrayList<String>): String {
    if (params.isEmpty()) return snippetEscape(name) + "()"
    val parts = ArrayList<String>()
    for (i in 0 until params.size()) parts.add("\${${i + 1}:${snippetEscape(params[i])}}")
    return snippetEscape(name) + "(" + joinToString(parts, ", ") + ")"
}

private fun lspCompletion(src: SourceText, candidates: ArrayList<CompletionCandidate>): JsonObject {
    val items = jsonArray()
    for (c in candidates) {
        val item = jsonObject().put("label", c.label).put("kind", c.kind).put("detail", c.detail)
        val params = c.callParams
        if (params == null) {
            item.put("insertText", c.insertText)
        } else {
            item.put("insertText", lspCallSnippet(c.insertText, params)).put("insertTextFormat", 2)
        }
        item.put("sortText", c.sortKey)
        val edit = c.importEdit
        if (edit != null) {
            val text =
                jsonObject().put("range", lspRange(src, edit.span)).put("newText", edit.newText)
            item.put("additionalTextEdits", jsonArray().add(text))
            item.put("detail", "import " + c.detail)
        }
        lspDocumentation(item, c.docComment)
        items.add(item)
    }
    return jsonObject().put("isIncomplete", false).put("items", items)
}

private fun lspSignatureHelp(help: SignatureHelpResult): JsonObject {
    val signatures = jsonArray()
    for (sig in help.signatures) {
        val item = jsonObject().put("label", sig.label)
        lspDocumentation(item, sig.docComment)
        val parameters = jsonArray()
        for (p in sig.params) {
            val param = jsonObject().put("label", p.label)
            if (!p.typeText.isEmpty()) param.put("documentation", p.typeText)
            parameters.add(param)
        }
        signatures.add(item.put("parameters", parameters))
    }
    return jsonObject()
        .put("signatures", signatures)
        .put("activeSignature", help.activeSignature)
        .put("activeParameter", help.activeParameter)
}

private fun lspWorkspaceEdit(s: WorkspaceSnapshot, edits: ArrayList<SpanEdit>): JsonObject {
    val changes = jsonObject()
    for (e in edits) {
        val src = s.diags.sourceOf(e.fileId) ?: continue
        val uri = s.fileUris[e.fileId]
        if (uri.isEmpty()) continue
        val group = changes.getArray(uri) ?: jsonArray()
        group.add(jsonObject().put("range", lspRange(src, e.span)).put("newText", e.newText))
        changes.put(uri, group)
    }
    return jsonObject().put("changes", changes)
}

// `context.only`: a requested kind also matches its sub-kinds (`source` asks for `source.fixAll`).
private fun lspKindWanted(only: JsonArray?, kind: String): Boolean {
    if (only == null || only.size() == 0) return true
    for (i in 0 until only.size()) {
        val want = only[i].asString() ?: continue
        if (kind == want || kind.startsWith(want + ".")) return true
    }
    return false
}

private fun lspCodeActions(
    s: WorkspaceSnapshot, fileId: Int, actions: ArrayList<CodeActionItem>, only: JsonArray?
): JsonArray {
    val result = jsonArray()
    for (a in actions) {
        if (!lspKindWanted(only, a.kind)) continue
        val item = jsonObject().put("title", a.title).put("kind", a.kind)
        item.put("isPreferred", a.isPreferred).put("edit", lspWorkspaceEdit(s, a.edits))
        result.add(item)
    }
    // The whole-file action `kit fmt --fix` also applies, whatever the requested range.
    val fixes = s.index.safeAutoFixes(fileId)
    if (!fixes.isEmpty() && lspKindWanted(only, "source.fixAll")) {
        val item = jsonObject().put("title", "Apply all safe fixes").put("kind", "source.fixAll")
        item.put("isPreferred", false).put("edit", lspWorkspaceEdit(s, fixes))
        result.add(item)
    }
    return result
}

private fun lspCodeLenses(s: WorkspaceSnapshot, src: SourceText): JsonArray {
    val result = jsonArray()
    for (lens in s.index.codeLenses(src.fileId)) {
        val args = jsonArray().add(s.fileUris[src.fileId]).add(lens.targetName)
        val cmd = jsonObject().put("title", lens.title).put("command", lens.command)
        cmd.put("arguments", args)
        result.add(jsonObject().put("range", lspRange(src, lens.span)).put("command", cmd))
    }
    return result
}

private fun lspInlayHints(src: SourceText, hints: ArrayList<InlayHintItem>): JsonArray {
    val result = jsonArray()
    for (h in hints) {
        val item = jsonObject().put("position", lspPosition(src.toLspPos(h.offset)))
        item.put("label", h.label).put("kind", h.kind)
        item.put("paddingLeft", h.paddingLeft).put("paddingRight", h.paddingRight)
        result.add(item)
    }
    return result
}

private fun lspWorkspaceSymbols(workspace: LspWorkspace, query: String): JsonArray {
    val result = jsonArray()
    val seen = HashSet<String>()
    val snapshots = workspace.symbolSnapshots()
    for (i in 0 until snapshots.size()) {
        val s = snapshots[i]
        for (d in s.index.workspaceSymbols(query)) {
            val location = lspLocation(s, d.nameSpan) ?: continue
            // File IDs differ across snapshots that share a dependency.
            if (!seen.add(location.toJson())) continue
            val item = jsonObject().put("name", d.name).put("kind", lspSymbolKind(d.kind))
            if (!d.containerName.isEmpty()) item.put("containerName", d.containerName)
            result.add(item.put("location", location))
        }
    }
    return result
}

private fun lspHighlights(src: SourceText, sites: ArrayList<HighlightSite>): JsonArray {
    val result = jsonArray()
    for (h in sites)
        result.add(jsonObject().put("range", lspRange(src, h.span)).put("kind", h.kind))
    return result
}

// Editors hide the lines after `startLine` through `endLine`, so a closing brace stays visible.
private fun lspFoldingRanges(src: SourceText, sites: ArrayList<FoldSite>): JsonArray {
    val result = jsonArray()
    val seen = HashSet<String>()
    for (site in sites) {
        val span = site.span
        if (!span.isValid() || span.len <= 0 || span.end() > src.bytes.size) continue
        val startLine = src.toLspPos(span.start).line
        var endLine = src.toLspPos(span.end()).line
        if (src.bytes[span.end() - 1].toInt() == '}'.code) endLine--
        if (endLine <= startLine || !seen.add("$startLine:$endLine")) continue
        val item = jsonObject().put("startLine", startLine).put("endLine", endLine)
        if (site.imports) item.put("kind", "imports")
        result.add(item)
    }
    return result
}

private fun lspCallItem(s: WorkspaceSnapshot, d: DefSite): JsonObject? {
    val src = s.diags.sourceOf(d.fileId) ?: return null
    val uri = s.fileUris[d.fileId]
    if (uri.isEmpty()) return null
    val item = jsonObject().put("name", d.name).put("kind", lspSymbolKind(d.kind))
    item.put("detail", d.signature).put("uri", uri)
    item.put("range", lspRange(src, d.fullSpan.merge(d.nameSpan)))
    return item.put("selectionRange", lspRange(src, d.nameSpan))
}

// Items carry no server state: the callable is found again from its name's position.
private fun lspCallHierarchyCalls(
    workspace: LspWorkspace, method: String, params: JsonObject
): JsonValue {
    val result = jsonArray()
    val item = params.getObject("item") ?: return result
    val uri = item.getString("uri") ?: return result
    val s = workspace.snapshot(uri) ?: return result
    val fileId = s.uriToFileId[uri] ?: return result
    val src = s.diags.sourceOf(fileId) ?: return result
    val offset =
        lspOffset(src, item.getObject("selectionRange")?.getObject("start") ?: return result)
    val d = s.index.callableAt(fileId, offset) ?: return result
    val incoming = method == "callHierarchy/incomingCalls"
    val edges = if (incoming) s.index.incomingCalls(d) else s.index.outgoingCalls(d)
    for (edge in edges) {
        val other = lspCallItem(s, edge.callable) ?: continue
        val ranges = jsonArray()
        for (site in edge.sites) {
            val siteSrc = s.diags.sourceOf(site.fileId) ?: continue
            ranges.add(lspRange(siteSrc, site))
        }
        // `fromRanges` are call sites inside the caller, whichever side of the edge that is.
        val call = jsonObject().put(if (incoming) "from" else "to", other)
        result.add(call.put("fromRanges", ranges))
    }
    return result
}

// Like call hierarchy, items carry no server state: the type is found again from its name's position.
private fun lspTypeHierarchyRelatives(
    workspace: LspWorkspace, method: String, params: JsonObject
): JsonValue {
    val result = jsonArray()
    val item = params.getObject("item") ?: return result
    val uri = item.getString("uri") ?: return result
    val s = workspace.snapshot(uri) ?: return result
    val fileId = s.uriToFileId[uri] ?: return result
    val src = s.diags.sourceOf(fileId) ?: return result
    val offset =
        lspOffset(src, item.getObject("selectionRange")?.getObject("start") ?: return result)
    val d = s.index.typeAt(fileId, offset) ?: return result
    val related =
        if (method == "typeHierarchy/supertypes") s.index.supertypesOf(d) else s.index.subtypesOf(d)
    for (other in related) {
        val next = lspCallItem(s, other) ?: continue
        result.add(next)
    }
    return result
}

internal fun lspRequestV2(
    workspace: LspWorkspace, method: String, params: JsonObject
): LspInvalidParams!JsonValue? {
    if (method == "workspace/symbol")
        return lspWorkspaceSymbols(workspace, params.getString("query") ?: "")
    if (method == "typeHierarchy/supertypes" || method == "typeHierarchy/subtypes")
        return lspTypeHierarchyRelatives(workspace, method, params)
    if (method == "callHierarchy/incomingCalls" || method == "callHierarchy/outgoingCalls")
        return lspCallHierarchyCalls(workspace, method, params)
    // Reject unknown methods before looking up a document, even for empty params.
    if (method != "textDocument/completion" && method != "textDocument/signatureHelp" &&
        method != "textDocument/references" && method != "textDocument/prepareRename" &&
        method != "textDocument/rename" && method != "textDocument/inlayHint" &&
        method != "textDocument/codeAction" && method != "textDocument/codeLens" &&
        method != "textDocument/typeDefinition" && method != "textDocument/implementation" &&
        method != "textDocument/documentHighlight" && method != "textDocument/foldingRange" &&
        method != "textDocument/prepareCallHierarchy" &&
        method != "textDocument/prepareTypeHierarchy")
        return null

    val uri = params.getObject("textDocument")?.getString("uri") ?: return JsonNull()
    val s = workspace.snapshot(uri) ?: return JsonNull()
    val fileId = s.uriToFileId[uri] ?: return JsonNull()
    val src = s.diags.sourceOf(fileId) ?: return JsonNull()
    if (method == "textDocument/codeLens") return lspCodeLenses(s, src)
    if (method == "textDocument/foldingRange")
        return lspFoldingRanges(src, s.index.foldingRanges(fileId))
    if (method == "textDocument/inlayHint" || method == "textDocument/codeAction") {
        val range = params.getObject("range") ?: return jsonArray()
        val start = lspOffset(src, range.getObject("start") ?: return jsonArray())
        val end = lspOffset(src, range.getObject("end") ?: return jsonArray())
        if (method == "textDocument/inlayHint")
            return lspInlayHints(src, s.index.inlayHints(fileId, start, end))
        val only = params.getObject("context")?.getArray("only")
        return lspCodeActions(s, fileId, s.index.codeActions(fileId, start, end, s.diags), only)
    }

    val offset = lspOffset(src, params.getObject("position") ?: return JsonNull())
    if (method == "textDocument/documentHighlight")
        return lspHighlights(src, s.index.highlightsAt(fileId, offset))
    if (method == "textDocument/prepareCallHierarchy") {
        val items = jsonArray()
        val d = s.index.callableAt(fileId, offset) ?: return items
        val item = lspCallItem(s, d) ?: return items
        return items.add(item)
    }
    if (method == "textDocument/prepareTypeHierarchy") {
        val items = jsonArray()
        val d = s.index.typeAt(fileId, offset) ?: return items
        val item = lspCallItem(s, d) ?: return items
        return items.add(item)
    }
    if (method == "textDocument/completion")
        return lspCompletion(src, s.index.completionsAt(fileId, offset))
    if (method == "textDocument/signatureHelp") {
        val help = s.index.signatureHelpAt(fileId, offset) ?: return JsonNull()
        return lspSignatureHelp(help)
    }
    if (method == "textDocument/prepareRename") {
        val pr = s.index.prepareRenameAt(fileId, offset) ?: return JsonNull()
        return jsonObject().put("range", lspRange(src, pr.span)).put("placeholder", pr.placeholder)
    }
    if (method == "textDocument/rename") {
        val name = params.getString("newName") ?: return LspInvalidParams("Missing newName")
        val renamed = s.index.renameAt(fileId, offset, name)
        if (!renamed.error.isEmpty()) return LspInvalidParams(renamed.error)
        return lspWorkspaceEdit(s, renamed.edits)
    }
    if (method == "textDocument/typeDefinition") {
        val target = s.index.typeDefinitionAt(fileId, offset) ?: return JsonNull()
        return lspLocation(s, target.nameSpan) ?: return JsonNull()
    }
    val result = jsonArray()
    val seen = HashSet<Span>()
    if (method == "textDocument/references") {
        val target = s.index.definitionAt(fileId, offset) ?: return result
        val includeDecl = params.getObject("context")?.getBool("includeDeclaration") ?: true
        for (span in s.index.referencesOf(target.id, includeDecl)) {
            if (!seen.add(span)) continue
            val location = lspLocation(s, span) ?: continue
            result.add(location)
        }
    } else {
        for (d in s.index.implementationsAt(fileId, offset)) {
            if (!seen.add(d.nameSpan)) continue
            val location = lspLocation(s, d.nameSpan) ?: continue
            result.add(location)
        }
    }
    return result
}
