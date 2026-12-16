// Editor data is a snapshot. No checker, AST, or instantiated symbols escape the builder.
enum class AnalysisSymKind {
    Class, Trait, Struct, Enum, EnumMember, ErrorObject, ErrorClass, ErrorSet,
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

class AnalysisIndex {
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
