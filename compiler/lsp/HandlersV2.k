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

private fun lspCompletion(candidates: ArrayList<CompletionCandidate>): JsonObject {
    val items = jsonArray()
    for (c in candidates) {
        val item = jsonObject().put("label", c.label).put("kind", c.kind).put("detail", c.detail)
        item.put("insertText", c.insertText).put("sortText", c.sortKey)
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

private fun lspCodeActions(s: WorkspaceSnapshot, actions: ArrayList<CodeActionItem>): JsonArray {
    val result = jsonArray()
    for (a in actions) {
        val item = jsonObject().put("title", a.title).put("kind", a.kind)
        item.put("isPreferred", a.isPreferred).put("edit", lspWorkspaceEdit(s, a.edits))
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

internal fun lspRequestV2(
    workspace: LspWorkspace, method: String, params: JsonObject
): LspInvalidParams!JsonValue? {
    if (method == "workspace/symbol")
        return lspWorkspaceSymbols(workspace, params.getString("query") ?: "")
    // Reject unknown methods before looking up a document, even for empty params.
    if (method != "textDocument/completion" && method != "textDocument/signatureHelp" &&
        method != "textDocument/references" && method != "textDocument/prepareRename" &&
        method != "textDocument/rename" && method != "textDocument/inlayHint" &&
        method != "textDocument/codeAction" && method != "textDocument/codeLens" &&
        method != "textDocument/typeDefinition" && method != "textDocument/implementation")
        return null

    val uri = params.getObject("textDocument")?.getString("uri") ?: return JsonNull()
    val s = workspace.snapshot(uri) ?: return JsonNull()
    val fileId = s.uriToFileId[uri] ?: return JsonNull()
    val src = s.diags.sourceOf(fileId) ?: return JsonNull()
    if (method == "textDocument/codeLens") return lspCodeLenses(s, src)
    if (method == "textDocument/inlayHint" || method == "textDocument/codeAction") {
        val range = params.getObject("range") ?: return jsonArray()
        val start = lspOffset(src, range.getObject("start") ?: return jsonArray())
        val end = lspOffset(src, range.getObject("end") ?: return jsonArray())
        if (method == "textDocument/inlayHint")
            return lspInlayHints(src, s.index.inlayHints(fileId, start, end))
        return lspCodeActions(s, s.index.codeActions(fileId, start, end, s.diags))
    }

    val offset = lspOffset(src, params.getObject("position") ?: return JsonNull())
    if (method == "textDocument/completion")
        return lspCompletion(s.index.completionsAt(fileId, offset))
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
