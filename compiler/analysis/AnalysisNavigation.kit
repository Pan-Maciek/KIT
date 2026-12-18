// Editor navigation built on the index: document highlights, folding ranges, call hierarchy and
// type hierarchy.
// `kit query callers` shares the caller helpers, so the CLI and the language server agree.

import kit.collection.*
import kit.core.*

/// An occurrence of the symbol under the cursor. `kind` follows LSP: 1 text, 2 read, 3 write.
class HighlightSite(val span: Span, val kind: Int)

/// A foldable region. `imports` marks the import block.
class FoldSite(val span: Span, val imports: Boolean)

/// A callable that calls, or is called by, the one asked about, with the call sites involved.
class CallHierarchyEdge(val callable: DefSite, val sites: ArrayList<Span>)

internal fun analysisIsCallable(k: AnalysisSymKind): Boolean =
    k == AnalysisSymKind.Function || k == AnalysisSymKind.Method ||
        k == AnalysisSymKind.ConstructorFun

// Declarations whose body or initializer can contain a use.
internal fun analysisIsCaller(k: AnalysisSymKind): Boolean =
    analysisIsCallable(k) || k == AnalysisSymKind.Property || k == AnalysisSymKind.Global

internal fun analysisInImport(index: AnalysisIndex, s: Span): Boolean {
    val file = index.files[s.fileId] ?: return false
    for (imp in file.imports) if (s.start >= imp.span.start && s.start < imp.span.end()) return true
    return false
}

// The innermost function, method, constructor, property or global whose declaration encloses `s`.
internal fun analysisEnclosing(callables: ArrayList<DefSite>, s: Span): DefSite? {
    var best: DefSite? = null
    for (c in callables) {
        val full = c.fullSpan
        if (s.start < full.start || s.end() > full.end()) continue
        if (best == null || full.len < best.fullSpan.len) best = c
    }
    return best
}

// Fills the lists of the files already in `byFile` with their callers.
private fun addCallers(index: AnalysisIndex, byFile: HashMap<Int, ArrayList<DefSite>>) {
    for (c in index.defs) {
        if (!analysisIsCaller(c.kind)) continue
        val list = byFile[c.fileId] ?: continue
        list.add(c)
    }
}

internal fun analysisHighlights(
    index: AnalysisIndex, fileId: Int, offset: Int
): ArrayList<HighlightSite> {
    val out = ArrayList<HighlightSite>()
    val d = index.definitionAt(fileId, offset) ?: return out
    val seen = HashSet<Span>()
    if (d.fileId == fileId && seen.add(d.nameSpan)) {
        val variable =
            d.kind == AnalysisSymKind.Local || d.kind == AnalysisSymKind.Global ||
                d.kind == AnalysisSymKind.Property
        out.add(HighlightSite(d.nameSpan, if (variable) 3 else 1))
    }
    for (r in index.refs) {
        if (r.symId != d.id || r.span.fileId != fileId || !seen.add(r.span)) continue
        out.add(HighlightSite(r.span, if (r.isWrite) 3 else 2))
    }
    sourceOrder(out, { h -> h.span })
    return out
}

internal fun analysisFolds(index: AnalysisIndex, fileId: Int): ArrayList<FoldSite> {
    val out = ArrayList<FoldSite>()
    val items = ArrayList<DefSite>()
    for (d in index.defs) {
        if (d.fileId != fileId || isAnalysisLocal(d.kind)) continue
        items.add(d)
    }
    sourceOrder(items, { d -> d.nameSpan })
    for (d in items) out.add(FoldSite(d.fullSpan.merge(d.nameSpan), false))
    val file = index.files[fileId]
    if (file != null && !file.imports.isEmpty()) {
        var all = file.imports[0].span
        for (imp in file.imports) all = all.merge(imp.span)
        out.add(FoldSite(all, true))
    }
    return out
}

/// The function, method or constructor named at `offset`, if any.
internal fun analysisCallableAt(index: AnalysisIndex, fileId: Int, offset: Int): DefSite? {
    val d = index.definitionAt(fileId, offset) ?: return null
    return if (analysisIsCallable(d.kind)) d else null
}

internal fun analysisIncomingCalls(index: AnalysisIndex, d: DefSite): ArrayList<CallHierarchyEdge> {
    val sites = ArrayList<Span>()
    val seen = HashSet<Span>()
    val callables = HashMap<Int, ArrayList<DefSite>>()
    for (r in index.refs) {
        if (r.symId != d.id || analysisInImport(index, r.span) || !seen.add(r.span)) continue
        sites.add(r.span)
        if (r.span.fileId !in callables) callables[r.span.fileId] = ArrayList<DefSite>()
    }
    sourceOrder(sites, { s -> s })
    addCallers(index, callables)
    val out = ArrayList<CallHierarchyEdge>()
    val byCaller = HashMap<Int, CallHierarchyEdge>()
    for (s in sites) {
        val caller = analysisEnclosing(callables[s.fileId] ?: continue, s) ?: continue
        var edge = byCaller[caller.id]
        if (edge == null) {
            edge = CallHierarchyEdge(caller, ArrayList<Span>())
            byCaller[caller.id] = edge
            out.add(edge)
        }
        edge.sites.add(s)
    }
    return out
}

internal fun analysisOutgoingCalls(index: AnalysisIndex, d: DefSite): ArrayList<CallHierarchyEdge> {
    val callables = HashMap<Int, ArrayList<DefSite>>()
    val here = ArrayList<DefSite>()
    callables[d.fileId] = here
    addCallers(index, callables)
    val full = d.fullSpan
    val sites = ArrayList<RefSite>()
    val seen = HashSet<Span>()
    for (r in index.refs) {
        val s = r.span
        if (s.fileId != d.fileId || s.start < full.start || s.end() > full.end() || !seen.add(s))
            continue
        if (analysisInImport(index, s)) continue
        sites.add(r)
    }
    sourceOrder(sites, { r -> r.span })
    val out = ArrayList<CallHierarchyEdge>()
    val byTarget = HashMap<Int, CallHierarchyEdge>()
    for (r in sites) {
        val target = index.defById(r.symId) ?: continue
        if (!analysisIsCallable(target.kind)) continue
        // Uses inside a nested declaration belong to that declaration.
        val owner = analysisEnclosing(here, r.span) ?: continue
        if (owner.id != d.id) continue
        var edge = byTarget[target.id]
        if (edge == null) {
            edge = CallHierarchyEdge(target, ArrayList<Span>())
            byTarget[target.id] = edge
            out.add(edge)
        }
        edge.sites.add(r.span)
    }
    return out
}

/// The class, struct, trait, enum or object named at `offset`, if any.
internal fun analysisTypeAt(index: AnalysisIndex, fileId: Int, offset: Int): DefSite? {
    val d = index.definitionAt(fileId, offset) ?: return null
    return if (isAnalysisType(d.kind)) d else null
}

private fun typeNamed(index: AnalysisIndex, name: String): DefSite? {
    for (d in index.defs) if (isAnalysisType(d.kind) && d.qualifiedName == name) return d
    return null
}

// `index.ancestors` holds every ancestor, not only the direct ones. Keep a name only if none of the
// others sits between it and `anchor`: `up` looks for the parents of `anchor`, else its children.
private fun directRelatives(index: AnalysisIndex, anchor: String, up: Boolean): ArrayList<DefSite> {
    val names = ArrayList<String>()
    for (pair in index.ancestors.toList()) {
        if (up && pair.child == anchor) names.add(pair.parent)
        if (!up && pair.parent == anchor) names.add(pair.child)
    }
    val out = ArrayList<DefSite>()
    for (name in names) {
        var indirect = false
        for (other in names) {
            if (other == name) continue
            if (if (up) (other, name) in index.ancestors else (name, other) in index.ancestors)
                indirect = true
        }
        val d = typeNamed(index, name) ?: continue
        // Every class implicitly has `Any`.
        if (indirect || d.isStdlib && d.qualifiedName == "kit.core.Any") continue
        out.add(d)
    }
    sourceOrder(out, { d -> d.nameSpan })
    return out
}

/// The traits a type implements directly.
internal fun analysisSupertypes(index: AnalysisIndex, d: DefSite): ArrayList<DefSite> =
    directRelatives(index, d.qualifiedName, true)

/// The types that implement a trait directly.
internal fun analysisSubtypes(index: AnalysisIndex, d: DefSite): ArrayList<DefSite> =
    directRelatives(index, d.qualifiedName, false)
