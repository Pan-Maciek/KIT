import kit.collection.*
import kit.core.*

class SpanEdit(val fileId: Int, val span: Span, val newText: String)
class PrepareRenameResult(val span: Span, val placeholder: String)
class RenameResult(val edits: ArrayList<SpanEdit>, val error: String)

private fun boundary(text: String, offset: Int): Boolean =
    offset == text.length || (text.byteAt(offset).toInt() and 192) != 128

// Resolve conflicts right-to-left, then copy each unchanged byte at most once.
fun applySpanEdits(text: String, edits: ArrayList<SpanEdit>, fileId: Int): String {
    val valid = ArrayList<SpanEdit>()
    for (e in edits) {
        val s = e.span
        if (e.fileId != fileId || s.fileId != fileId || !s.isValid() || s.start > text.length ||
            s.len < 0 || s.len > text.length - s.start) continue
        if (boundary(text, s.start) && boundary(text, s.end())) valid.add(e)
    }
    sourceOrder(valid, { e -> e.span })
    val chosen = ArrayList<SpanEdit>()
    var i = valid.size()
    var limit = text.length
    while (i > 0) {
        i--
        val e = valid[i]
        if (e.span.end() > limit || (!chosen.isEmpty() && e.span.start == limit)) continue
        chosen.add(e)
        limit = e.span.start
    }
    if (chosen.isEmpty()) return text
    val sb = StringBuilder()
    var pos = 0
    while (!chosen.isEmpty()) {
        val e = chosen.pop()
        sb.append(text.substring(pos, e.span.start)).append(e.newText)
        pos = e.span.end()
    }
    return sb.append(text.substring(pos)).toString()
}

private fun writtenName(index: AnalysisIndex, s: Span, name: String): Boolean {
    val src = index.sources[s.fileId] ?: return false
    return s.isValid() && s.len == name.length && s.end() <= src.bytes.size && src.slice(s).equalsString(name)
}

internal fun analysisPrepareRename(index: AnalysisIndex, fileId: Int, offset: Int): PrepareRenameResult? {
    val d = index.definitionAt(fileId, offset) ?: return null
    if (d.isStdlib || !writtenName(index, d.nameSpan, d.name)) return null
    if (fileId == d.fileId && offset in d.nameSpan.start..<d.nameSpan.end())
        return PrepareRenameResult(d.nameSpan, d.name)
    for (r in index.refs) if (r.symId == d.id && r.span.fileId == fileId &&
        offset in r.span.start..<r.span.end() && writtenName(index, r.span, d.name))
        return PrepareRenameResult(r.span, d.name)
    return null
}

private fun validRename(name: String): Boolean {
    if (name.isEmpty() || name == "_" || isSoftDeclWord(name) || name == "import" || name == "catch") return false
    val tokens = lexBytes(name.toByteArray(), Diagnostics(), 0)
    return tokens.size() == 2 && tokens[0].kind == Tk.Ident && tokens[0].text == name
}

private fun encloses(scope: Span, site: Span): Boolean =
    scope.fileId == site.fileId && site.start >= scope.start && site.start < scope.end()

internal fun renameCollision(index: AnalysisIndex, d: DefSite, other: DefSite): Boolean {
    val scope = index.scopes[d.nameSpan]
    val peer = index.scopes[other.nameSpan]
    if (scope != null && peer != null) return encloses(scope, peer) || encloses(peer, scope)
    if (scope == null && peer == null) {
        if (d.containerName == other.containerName) return true
        if (!isAnalysisTop(d.kind) && !isAnalysisTop(other.kind))
            return analysisInherits(index, d.containerName, other.containerName) ||
                analysisInherits(index, other.containerName, d.containerName)
        if (!isAnalysisTop(d.kind) || !isAnalysisTop(other.kind)) return false
        for (r in index.refs) if (r.symId == d.id) {
            val file = index.files[r.span.fileId] ?: continue
            if (analysisVisibleName(file, other) == other.name && analysisAccessible(index, other, r.span.fileId, ""))
                return true
        }
        return false
    }
    // A reference in either direction can change binding when a local starts shadowing a member or global.
    val localScope = scope ?: peer ?: return false
    val outer = if (scope != null) other else d
    for (r in index.refs) if (r.symId == outer.id && encloses(localScope, r.span)) return true
    return false
}

// A dispatch slot has one spelling across the trait, its subtraits and all implementations.
private fun renameFamily(index: AnalysisIndex, d: DefSite): ArrayList<DefSite> {
    val family = ArrayList<DefSite>()
    family.add(d)
    if (d.kind != AnalysisSymKind.Method && d.kind != AnalysisSymKind.Property) return family
    val names = HashSet<Span>()
    names.add(d.nameSpan)
    var i = 0
    while (i < family.size()) {
        val loc = family[i].nameSpan
        i++
        for (base in index.implementations.keys()) {
            val sites = index.implementations[base] ?: continue
            if (base != loc && loc !in sites) continue
            val decl = index.atLocation(base) ?: continue
            if (names.add(base)) family.add(decl)
            for (s in sites) {
                val impl = index.atLocation(s) ?: continue
                if (names.add(s)) family.add(impl)
            }
        }
    }
    return family
}

// A single import can introduce several overloads. Split it when both spellings
// remain in use, even if the M2 import reference pointed at another overload.
private fun overloadImports(index: AnalysisIndex, d: DefSite, name: String, edits: ArrayList<SpanEdit>,
                            seen: HashSet<Span>): Boolean {
    if (d.kind != AnalysisSymKind.Function || d.containerName.isEmpty()) return true
    val siblings = HashSet<Int>()
    for (peer in index.defs) if (peer.kind == d.kind && peer.qualifiedName == d.qualifiedName &&
        peer.id != d.id) siblings.add(peer.id)
    if (siblings.isEmpty()) return true
    val targetFiles = HashSet<Int>()
    val siblingFiles = HashSet<Int>()
    val paths = HashMap<Int, ArrayList<Span>>()
    for (r in index.refs) {
        if (r.symId != d.id && r.symId !in siblings) continue
        val s = r.span
        val file = index.files[s.fileId] ?: continue
        var imported = false
        for (imp in file.imports) if (encloses(imp.span, s)) {
            imported = true
            seen.add(s)
            if (!imp.star && imp.path == d.qualifiedName && writtenName(index, s, d.name)) {
                var sites = paths[s.fileId]
                if (sites == null) {
                    sites = ArrayList<Span>()
                    paths[s.fileId] = sites
                }
                sites.add(s)
            }
        }
        if (!imported) {
            if (r.symId == d.id) targetFiles.add(s.fileId) else siblingFiles.add(s.fileId)
        }
    }
    for (id in paths.keys()) {
        if (id !in targetFiles) continue
        val sites = paths[id] ?: continue
        if (id !in siblingFiles) {
            for (s in sites) edits.add(SpanEdit(id, s, name))
        } else {
            val file = index.files[id] ?: continue
            for (imp in file.imports) if (imp.path == d.qualifiedName && !imp.alias.isEmpty()) return false
            val at = file.imports.last().span.end()
            edits.add(SpanEdit(id, Span(id, at, 0), "\nimport ${d.containerName}.$name"))
        }
    }
    return true
}

internal fun analysisRename(index: AnalysisIndex, fileId: Int, offset: Int, name: String): RenameResult {
    val edits = ArrayList<SpanEdit>()
    if (!validRename(name)) return RenameResult(edits, "invalid identifier '$name'")
    if (index.prepareRenameAt(fileId, offset) == null) return RenameResult(edits, "cannot rename this symbol")
    val d = index.definitionAt(fileId, offset) ?: return RenameResult(edits, "cannot rename this symbol")
    if (name == d.name) return RenameResult(edits, "")
    val family = renameFamily(index, d)
    val ids = HashSet<Int>()
    for (def in family) {
        if (def.isStdlib) return RenameResult(edits, "cannot rename a standard library member")
        ids.add(def.id)
        for (other in index.defs) if (other.name == name && renameCollision(index, def, other))
            return RenameResult(edits, "cannot rename '${d.name}': '$name' already exists in scope")
    }
    val seen = HashSet<Span>()
    if (isAnalysisTop(d.kind)) for (r in index.refs) if (r.symId == d.id) {
        val file = index.files[r.span.fileId] ?: continue
        for (imp in file.imports) {
            if (imp.star && encloses(imp.span, r.span)) seen.add(r.span)
            if (imp.alias == name && imp.path != d.qualifiedName)
                return RenameResult(edits, "cannot rename '${d.name}': '$name' already exists in scope")
        }
    }
    if (!overloadImports(index, d, name, edits, seen))
        return RenameResult(ArrayList<SpanEdit>(), "cannot split an aliased import shared by multiple overloads")
    for (def in family) edits.add(SpanEdit(def.fileId, def.nameSpan, name))
    if (d.kind == AnalysisSymKind.ConstructorFun && d.name == "new") {
        for (file in index.files.values()) for (call in file.calls.values()) {
            if (call.target != d.nameSpan || writtenName(index, call.name, "new")) continue
            val s = call.name
            edits.add(SpanEdit(s.fileId, Span(s.fileId, s.end(), 0), ".$name"))
        }
    }
    for (r in index.refs) {
        val s = r.span
        // Alias uses, wildcard package references and implicit constructor names are not the declared name.
        if (r.symId !in ids || !writtenName(index, s, d.name) || !seen.add(s)) continue
        val prop = index.shorthand[s]
        val replacement = if (prop == null) name else if ((index.atLocation(prop)?.id ?: 0) in ids)
            "$name = ${d.name}" else "${d.name} = $name"
        edits.add(SpanEdit(s.fileId, s, replacement))
    }
    return RenameResult(edits, "")
}
