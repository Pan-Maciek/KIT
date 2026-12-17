import kit.collection.*
import kit.core.*

private fun covers(s: Span, fileId: Int, offset: Int): Boolean =
    s.fileId == fileId && offset in s.start..<s.end()

internal fun analysisDefinition(index: AnalysisIndex, fileId: Int, offset: Int): DefSite? {
    for (d in index.defs) if (covers(d.nameSpan, fileId, offset)) return d
    for (r in index.refs) if (covers(r.span, fileId, offset)) return index.defById(r.symId)
    return null
}

internal fun analysisHover(index: AnalysisIndex, fileId: Int, offset: Int): HoverInfo? {
    var site: ExprTypeSite? = null
    for (e in index.exprTypes) {
        if (covers(e.span, fileId, offset) && (site == null || e.span.len < site.span.len)) site = e
    }
    for (d in index.defs) {
        if (covers(d.nameSpan, fileId, offset)) return HoverInfo(d.nameSpan, d.signature, d.docComment, d.errorSetText)
    }
    for (r in index.refs) {
        if (!covers(r.span, fileId, offset)) continue
        val d = index.defById(r.symId) ?: continue
        val errors = if (site != null && site.span == r.span && !site.errorSetText.isEmpty()) site.errorSetText
                     else d.errorSetText
        return HoverInfo(r.span, d.signature, d.docComment, errors)
    }
    if (site == null) return null
    return HoverInfo(site.span, site.typeText, "", site.errorSetText)
}

// Stable merge sort. Files can have thousands of tokens, with definitions and uses arriving separately.
internal fun <T> sourceOrder(items: ArrayList<T>, span: (T) -> Span) {
    var width = 1
    val tmp = ArrayList<T>()
    val n = items.size()
    while (width < n) {
        tmp.clear()
        var start = 0
        while (start < n) {
            val mid = start + width
            val end = mid + width
            var i = start
            var j = mid
            while (i < mid && i < n && j < end && j < n) {
                val a = span(items[i])
                val b = span(items[j])
                if (a.start < b.start || (a.start == b.start && a.len <= b.len)) {
                    tmp.add(items[i])
                    i++
                } else {
                    tmp.add(items[j])
                    j++
                }
            }
            while (i < mid && i < n) {
                tmp.add(items[i])
                i++
            }
            while (j < end && j < n) {
                tmp.add(items[j])
                j++
            }
            start = end
        }
        for (i in 0 until n) items[i] = tmp[i]
        width *= 2
    }
}

internal fun analysisSymbols(index: AnalysisIndex, fileId: Int): ArrayList<DocSymbol> {
    val items = ArrayList<DefSite>()
    for (d in index.defs) {
        if (d.fileId != fileId || d.kind == AnalysisSymKind.Parameter || d.kind == AnalysisSymKind.Local ||
            d.kind == AnalysisSymKind.TypeParam) continue
        items.add(d)
    }
    sourceOrder(items, { d -> d.nameSpan })
    val out = ArrayList<DocSymbol>()
    val parents = HashMap<String, DocSymbol>()
    for (d in items) {
        val symbol = DocSymbol(d.name, d.signature, d.kind, d.fullSpan.merge(d.nameSpan), d.nameSpan,
            ArrayList<DocSymbol>())
        val parent = parents[d.containerName]
        if (parent == null) {
            out.add(symbol)
            parents[d.qualifiedName] = symbol
        } else parent.children.add(symbol)
    }
    return out
}

// Keep these indices in sync with the legend advertised by kit lsp.
private fun tokenKind(k: AnalysisSymKind): Int = when (k) {
    AnalysisSymKind.TypeAlias, AnalysisSymKind.ErrorSet -> 1
    AnalysisSymKind.Class, AnalysisSymKind.Object, AnalysisSymKind.ErrorObject, AnalysisSymKind.ErrorClass -> 2
    AnalysisSymKind.Struct -> 3
    AnalysisSymKind.Trait -> 4
    AnalysisSymKind.Enum -> 5
    AnalysisSymKind.EnumMember -> 6
    AnalysisSymKind.TypeParam -> 7
    AnalysisSymKind.Function -> 8
    AnalysisSymKind.Method, AnalysisSymKind.ConstructorFun -> 9
    AnalysisSymKind.Property -> 10
    AnalysisSymKind.Global, AnalysisSymKind.Local -> 11
    AnalysisSymKind.Parameter -> 12
}

private fun symbolToken(d: DefSite, s: Span, flags: Int): SemToken {
    var mods = flags
    if (!d.isMutable) mods = mods or 4
    if (d.isStdlib) mods = mods or 8
    return SemToken(s, tokenKind(d.kind), mods)
}

internal fun analysisTokens(index: AnalysisIndex, fileId: Int): ArrayList<SemToken> {
    val items = ArrayList<SemToken>()
    val source = index.sources[fileId] ?: return items
    for (d in index.defs) if (d.fileId == fileId) items.add(symbolToken(d, d.nameSpan, 3))
    for (r in index.refs) {
        if (r.span.fileId != fileId) continue
        val d = index.defById(r.symId) ?: continue
        items.add(symbolToken(d, r.span, if (r.isWrite) 16 else 0))
    }
    for (t in index.extraTokens) if (t.span.fileId == fileId) items.add(t)
    sourceOrder(items, { t -> t.span })
    val out = ArrayList<SemToken>()
    var end = 0
    for (t in items) {
        val s = t.span
        if (!s.isValid() || s.start < end || s.len <= 0 || s.end() > source.bytes.size) continue
        if (source.lineCol(s.start).line != source.lineCol(s.end()).line) continue
        out.add(t)
        end = s.end()
    }
    return out
}

class InlayHintItem(val offset: Int, val label: String, val kind: Int, val paddingLeft: Boolean, val paddingRight: Boolean)
class CodeLensItem(val span: Span, val title: String, val command: String, val targetName: String)

internal fun analysisHints(index: AnalysisIndex, fileId: Int, start: Int, end: Int): ArrayList<InlayHintItem> {
    val result = ArrayList<InlayHintItem>()
    val file = index.files[fileId] ?: return result
    for (h in file.hints) if (h.offset in start..end) result.add(h)
    // Parameter names (kind 2) in front of arguments, except a lambda or a name that already says it.
    for (group in file.callArgs) {
        val sig = index.signatures[group.target] ?: continue
        for (i in 0 until group.args.size()) {
            if (i >= sig.params.size()) break
            val arg = group.args[i]
            val name = sig.params[i].label
            if (arg.offset !in start..end || arg.lambda || name.isEmpty() || arg.name == name)
                continue
            result.add(InlayHintItem(arg.offset, "$name:", 2, false, true))
        }
    }
    sourceOrder(result, { h -> Span(fileId, h.offset, 0) })
    return result
}

internal fun isAnalysisType(k: AnalysisSymKind): Boolean = when (k) {
    AnalysisSymKind.Class, AnalysisSymKind.Object, AnalysisSymKind.Trait, AnalysisSymKind.Struct, AnalysisSymKind.Enum,
    AnalysisSymKind.ErrorClass, AnalysisSymKind.ErrorObject -> true
    else -> false
}

internal fun isAnalysisTop(k: AnalysisSymKind): Boolean = isAnalysisType(k) ||
    k == AnalysisSymKind.Function || k == AnalysisSymKind.Global ||
    k == AnalysisSymKind.TypeAlias || k == AnalysisSymKind.ErrorSet

internal fun isAnalysisLocal(k: AnalysisSymKind): Boolean = k == AnalysisSymKind.Local ||
    k == AnalysisSymKind.Parameter || k == AnalysisSymKind.TypeParam

internal fun analysisTypeDefinition(index: AnalysisIndex, fileId: Int, offset: Int): DefSite? {
    val d = index.definitionAt(fileId, offset)
    if (d != null && isAnalysisType(d.kind)) return d
    for (e in index.exprTypes) if (covers(e.span, fileId, offset)) {
        val target = index.typeTargets[e.span]
        if (target != null) return index.atLocation(target)
    }
    if (d == null) return null
    return index.atLocation(index.typeTargets[d.nameSpan] ?: return null)
}

internal fun analysisImplementations(index: AnalysisIndex, fileId: Int, offset: Int): ArrayList<DefSite> {
    val out = ArrayList<DefSite>()
    val d = index.definitionAt(fileId, offset) ?: return out
    val sites = index.implementations[d.nameSpan] ?: return out
    for (s in sites) {
        val impl = index.atLocation(s) ?: continue
        out.add(impl)
    }
    return out
}

// The lexer accepts ASCII identifiers.
internal fun analysisLower(text: String): String {
    val sb = StringBuilder()
    for (i in 0 until text.length) {
        val b = text.byteAt(i).toInt()
        sb.appendByte((if (b in 65..90) b + 32 else b).toUByte())
    }
    return sb.toString()
}

internal fun analysisWorkspaceSymbols(index: AnalysisIndex, query: String): ArrayList<DefSite> {
    val out = ArrayList<DefSite>()
    val q = analysisLower(query)
    for (d in index.defs) {
        if (d.isStdlib || isAnalysisLocal(d.kind) || d.kind == AnalysisSymKind.EnumMember) continue
        if (q.isEmpty() || analysisLower(d.name).contains(q)) out.add(d)
    }
    return out
}

internal fun analysisAccessible(index: AnalysisIndex, d: DefSite, fileId: Int, owner: String): Boolean {
    if (d.nameSpan in index.privateNames) {
        return if (isAnalysisTop(d.kind)) fileId == d.fileId else owner == d.containerName
    }
    if (d.nameSpan in index.protectedNames && !analysisInherits(index, owner, d.containerName)) return false
    val from = index.files[fileId]?.module ?: 0
    val to = index.files[d.fileId]?.module ?: 0
    return from == to || (d.nameSpan !in index.internalNames && (from, to) in index.visibleModules)
}

internal fun analysisInherits(index: AnalysisIndex, child: String, parent: String): Boolean =
    child == parent || (child, parent) in index.ancestors
