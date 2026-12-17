// Editor data is a snapshot. No checker, AST, or instantiated symbols escape the builder.

import kit.collection.*

import kit.core.*

enum class AnalysisSymKind {
    Class, Object, Trait, Struct, Enum, EnumMember, ErrorObject, ErrorClass, ErrorSet,
    TypeAlias, Function, Method, ConstructorFun, Property, Global, Parameter, Local, TypeParam
}

class DefSite(
    val id: Int,
    val kind: AnalysisSymKind,
    val name: String,
    val qualifiedName: String,
    val fileId: Int,
    val nameSpan: Span,
    val fullSpan: Span,
    val docComment: String,
    val signature: String,
    val typeText: String,
    val errorSetText: String,
    val containerName: String,
    val isMutable: Boolean,
    val isStdlib: Boolean
)

class RefSite(val span: Span, val symId: Int, val isWrite: Boolean)
class ExprTypeSite(val span: Span, val typeText: String, val errorSetText: String)
class HoverInfo(val span: Span, val signature: String, val docComment: String, val errorSetText: String)

class DocSymbol(
    val name: String,
    val detail: String,
    val kind: AnalysisSymKind,
    val range: Span,
    val selectionRange: Span,
    val children: ArrayList<DocSymbol>
)

class SemToken(val span: Span, val tokenType: Int, val modifiers: Int)

// Source spans are stable across instantiations and across the two passes of the builder.
internal class ImportSite(val span: Span, val path: String, val alias: String, val star: Boolean)
internal class HandlerSite(val span: Span, val errors: ArrayList<Span>)
internal class ReceiverSite(val target: Span, val builtin: SemTypeKind)
internal class CallSite(val start: Span, val name: Span, val target: Span, val closure: SigInfo?)
// The written arguments of one call: where each starts, its name if it is a plain name, and whether
// it is a lambda. `target` is the callee's name span, to find its parameter names later.
internal class ArgSite(val offset: Int, val name: String, val lambda: Boolean)
internal class CallArgs(val target: Span, val args: ArrayList<ArgSite>)
internal class AnalysisFile(val pkg: String, val packageLoc: Span, val module: Int) {
    val callArgs = ArrayList<CallArgs>()
    val imports = ArrayList<ImportSite>()
    val hints = ArrayList<InlayHintItem>()
    val lenses = ArrayList<CodeLensItem>()
    val handlers = ArrayList<HandlerSite>()
    val calls = HashMap<Int, CallSite>()
    val receivers = HashMap<Int, ReceiverSite>()
    val fixes = ArrayList<AnalysisFix>()
    val stubs = ArrayList<TraitStub>()
}

class AnalysisIndex {
    internal val files = HashMap<Int, AnalysisFile>()
    internal val visibleModules = HashSet<(from: Int, to: Int)>()
    internal val byLocation = HashMap<Span, Int>()
    internal val scopes = HashMap<Span, Span>()
    internal val typeTargets = HashMap<Span, Span>()
    internal val ancestors = HashSet<(child: String, parent: String)>()
    internal val implementations = HashMap<Span, ArrayList<Span>>()
    internal val signatures = HashMap<Span, SigInfo>()
    internal val privateNames = HashSet<Span>()
    internal val protectedNames = HashSet<Span>()
    internal val internalNames = HashSet<Span>()
    internal val shorthand = HashMap<Span, Span>()

    internal fun atLocation(loc: Span): DefSite? = defById(byLocation[loc] ?: 0)

    fun completionsAt(fileId: Int, offset: Int): ArrayList<CompletionCandidate> =
        analysisCompletions(this, fileId, offset)

    fun signatureHelpAt(fileId: Int, offset: Int): SignatureHelpResult? =
        analysisSignatures(this, fileId, offset)

    fun inlayHints(fileId: Int, startOffset: Int, endOffset: Int): ArrayList<InlayHintItem> =
        analysisHints(this, fileId, startOffset, endOffset)

    fun typeDefinitionAt(fileId: Int, offset: Int): DefSite? = analysisTypeDefinition(this, fileId, offset)

    fun implementationsAt(fileId: Int, offset: Int): ArrayList<DefSite> =
        analysisImplementations(this, fileId, offset)

    fun workspaceSymbols(query: String): ArrayList<DefSite> = analysisWorkspaceSymbols(this, query)

    fun highlightsAt(fileId: Int, offset: Int): ArrayList<HighlightSite> =
        analysisHighlights(this, fileId, offset)

    fun foldingRanges(fileId: Int): ArrayList<FoldSite> = analysisFolds(this, fileId)

    fun callableAt(fileId: Int, offset: Int): DefSite? = analysisCallableAt(this, fileId, offset)

    fun typeAt(fileId: Int, offset: Int): DefSite? = analysisTypeAt(this, fileId, offset)

    fun supertypesOf(d: DefSite): ArrayList<DefSite> = analysisSupertypes(this, d)

    fun subtypesOf(d: DefSite): ArrayList<DefSite> = analysisSubtypes(this, d)

    fun incomingCalls(d: DefSite): ArrayList<CallHierarchyEdge> = analysisIncomingCalls(this, d)

    fun outgoingCalls(d: DefSite): ArrayList<CallHierarchyEdge> = analysisOutgoingCalls(this, d)

    fun codeLenses(fileId: Int): ArrayList<CodeLensItem> {
        val result = ArrayList<CodeLensItem>()
        val file = files[fileId] ?: return result
        result.addAll(file.lenses)
        return result
    }

    fun prepareRenameAt(fileId: Int, offset: Int): PrepareRenameResult? =
        analysisPrepareRename(this, fileId, offset)

    fun renameAt(fileId: Int, offset: Int, newName: String): RenameResult =
        analysisRename(this, fileId, offset, newName)

    fun codeActions(fileId: Int, startOffset: Int, endOffset: Int, diags: Diagnostics): ArrayList<CodeActionItem> =
        analysisActions(this, fileId, startOffset, endOffset, diags)

    fun safeAutoFixes(fileId: Int): ArrayList<SpanEdit> = analysisAutoFixes(this, fileId)

    val defs: ArrayList<DefSite> = ArrayList<DefSite>()
    val refs: ArrayList<RefSite> = ArrayList<RefSite>()
    val exprTypes: ArrayList<ExprTypeSite> = ArrayList<ExprTypeSite>()
    internal val sources: HashMap<Int, SourceText> = HashMap<Int, SourceText>()
    // Package names and built-in types with no source declaration.
    internal val extraTokens: ArrayList<SemToken> = ArrayList<SemToken>()

    fun defById(id: Int): DefSite? = if (id in 1..defs.size()) defs[id - 1] else null

    fun definitionAt(fileId: Int, offset: Int): DefSite? =
        analysisDefinition(this, fileId, offset)

    fun hoverAt(fileId: Int, offset: Int): HoverInfo? = analysisHover(this, fileId, offset)

    fun documentSymbols(fileId: Int): ArrayList<DocSymbol> = analysisSymbols(this, fileId)

    fun semanticTokens(fileId: Int): ArrayList<SemToken> = analysisTokens(this, fileId)

    fun referencesOf(symId: Int, includeDecl: Boolean): ArrayList<Span> {
        val result = ArrayList<Span>()
        val d = defById(symId) ?: return result
        if (includeDecl) result.add(d.nameSpan)
        for (r in refs) if (r.symId == symId) result.add(r.span)
        return result
    }
}

// Resolution that isn't retained by the AST. A declaration's name span is stable across
// instantiation, even for constructor parameters and fields copied from a trait.
internal class AnalysisUse(val loc: Span, val path: String, val target: Span)

// Expr has identity equality but no hashCode. Many nodes share a start
// (e.g. the successive calls of a chain), so the location alone is not a key.
private class CheckedExpr(val expr: Expr) {
    override fun hashCode(): ULong = expr.loc.hashCode()
    operator fun equals(other: CheckedExpr): Boolean = expr === other.expr
}

class AnalysisCollector {
    internal val uses: HashMap<Int, ArrayList<AnalysisUse>> = HashMap<Int, ArrayList<AnalysisUse>>()
    private val typed: HashSet<CheckedExpr> = HashSet<CheckedExpr>()
    private val declarations: HashMap<String, Span> = HashMap<String, Span>()
    private val packages: HashMap<String, Span> = HashMap<String, Span>()
    private val seen: HashSet<Span> = HashSet<Span>()

    // Expr.type is lateinit. Unchecked subtrees (in particular after recovery) may still contain declarations.
    internal fun checked(e: Expr) {
        typed.add(CheckedExpr(e))
    }

    internal fun wasChecked(e: Expr): Boolean = CheckedExpr(e) in typed

    private fun use(loc: Span, path: String, target: Span) {
        if (!seen.add(loc)) return
        var sites = uses[loc.fileId]
        if (sites == null) {
            sites = ArrayList<AnalysisUse>()
            uses[loc.fileId] = sites
        }
        sites.add(AnalysisUse(loc, path, target))
    }

    internal fun typeUse(tn: TypeNode, target: Span) {
        if (!tn.name.startsWith("__tuple.")) use(tn.loc, tn.name, target)
    }

    internal fun parameter(tn: TypeNode, t: SemType) {
        // Only the open signature binds this name to its own type parameter.
        if (t is ParamType) typeUse(tn, t.tp.loc)
        else if (t is ClassType && isLoneErrorParam(t)) typeUse(tn, t.errorParams[0].loc)
    }

    internal fun classUse(tn: TypeNode, c: ClassSym?) {
        if (c != null) typeUse(tn, (c.genericDef ?: c).decl.loc)
        else if (isBuiltinTypeName(tn.name)) typeUse(tn, noSpan())
    }

    internal fun supertype(st: SuperTypeEntry, c: ClassSym) {
        use(st.loc, st.name, (c.genericDef ?: c).decl.loc)
    }

    internal fun delegation(d: DelegationSym, p: PropSym) {
        use(d.loc, d.field, p.loc)
    }

    internal fun topLevel(name: String, loc: Span) {
        if (name !in declarations) declarations[name] = loc
        var i = name.length
        while (i > 0 && name.byteAt(i - 1).toInt() != '.'.code) i--
        if (i == 0) return
        val pkg = name.substring(0, i - 1)
        val prev = packages[pkg]
        if (prev == null || loc.fileId < prev.fileId || (loc.fileId == prev.fileId && loc.start < prev.start)) {
            packages[pkg] = loc
        }
    }

    internal fun imported(imp: ImportDecl) {
        val dest = if (imp.star) packages[imp.path] else declarations[imp.path]
        if (dest == null) return
        use(Span(imp.loc.fileId, imp.loc.end(), 0), imp.path, dest)
        if (!imp.alias.isEmpty()) use(imp.endLoc, imp.alias, dest)
    }
}

fun analyzeProgram(program: Program, diags: Diagnostics): AnalysisIndex {
    val checker = Checker(program, diags)
    val col = AnalysisCollector()
    checker.analysis = col
    checker.run()
    return AnalysisBuilder(checker, col).build()
}
