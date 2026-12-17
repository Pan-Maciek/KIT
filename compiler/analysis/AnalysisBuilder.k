// The AST retains the first identifier of a type and the 'import' keyword.
// Recover the remaining token boundaries from one file at a time, so whitespace
// and comments (including nested block comments) cannot move a reference.

import kit.collection.*
import kit.core.*

private class AnalysisSyntax(val source: SourceText, comments: ArrayList<Trivia>?) {
    private val lexed = if (comments == null) lexSourceWithTrivia(source, Diagnostics())
                        else LexResult(lexSource(source, Diagnostics()), comments, source)
    val tokens = lexed.tokens
    val trivia = lexed.trivia

    fun at(offset: Int): Int {
        var lo = 0
        var hi = tokens.size()
        while (lo < hi) {
            val mid = (lo + hi) / 2
            if (tokens[mid].loc.start < offset) lo = mid + 1 else hi = mid
        }
        return lo
    }

    fun pathTail(loc: Span, path: String, index: AnalysisIndex): Span {
        if (!loc.isValid() || loc.end() > source.bytes.size) return noSpan()
        if (loc.len == path.length && source.slice(loc).equalsString(path)) return loc
        var i = at(loc.start)
        var from = 0
        while (i < tokens.size()) {
            val token = tokens[i]
            if (token.kind != Tk.Ident) return noSpan()
            val end = from + token.text.length
            if (end > path.length || token.text != path.substring(from, end)) return noSpan()
            if (end == path.length) return token.loc
            index.extraTokens.add(SemToken(token.loc, 0, 0))
            if (i + 1 >= tokens.size() || tokens[i + 1].kind != Tk.Dot) return noSpan()
            from = end + 1
            i += 2
        }
        return noSpan()
    }

    // Statements have no end token. The next statement or closing brace bounds a local's initializer.
    fun localRange(s: VarDeclStmt, limit: Span): Span {
        var i = at(limit.start) - 1
        while (i >= 0 && tokens[i].kind == Tk.Semi) i--
        val range = s.startLoc.merge(s.init.loc)
        if (i < 0 || tokens[i].loc.start < s.loc.start) return range
        return range.merge(tokens[i].loc)
    }

    fun setterParam(loc: Span, name: String): Span {
        val i = at(loc.start) + 2
        return if (i < tokens.size() && tokens[i].text == name) tokens[i].loc else noSpan()
    }

    fun paramRange(loc: Span, property: Boolean): Span {
        val i = at(loc.start)
        var first = i
        if (property && first > 0) {
            if (tokens[first - 1].kind == Tk.KwVar || tokens[first - 1].kind == Tk.KwVal) first--
            if (first > 0 && (tokens[first - 1].text == "private" || tokens[first - 1].text == "internal")) first--
            if (first >= 5 && tokens[first - 4].text == "FieldOffset") first -= 5
        }
        if (i + 1 >= tokens.size() || tokens[i + 1].kind != Tk.Colon) return loc
        return tokens[first].loc.merge(extent(i, false))
    }

    fun classRange(c: ClassDecl): Span {
        if (c.rbrace.isValid()) return c.startLoc.merge(c.rbrace)
        return c.startLoc.merge(extent(at(c.loc.start), true))
    }

    fun entryRange(e: EnumEntryDecl): Span {
        val i = at(e.loc.start)
        if (i + 1 >= tokens.size() || tokens[i + 1].kind != Tk.LParen) return e.loc
        return extent(i, false)
    }

    // End of a list item, or of a class header with no body. Keep nested lists intact.
    private fun extent(first: Int, header: Boolean): Span {
        var depth = 0
        var result = noSpan()
        for (i in first until tokens.size()) {
            val token = tokens[i]
            val k = token.kind
            if (k == Tk.Eof || k == Tk.Semi) break
            if (depth == 0 && i > first) {
                if (!header && (k == Tk.Comma || k == Tk.KwIn || k == Tk.Assign)) break
                if (token.nlBefore && k != Tk.Colon && tokens[i - 1].kind != Tk.Comma &&
                    tokens[i - 1].kind != Tk.Colon && tokens[i - 1].kind != Tk.Arrow) break
            }
            if (k == Tk.LParen || k == Tk.LBracket || k == Tk.LBrace || k == Tk.Lt) depth++
            if (k == Tk.RParen || k == Tk.RBracket || k == Tk.RBrace || k == Tk.Gt) {
                if (depth == 0) break
                depth--
            }
            result = token.loc
        }
        return result
    }
}

private fun simpleAnalysisName(name: String): String {
    var i = name.length
    while (i > 0 && name.byteAt(i - 1).toInt() != '.'.code) i--
    return if (i == 0) name else name.substring(i)
}

// A type's spelling without package prefixes, also inside type arguments:
// `kit.collection.List<kit.core.String>` becomes `List<String>`.
private fun shortTypeText(text: String): String {
    val out = StringBuilder()
    var segment = StringBuilder()
    for (i in 0 until text.length) {
        val b = text.byteAt(i)
        val c = b.toInt()
        if (c == '.'.code) {
            segment = StringBuilder()
            continue
        }
        val identifier = c == '_'.code || c in '0'.code..'9'.code || c in 'a'.code..'z'.code ||
            c in 'A'.code..'Z'.code
        if (identifier) {
            segment.appendByte(b)
        } else {
            out.append(segment.toString())
            out.appendByte(b)
            segment = StringBuilder()
        }
    }
    out.append(segment.toString())
    return out.toString()
}

private fun qualifiedAnalysisName(owner: String, name: String): String =
    if (owner.isEmpty()) name else "$owner.$name"

private fun semText(t: SemType?): String = if (t == null || t.isError()) "" else t.name()

private fun functionErrors(tc: TypeContext, fn: FunSym?): String {
    if (fn == null || !fn.isFallible()) return ""
    val sig = fn.errorSig() ?: return ""
    if (sig.declared != null) {
        val errors = errorsAt(tc, fn)
        return if (isEmptyErrorSet(errors)) "" else semText(errors)
    }
    if (sig.members.size() == 1) return sig.members[0].prettyName()
    return if (sig.members.isEmpty()) "{}" else errorListText(sig.members)
}

private fun classLocation(c: ClassSym?): Span =
    if (c == null) noSpan() else (c.genericDef ?: c).decl.loc

private fun functionLocation(fn: FunSym?): Span {
    if (fn == null) return noSpan()
    if (fn.isCtor) return classLocation(fn.owner)
    val f = fn.delegateTarget ?: fn
    if (f.decl == null) return noSpan()
    return f.definition().decl?.loc ?: noSpan()
}

private fun propLocation(p: PropSym?): Span {
    if (p == null) return noSpan()
    return p.decl?.loc ?: p.loc
}

private class PendingRef(val span: Span, val target: Span, val write: Boolean)

internal class AnalysisBuilder(private val checker: Checker, private val col: AnalysisCollector) {
    private val program: Program = checker.prog
    private val index: AnalysisIndex = AnalysisIndex()
    private val ids = index.byLocation
    private var scope = noSpan()
    private var current = AnalysisFile("", noSpan(), 0)
    private var stdlib = false
    private val locals = ArrayList<Span>()
    private val pending: ArrayList<PendingRef> = ArrayList<PendingRef>()
    private var syntax: AnalysisSyntax? = null
    // Formatter.typeText only needs the type node. Keep its comment cursor empty.
    private val empty: SourceText = makeSourceText(-1, "", "".toByteArray())
    private val fmt: Formatter = Formatter(empty, CommentCursor(empty, ArrayList<Trivia>()))

    private fun loadSyntax(i: Int, file: AstFile) {
        stdlib = program.isStdlib(i)
        current = AnalysisFile(file.pkg, file.pkgLoc, program.moduleOf(i))
        index.files[i] = current
        for (imp in file.imports) if (!imp.incomplete) {
            current.imports.add(ImportSite(imp.loc.merge(imp.endLoc), imp.path, imp.alias, imp.star))
        }
        val source = file.source ?: checker.diags.sourceOf(i)
        if (source != null) index.sources[i] = source
        syntax = if (source != null) AnalysisSyntax(source, file.trivia) else null
        val sites = col.uses[i]
        if (sites != null) for (site in sites) resolved(site)
    }

    fun build(): AnalysisIndex {
        for (i in 0 until program.files.size()) {
            val file = program.files[i]
            loadSyntax(i, file)
            walkFile(file)
        }
        if (program.files.isEmpty()) {
            for (i in 0 until checker.diags.sources.size()) loadSyntax(i, program.file)
            if (index.sources.size() != 1) syntax = null
            walkFile(program.file)
        }
        // Assign IDs only to written declarations, then connect forward and cross-file uses.
        val seen = HashSet<(span: Span, id: Int)>()
        for (r in pending) {
            val id = ids[r.target] ?: continue
            if (r.span !in ids && seen.add((r.span, id))) index.refs.add(RefSite(r.span, id, r.write))
        }
        for (from in 0 until program.moduleNames.size()) for (to in 0 until program.moduleNames.size()) {
            if (to == 0 || !program.moduleRestricted[from] || program.moduleNames[to] in program.moduleDeps[from])
                index.visibleModules.add((from, to))
        }
        analysisUnused(index, checker.diags, locals, program.numStdlibFiles)
        return index
    }

    private fun resolved(site: AnalysisUse) {
        val loc = syntax?.pathTail(site.loc, site.path, index) ?: site.loc
        if (!loc.isValid()) return
        if (site.target.isValid()) ref(loc, site.target, false)
        else {
            index.extraTokens.add(SemToken(loc, 1, 12))
            index.exprTypes.add(ExprTypeSite(loc, site.path, ""))
        }
    }

    private fun ref(span: Span, target: Span, write: Boolean) {
        if (target.isValid() && span.isValid() && span.len > 0) pending.add(PendingRef(span, target, write))
    }

    private fun define(kind: AnalysisSymKind, name: String, owner: String, loc: Span, range: Span,
                       signature: String, type: String, errors: String, mutable: Boolean) {
        if (name.isEmpty() || !loc.isValid() || loc.len == 0 || loc in ids) return
        val id = index.defs.size() + 1
        val full = range.merge(loc)
        val file = syntax
        val doc = if (file != null) extractDocComment(file.source, file.trivia, full.start) else ""
        if (isAnalysisLocal(kind)) index.scopes[loc] = scope
        ids[loc] = id
        index.defs.add(DefSite(id, kind, name, qualifiedAnalysisName(owner, name), loc.fileId, loc,
            full, doc, signature, type, errors, owner, mutable, program.isStdlib(loc.fileId)))
    }

    private fun typeText(node: TypeNode?, inferred: SemType?): String =
        if (node != null && node.name != "<error>") fmt.typeText(node) else semText(inferred)

    private fun variable(kind: AnalysisSymKind, name: String, owner: String, loc: Span, range: Span,
                         type: String, mutable: Boolean) {
        val prefix = if (kind == AnalysisSymKind.Parameter) "" else if (mutable) "var " else "val "
        val suffix = if (type.isEmpty()) "" else ": $type"
        define(kind, name, owner, loc, range, "$prefix$name$suffix", type, "", mutable)
    }

    private fun walkFile(file: AstFile) {
        val loc = file.pkgLoc
        if (loc.isValid() && !file.pkg.isEmpty()) {
            val tail = syntax?.pathTail(Span(loc.fileId, loc.end(), 0), file.pkg, index)
            if (tail != null && tail.isValid()) index.extraTokens.add(SemToken(tail, 0, 0))
        }
        for (a in file.aliases) {
            visibility(a.loc, a.isPrivate, a.isInternal, false)
            typed(a.loc, checker.topLevel.aliases[a.name]?.type)
            val name = simpleAnalysisName(a.name)
            val text = fmt.typeText(a.target)
            val kind = if (a.target.isErrorSet) AnalysisSymKind.ErrorSet else AnalysisSymKind.TypeAlias
            val kw = if (a.target.isErrorSet) "error set" else "type"
            define(kind, name, file.pkg, a.loc, a.startLoc.merge(a.endLoc), "$kw $name = $text", text, "", false)
        }
        for (g in file.globals) {
            visibility(g.loc, g.isPrivate, g.isInternal, false)
            inferred(g.loc, g.typeNode, g.sym?.type, g.init)
            variable(AnalysisSymKind.Global, simpleAnalysisName(g.name), file.pkg, g.loc, g.startLoc.merge(g.endLoc),
                typeText(g.typeNode, g.sym?.type), !g.isVal)
            expr(g.init, g.name)
        }
        for (f in file.funs) function(f, file.pkg, false)
        for (c in file.classes) if (c.tuple == null) classDecl(c, file.pkg)
    }

    private fun typeParams(params: ArrayList<TypeParam>, owner: String): String {
        if (params.isEmpty()) return ""
        val parts = ArrayList<String>()
        for (p in params) {
            var text = if (p.isError) "error ${p.name}" else p.name
            val bound = p.bound
            if (bound != null) text = text + ": ${fmt.typeText(bound)}"
            if (p.emptyDefault) text = text + " = {}"
            parts.add(text)
            define(AnalysisSymKind.TypeParam, p.name, owner, p.loc, syntax?.paramRange(p.loc, false) ?: p.loc,
                text, p.name, "", false)
        }
        return "<${joinToString(parts, ", ")}>"
    }

    private fun function(f: FunDecl, container: String, method: Boolean) {
        if (f.isSynthetic) return
        val name = if (f.isOperator && f.name == "__equals") "equals" else simpleAnalysisName(f.name)
        val owner = qualifiedAnalysisName(container, name)
        val params = ArrayList<String>()
        val outer = scope
        scope = f.startLoc.merge(f.endLoc)
        visibility(f.loc, f.isPrivate, f.isInternal, f.isProtected)
        typed(f.loc, f.sym?.ret)
        val info = ArrayList<SigParamInfo>()
        val tp = typeParams(f.typeParams, owner)
        for (p in f.params) {
            val text = typeText(p.typeNode, null)
            info.add(SigParamInfo(p.name, text))
            val fn = f.sym
            val i = params.size()
            if (fn != null && i < fn.params.size()) typed(p.loc, fn.params[i].type)
            params.add(if (text.isEmpty()) p.name else "${p.name}: $text")
            variable(AnalysisSymKind.Parameter, p.name, owner, p.loc, syntax?.paramRange(p.loc, false) ?: p.loc,
                text, false)
        }
        val kind = if (f.isConstructor) AnalysisSymKind.ConstructorFun else if (method) AnalysisSymKind.Method
                   else AnalysisSymKind.Function
        val prefix = if (f.isConstructor) "constructor " else if (f.isOperator) "operator " else ""
        val type = typeText(f.retType, f.sym?.ret)
        val errors = typeText(f.retType?.errors, null)
        val fail = if (errors.isEmpty()) functionErrors(program.types, f.sym) else errors
        val ret = if (fail.isEmpty()) type else "$fail!$type"
        val generic = if (tp.isEmpty()) "" else "$tp "
        var sig = "${prefix}fun $generic$name(${joinToString(params, ", ")})"
        if (!ret.isEmpty()) sig = sig + ": $ret"
        define(kind, name, container, f.loc, f.startLoc.merge(f.endLoc), sig, type, fail, false)
        signature(f.loc, info)
        if (!stdlib && !method) {
            if (name == "main") current.lenses.add(CodeLensItem(f.loc, "Run", "kit.runFile", "main"))
            if (f.isTest) current.lenses.add(CodeLensItem(f.loc, "Run Test", "kit.runTest", owner))
        }
        val rt = f.retType
        if (!stdlib && rt != null && rt.inferredErrors && !fail.isEmpty() && fail != "{}") {
            val bang = previous(rt.loc)
            current.hints.add(InlayHintItem(if (bang != null && bang.kind == Tk.Bang) bang.loc.end()
                else rt.loc.start, fail, 1, false, true))
        }
        expr(f.body, owner)
        scope = outer
    }

    private fun classDecl(c: ClassDecl, pkg: String) {
        val name = simpleAnalysisName(c.name)
        val kind = if (c.isErrorObject) AnalysisSymKind.ErrorObject else if (c.isError) AnalysisSymKind.ErrorClass
                   else if (c.isEnum) AnalysisSymKind.Enum else if (c.isStruct) AnalysisSymKind.Struct
                   else if (c.isTrait) AnalysisSymKind.Trait else if (c.isObject) AnalysisSymKind.Object
                   else AnalysisSymKind.Class
        val kw = when (kind) {
            AnalysisSymKind.ErrorObject -> "error object"
            AnalysisSymKind.ErrorClass -> "error class"
            AnalysisSymKind.Enum -> "enum class"
            AnalysisSymKind.Struct -> "struct"
            AnalysisSymKind.Trait -> if (c.isSealed) "sealed trait" else "trait"
            AnalysisSymKind.Object -> "object"
            else -> "class"
        }
        val outer = scope
        scope = syntax?.classRange(c) ?: c.startLoc.merge(c.rbrace)
        visibility(c.loc, c.isPrivate, c.isInternal, false)
        val info = ArrayList<SigParamInfo>()
        val tp = typeParams(c.typeParams, c.name)
        val params = ArrayList<String>()
        for (p in c.params) {
            val property = p.kind != CtorParamKind.Plain
            val mutable = p.kind == CtorParamKind.Var
            val prefix = if (!property) "" else if (mutable) "var " else "val "
            val text = fmt.typeText(p.typeNode)
            info.add(SigParamInfo(p.name, text))
            visibility(p.loc, p.isPrivate, p.isInternal, false)
            val cls = c.sym
            if (cls != null) {
                val ctor = cls.ctor
                val i = params.size()
                if (ctor != null && i < ctor.params.size()) typed(p.loc, ctor.params[i].type)
                else typed(p.loc, cls.propsByName[p.name]?.type)
            }
            params.add("$prefix${p.name}: $text")
            variable(if (property) AnalysisSymKind.Property else AnalysisSymKind.Parameter, p.name, c.name,
                p.loc, syntax?.paramRange(p.loc, property) ?: p.loc, text, mutable)
        }
        var sig = "$kw $name$tp"
        if (c.hasParens) sig = sig + "(${joinToString(params, ", ")})"
        define(kind, name, pkg, c.loc, scope, sig, name, "", false)
        if (!c.hasConstructorFuns && !c.isTrait && !c.isObject) signature(c.loc, info)
        for (s in c.supertypes) expressions(s.ctorArgs, c.name)
        for (e in c.enumEntries) {
            define(AnalysisSymKind.EnumMember, e.name, c.name, e.loc, syntax?.entryRange(e) ?: e.loc,
                "$name.${e.name}", name, "", false)
            index.typeTargets[e.loc] = c.loc
            index.signatures[e.loc] = SigInfo("$name.${e.name}(${joinToString(params, ", ")})",
                index.atLocation(e.loc)?.docComment ?: "", info)
            call(e.loc, e.loc, e.loc, null)
            expressions(e.args, c.name)
        }
        for (m in c.members) {
            val p = m.prop
            val f = m.method
            if (p != null && !p.isDelegateField) property(c, p)
            if (f != null && !f.isAccessor) function(f, c.name, true)
            expr(m.initBlock, c.name)
        }
        val cls = c.sym
        if (cls != null) hierarchy(cls, scope)
        scope = outer
    }

    private fun property(c: ClassDecl, p: PropertyDecl) {
        val sym = c.sym
        val prop = if (sym == null) null else sym.propsByName[p.name]
        visibility(p.loc, p.isPrivate, p.isInternal, p.isProtected)
        typed(p.loc, prop?.type)
        val text = typeText(p.typeNode, prop?.type)
        val owner = qualifiedAnalysisName(c.name, p.name)
        variable(AnalysisSymKind.Property, p.name, c.name, p.loc, p.startLoc.merge(p.endLoc), text, !p.isVal)
        expr(p.init ?: p.delegateInit, owner)
        if (p.isDelegated) return
        expr(p.getter?.body, owner)
        val setter = p.setter ?: return
        if (setter.body != null && !setter.params.isEmpty()) {
            // The parser stores the 'set' keyword on both the setter and its parameter.
            val param = setter.params[0]
            val nameLoc = syntax?.setterParam(param.loc, param.name) ?: param.loc
            variable(AnalysisSymKind.Parameter, param.name, owner, nameLoc, nameLoc, text, false)
            val id = ids[nameLoc]
            if (id != null) ids[param.loc] = id
            index.scopes[nameLoc] = setter.startLoc.merge(setter.endLoc)
            typed(nameLoc, prop?.type)
        }
        expr(setter.body, owner)
    }

    private fun block(b: BlockExpr, owner: String) {
        val outer = scope
        scope = b.loc.merge(b.rbrace)
        for (i in 0 until b.stmts.size()) {
            var end = b.rbrace
            if (i + 1 < b.stmts.size()) {
                val next = b.stmts[i + 1]
                end = when (next) {
                    is VarDeclStmt -> next.startLoc
                    is AssignStmt -> startOf(next.target)
                    else -> next.loc
                }
            }
            stmt(b.stmts[i], owner, end)
        }
        scope = outer
    }

    private fun stmt(s: Stmt, owner: String, end: Span) {
        when (s) {
            is ExprStmt -> expr(s.expr, owner)
            is VarDeclStmt -> {
                inferred(s.loc, s.typeNode, s.sym?.type, s.init)
                if (!stdlib && s.sym != null && !s.name.startsWith("_")) locals.add(s.loc)
                val range = syntax?.localRange(s, end) ?: s.startLoc.merge(s.init.loc)
                variable(AnalysisSymKind.Local, s.name, owner, s.loc, range,
                    typeText(s.typeNode, s.sym?.type), !s.isVal)
                expr(s.init, owner)
            }
            is DestructureStmt -> {
                for (n in s.names) if (n.name != "_") {
                    typed(n.loc, n.sym?.type)
                    variable(AnalysisSymKind.Local, n.name, owner, n.loc, n.loc, semText(n.sym?.type), !s.isVal)
                }
                expr(s.init, owner)
            }
            is AssignStmt -> {
                walk(s.target, owner, true)
                expr(s.value, owner)
            }
            is WhileStmt -> {
                expr(s.cond, owner)
                expr(s.body, owner)
            }
            is DoWhileStmt -> {
                expr(s.body, owner)
                expr(s.cond, owner)
            }
            is ForStmt -> {
                variable(AnalysisSymKind.Local, s.varName, owner, s.varLoc,
                    syntax?.paramRange(s.varLoc, false) ?: s.varLoc, typeText(s.varType, s.sym?.type), false)
                typed(s.varLoc, s.sym?.type)
                index.scopes[s.varLoc] = bodyScope(s.body, end)
                expr(s.iterable, owner)
                expr(s.body, owner)
            }
        }
    }

    private fun expr(e: Expr?, owner: String) {
        if (e != null) walk(e, owner, false)
    }

    private fun expressions(items: ArrayList<Expr>, owner: String) {
        for (e in items) expr(e, owner)
    }

    private fun typeSite(e: Expr) {
        if (e is BlockExpr || !col.wasChecked(e) || e.type.isError()) return
        val loc = when (e) {
            is MemberExpr -> e.nameLoc
            is MemberCallExpr -> e.nameLoc
            else -> e.loc
        }
        if (!loc.isValid() || loc.len <= 0) return
        typed(loc, e.type)
        val call = checker.errorChecks.calleeOf(e)
        val errors = if (call == null) "" else if (call.fn != null) functionErrors(program.types, call.fn)
                     else semText(call.errors)
        index.exprTypes.add(ExprTypeSite(loc, e.type.name(), errors))
    }

    private fun nameTarget(e: NameExpr): Span {
        if (e.objectRef != null) return classLocation(e.objectRef)
        return e.sym?.loc ?: e.global?.loc ?: propLocation(e.prop)
    }

    // The function a call of `c` names: a direct call's, or `hashOf`'s `hashCode`.
    private fun calledFn(c: CallExpr?): FunSym? {
        val t = if (c != null) c.target else null
        if (t is CallDirect) return t.fn
        if (t is CallBuiltin) return t.hashFn
        return null
    }

    // The `invoke` an operator call of `c` makes.
    private fun invokeFn(c: CallExpr): FunSym? {
        val t = c.target
        return if (t is CallOperator) t.opCall.fn else null
    }

    // The type of the function value `c` calls, if it calls one.
    private fun closureTypeOf(c: CallExpr?): SemType? {
        val t = if (c != null) c.target else null
        if (t is CallLocalClosure) return t.type
        if (t is CallPropClosure) return t.type
        if (t is CallGlobalClosure) return t.type
        return null
    }

    private fun callTarget(c: CallExpr): Span {
        val t = c.target
        if (t is CallOperator) {
            val callee = t.opCall.receiver
            if (callee is NameExpr) return nameTarget(callee)
        }
        // C(...) spells the class even when it dispatches to 'constructor fun new'.
        val fn = calledFn(c)
        if (fn != null) return if (fn.isConstructorFun) classLocation(fn.owner) else functionLocation(fn)
        if (t is CallLocalClosure) return t.local.loc
        if (t is CallGlobalClosure) return t.global.loc
        return propLocation(if (t is CallPropClosure) t.prop else null)
    }

    private fun namespace(e: Expr) {
        if (e is MemberExpr) {
            namespace(e.receiver)
            index.extraTokens.add(SemToken(e.nameLoc, 0, 0))
        } else if (e is NameExpr) index.extraTokens.add(SemToken(e.loc, 0, 0))
    }

    private fun typeReceiver(receiver: Expr, c: ClassSym?) {
        if (receiver is MemberExpr) {
            namespace(receiver.receiver)
            ref(receiver.nameLoc, classLocation(c), false)
        } else ref(receiver.loc, classLocation(c), false)
    }

    private fun member(e: MemberExpr, owner: String, write: Boolean) {
        receiver(e.receiver, e.nameLoc)
        val q = e.qualified
        val entry = e.enumRef
        if (q != null) {
            namespace(e.receiver)
            ref(e.nameLoc, nameTarget(q), write)
        } else if (entry != null) {
            typeReceiver(e.receiver, entry.owner)
            if (!entry.isEntries()) ref(e.nameLoc, entry.loc, write)
        } else {
            expr(e.receiver, owner)
            ref(e.nameLoc, propLocation(e.prop), write)
        }
    }

    private fun memberCall(e: MemberCallExpr, owner: String) {
        val q = e.qualified
        if (!e.infix) receiver(e.receiver, e.nameLoc)
        val target = functionLocation(calledFn(q) ?: e.opCall?.fn ?: e.fn)
        val closure = e.closureType ?: closureTypeOf(q)
        call(startOf(e), e.nameLoc, target, closure)
        if (!e.infix && closure == null) arguments(e.nameLoc, target, e.args)
        if (q != null) {
            namespace(e.receiver)
            ref(e.nameLoc, callTarget(q), false)
        } else {
            if (e.isStaticCall) typeReceiver(e.receiver, e.fn?.owner)
            else expr(e.receiver, owner)
            val callee = e.opCall?.receiver
            val prop = if (callee is MemberExpr) callee.prop else e.prop
            ref(e.nameLoc, if (prop != null) propLocation(prop) else functionLocation(e.fn), false)
        }
        expressions(e.args, owner)
    }

    // Visit written syntax, never lowered operator calls, template concatenations or copied defaults.
    private fun walk(e: Expr, owner: String, write: Boolean) {
        typeSite(e)
        when (e) {
            is NameExpr -> ref(e.loc, nameTarget(e), write)
            is MemberExpr -> member(e, owner, write)
            is MemberCallExpr -> memberCall(e, owner)
            is CallExpr -> {
                call(e.loc, e.loc, functionLocation(invokeFn(e) ?: calledFn(e)), closureTypeOf(e))
                val hinted = callTarget(e)
                if (closureTypeOf(e) == null && invokeFn(e) == null)
                    arguments(e.loc, hinted, e.args)
                ref(e.loc, hinted, false)
                expressions(e.args, owner)
            }
            is ObjectLitExpr -> {
                ref(e.loc, classLocation(e.cls), false)
                for (f in e.fields) {
                    if (f.value == null) index.shorthand[f.nameLoc] = propLocation(f.prop)
                    ref(f.nameLoc, propLocation(f.prop), false)
                    expr(f.expr ?: f.value, owner)
                }
            }
            is InvokeExpr -> {
                call(startOf(e), e.loc, functionLocation(e.opCall?.fn), checkedType(e.target))
                expr(e.target, owner)
                expressions(e.args, owner)
            }
            is BlockExpr -> block(e, owner)
            is ReturnExpr -> expr(e.value, owner)
            is ThrowExpr -> expr(e.value, owner)
            is TemplateExpr -> expressions(e.parts, owner)
            is UnaryExpr -> expr(e.operand, owner)
            is BinaryExpr -> {
                expr(e.lhs, owner)
                expr(e.rhs, owner)
            }
            is ChainExpr -> expressions(e.operands, owner)
            is IncDecExpr -> walk(e.target, owner, true)
            is LambdaExpr -> {
                for (i in 0 until e.params.size()) {
                    val p = e.params[i]
                    if (p.name == "_") continue
                    val t = if (i < e.paramSyms.size()) e.paramSyms[i].type else null
                    inferred(p.loc, p.typeNode, t, null)
                    variable(AnalysisSymKind.Parameter, p.name, owner, p.loc, p.loc, typeText(p.typeNode, t), false)
                    index.scopes[p.loc] = e.loc.merge(e.body.rbrace)
                }
                expr(e.body, owner)
            }
            is TupleExpr -> expressions(e.elems, owner)
            is IndexExpr -> {
                expr(e.target, owner)
                expressions(e.args, owner)
            }
            is NotNullExpr -> {
                if (!stdlib && nonNull(e.operand)) redundantAssertion(e.loc)
                expr(e.operand, owner)
            }
            is ElvisExpr -> {
                expr(e.lhs, owner)
                expr(e.rhs, owner)
            }
            is RangeExpr -> {
                expr(e.start, owner)
                expr(e.end, owner)
                expr(e.step, owner)
            }
            is IsExpr -> expr(e.operand, owner)
            is CastExpr -> {
                val t = checkedType(e.operand)
                if (!stdlib && !e.safe && t != null && !t.isError() && t === e.targetType) redundantCast(e)
                expr(e.operand, owner)
            }
            is IfExpr -> {
                expr(e.cond, owner)
                expr(e.thenBranch, owner)
                expr(e.elseBranch, owner)
            }
            is WhenExpr -> {
                val v = e.subjectVar
                if (v != null) {
                    stmt(v, owner, e.lbrace)
                    index.scopes[v.loc] = e.lbrace.merge(e.rbrace)
                }
                expr(e.subject, owner)
                for (b in e.branches) {
                    for (cond in b.conds) expr(cond.expr, owner)
                    expr(b.body, owner)
                }
            }
            is TryExpr -> {
                handler(e)
                expr(e.operand, owner)
                expr(e.handler, owner)
            }
            is TryBlockExpr -> {
                expr(e.body, owner)
                for (c in e.catches) {
                    variable(AnalysisSymKind.Local, c.name, owner, c.nameLoc,
                        syntax?.paramRange(c.nameLoc, false) ?: c.nameLoc, typeText(c.typeNode, c.sym?.type), false)
                    typed(c.nameLoc, c.sym?.type)
                    index.scopes[c.nameLoc] = c.body.loc.merge(c.body.rbrace)
                    expr(c.body, owner)
                }
            }
            else -> {}
        }
    }
    private fun visibility(loc: Span, hidden: Boolean, restricted: Boolean, protectedMember: Boolean) {
        if (hidden) index.privateNames.add(loc)
        if (restricted) index.internalNames.add(loc)
        if (protectedMember) index.protectedNames.add(loc)
    }

    private fun bodyScope(body: Expr, limit: Span): Span {
        if (body is BlockExpr) return body.loc.merge(body.rbrace)
        val start = startOf(body)
        return if (limit.start > start.start) Span(start.fileId, start.start, limit.start - start.start) else start
    }

    private fun signature(loc: Span, params: ArrayList<SigParamInfo>) {
        val d = index.atLocation(loc) ?: return
        index.signatures[loc] = SigInfo(d.signature, d.docComment, params)
    }

    private fun checkedType(e: Expr): SemType? = if (col.wasChecked(e)) e.type else null

    private fun typeLocation(t: SemType): Span {
        val base = program.types.nonNull(t)
        if (base.isPrimitiveKind()) return classLocation(program.primitiveClasses[base.kind.sourceName])
        return classLocation(checker.classOf(base))
    }

    private fun typed(loc: Span, t: SemType?) {
        if (t == null || t.isError()) return
        val target = typeLocation(t)
        if (target.isValid()) index.typeTargets[loc] = target
    }

    // The initializer already shows the type: a literal, or a constructor call such as `Array<Int>(n)`.
    private fun obviousType(e: Expr?): Boolean {
        if (e is IntLitExpr || e is DoubleLitExpr || e is BoolLitExpr || e is StringLitExpr ||
            e is CharLitExpr || e is ObjectLitExpr) return true
        if (e is CallExpr) {
            val name = simpleAnalysisName(e.callee)
            return name.length > 0 && name.byteAt(0).toInt() in 'A'.code..'Z'.code
        }
        return false
    }

    private fun inferred(loc: Span, node: TypeNode?, t: SemType?, init: Expr?) {
        typed(loc, t)
        if (!stdlib && node == null && !obviousType(init) && t != null && !t.isError() && !t.isNothing() &&
            !t.isKind(SemTypeKind.Null))
            current.hints.add(
                InlayHintItem(loc.end(), ": ${shortTypeText(t.name())}", 1, false, false))
    }

    private fun implementation(base: Span, impl: Span) {
        if (!base.isValid() || !impl.isValid() || base == impl) return
        var sites = index.implementations[base]
        if (sites == null) {
            sites = ArrayList<Span>()
            index.implementations[base] = sites
        }
        if (impl !in sites) sites.add(impl)
    }

    // Use the checker's substituted virtual slots so overloads and generic overrides stay distinct.
    private fun hierarchy(c: ClassSym, range: Span) {
        for (t in c.allInterfaces) {
            index.ancestors.add((c.decl.name, (t.genericDef ?: t).decl.name))
            implementation(classLocation(t), classLocation(c))
            val missing = ArrayList<String>()
            for (p in t.props) {
                val own = c.propsByName[p.name] ?: continue
                if (!own.isTraitField) implementation(propLocation(p), propLocation(own))
            }
            for (slot in t.vtable) {
                val base = slot.decl
                val own = declaredSame(c, base)
                if (own != null && base.decl?.isAccessor != true)
                    implementation(functionLocation(base), functionLocation(own))
                if (stdlib || c.isInterface || !base.isAbstract || (own != null && !own.isAbstract)) continue
                if (!inheritedDefaults(c, base).isEmpty()) continue
                val stub = traitMemberStub(t, base)
                if (!stub.isEmpty() && stub !in missing) missing.add(stub)
            }
            if (!missing.isEmpty()) current.stubs.add(TraitStub(c.decl.loc, range, c.decl.rbrace,
                simpleAnalysisName(t.decl.name), missing))
        }
    }

    private fun handler(e: TryExpr) {
        val h = e.handler ?: return
        if (!col.wasChecked(e.operand)) return
        val call = checker.errorChecks.calleeOf(e.operand) ?: return
        val fn = call.fn
        val sig = fn?.errorSig()
        val members = ArrayList<Span>()
        val errors = if (fn != null && sig?.declared != null) errorsAt(program.types, fn) else call.errors
        if (errors != null && isErrorType(errors)) {
            for (c in errorMembers(errors)) members.add(classLocation(c))
        } else if (sig != null) for (c in sig.members) members.add(classLocation(c))
        current.handlers.add(HandlerSite(h.lbrace.merge(h.rbrace), members))
    }

    private fun call(start: Span, name: Span, target: Span, closure: SemType?) {
        val syn = syntax ?: return
        var i = syn.at(name.start)
        val tokens = syn.tokens
        if (i >= tokens.size()) return
        if (tokens[i].kind != Tk.LParen && tokens[i].kind != Tk.LBrace) i++
        if (i < tokens.size() && tokens[i].kind == Tk.Lt) {
            var depth = 0
            while (i < tokens.size()) {
                val k = tokens[i].kind
                i++
                if (k == Tk.Lt) depth++
                if (k == Tk.Gt) depth--
                if (depth == 0) break
            }
        }
        if (i >= tokens.size() || (tokens[i].kind != Tk.LParen && tokens[i].kind != Tk.LBrace)) return
        var info: SigInfo? = null
        if (closure is FuncType) {
            val params = ArrayList<SigParamInfo>()
            for (p in closure.params) params.add(SigParamInfo(p.name(), p.name()))
            info = SigInfo(closure.name(), "", params)
        }
        current.calls[tokens[i].loc.start] = CallSite(start, name, target, info)
    }

    // Remember where the arguments of a call to `target` start, for parameter-name hints. Only
    // written arguments count: copied defaults carry locations of the declaration.
    private fun arguments(name: Span, target: Span, args: ArrayList<Expr>) {
        if (stdlib || !target.isValid() || args.isEmpty()) return
        var last = name.start
        val sites = ArrayList<ArgSite>()
        for (a in args) {
            val start = startOf(a)
            if (start.fileId != name.fileId || start.start <= last) break
            last = start.start
            sites.add(ArgSite(start.start, if (a is NameExpr) a.name else "", a is LambdaExpr))
        }
        if (!sites.isEmpty()) current.callArgs.add(CallArgs(target, sites))
    }

    private fun previous(loc: Span): Token? {
        val syn = syntax ?: return null
        val i = syn.at(loc.start)
        return if (i > 0) syn.tokens[i - 1] else null
    }

    private fun nonNull(e: Expr): Boolean {
        val t = checkedType(e) ?: return false
        return !t.nullable && !t.isError() && !t.isKind(SemTypeKind.Null) && !t.isNothing()
    }

    private fun receiver(e: Expr, name: Span) {
        val syn = syntax ?: return
        var i = syn.at(name.start)
        if (i >= syn.tokens.size()) return
        if (syn.tokens[i].kind != Tk.Dot && syn.tokens[i].kind != Tk.QuestionDot) i--
        if (i < 0) return
        val dot = syn.tokens[i]
        val t = checkedType(e) ?: return
        if (!t.isError()) current.receivers[dot.loc.start] = ReceiverSite(typeLocation(t), t.kind)
        // The checker clears 'safe' on some value types. Consult the written operator.
        if (!stdlib && dot.kind == Tk.QuestionDot && nonNull(e) && dot.loc != name)
            fix(dot.loc, "redundant-safe-call", "Replace redundant safe call with '.'", ".")
    }

    private fun fix(span: Span, code: String, title: String, replacement: String) {
        analysisFix(current, checker.diags, span, code, title, SpanEdit(span.fileId, span, replacement))
    }

    private fun redundantAssertion(loc: Span) {
        val syn = syntax ?: return
        val i = syn.at(loc.start)
        if (i + 1 >= syn.tokens.size() || syn.tokens[i].kind != Tk.Bang || syn.tokens[i + 1].kind != Tk.Bang) return
        val end = syn.tokens[i + 1].loc
        if (loc.end() == end.start)
            fix(loc.merge(end), "redundant-not-null", "Remove redundant '!!'", "")
    }

    private fun redundantCast(e: CastExpr) {
        val syn = syntax ?: return
        val i = syn.at(e.loc.start)
        if (i == 0 || i >= syn.tokens.size() || syn.tokens[i].kind != Tk.KwAs) return
        // Match the entire written type, including type arguments and '?'.
        val expected = fmt.typeText(e.target)
        var j = i + 1
        var pos = 0
        while (pos < expected.length && j < syn.tokens.size()) {
            if (expected.byteAt(pos).toInt() == 32) {
                pos++
                continue
            }
            val tok = syn.tokens[j]
            if (tok.text.isEmpty() || expected.indexOf(tok.text, pos) != pos) return
            pos += tok.text.length
            j++
        }
        if (pos != expected.length) return
        val end = syn.tokens[j - 1].loc.end()
        var start = e.loc.start
        while (start > syn.tokens[i - 1].loc.end() && syn.source.bytes[start - 1].toInt() == 32) start--
        val text = syn.source.textOf(start, end)
        if (!text.contains("/*") && !text.contains("//"))
            fix(Span(e.loc.fileId, start, end - start), "redundant-cast", "Remove redundant cast", "")
    }
}
