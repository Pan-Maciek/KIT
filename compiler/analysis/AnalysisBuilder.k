// The AST retains the first identifier of a type and the 'import' keyword.
// Recover the remaining token boundaries from one file at a time, so whitespace
// and comments (including nested block comments) cannot move a reference.
private class AnalysisSyntax(val source: SourceText, comments: ArrayList<Trivia>?) {
    private val lexed = if (comments == null) lexSourceWithTrivia(source, Diagnostics())
                        else LexResult(lexSource(source, Diagnostics()), comments, source)
    private val tokens = lexed.tokens
    val trivia = lexed.trivia

    private fun at(offset: Int): Int {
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
    private val ids: HashMap<Span, Int> = HashMap<Span, Int>()
    private val pending: ArrayList<PendingRef> = ArrayList<PendingRef>()
    private var syntax: AnalysisSyntax? = null
    // Formatter.typeText only needs the type node. Keep its comment cursor empty.
    private val empty: SourceText = makeSourceText(-1, "", "".toByteArray())
    private val fmt: Formatter = Formatter(empty, CommentCursor(empty, ArrayList<Trivia>()))

    private fun loadSyntax(i: Int, file: AstFile) {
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
            val name = simpleAnalysisName(a.name)
            val text = fmt.typeText(a.target)
            val kind = if (a.target.isErrorSet) AnalysisSymKind.ErrorSet else AnalysisSymKind.TypeAlias
            val kw = if (a.target.isErrorSet) "error set" else "type"
            define(kind, name, file.pkg, a.loc, a.startLoc.merge(a.endLoc), "$kw $name = $text", text, "", false)
        }
        for (g in file.globals) {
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
        val tp = typeParams(f.typeParams, owner)
        for (p in f.params) {
            val text = typeText(p.typeNode, null)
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
        expr(f.body, owner)
    }

    private fun classDecl(c: ClassDecl, pkg: String) {
        val name = simpleAnalysisName(c.name)
        val kind = if (c.isErrorObject) AnalysisSymKind.ErrorObject else if (c.isError) AnalysisSymKind.ErrorClass
                   else if (c.isEnum) AnalysisSymKind.Enum else if (c.isStruct) AnalysisSymKind.Struct
                   else if (c.isTrait) AnalysisSymKind.Trait else AnalysisSymKind.Class
        val kw = when (kind) {
            AnalysisSymKind.ErrorObject -> "error object"
            AnalysisSymKind.ErrorClass -> "error class"
            AnalysisSymKind.Enum -> "enum class"
            AnalysisSymKind.Struct -> "struct"
            AnalysisSymKind.Trait -> if (c.isSealed) "sealed trait" else "trait"
            else -> "class"
        }
        val tp = typeParams(c.typeParams, c.name)
        val params = ArrayList<String>()
        for (p in c.params) {
            val property = p.kind != CtorParamKind.Plain
            val mutable = p.kind == CtorParamKind.Var
            val prefix = if (!property) "" else if (mutable) "var " else "val "
            val text = fmt.typeText(p.typeNode)
            params.add("$prefix${p.name}: $text")
            variable(if (property) AnalysisSymKind.Property else AnalysisSymKind.Parameter, p.name, c.name,
                p.loc, syntax?.paramRange(p.loc, property) ?: p.loc, text, mutable)
        }
        var sig = "$kw $name$tp"
        if (c.hasParens) sig = sig + "(${joinToString(params, ", ")})"
        define(kind, name, pkg, c.loc, syntax?.classRange(c) ?: c.startLoc.merge(c.rbrace), sig, name, "", false)
        for (s in c.supertypes) expressions(s.ctorArgs, c.name)
        for (e in c.enumEntries) {
            define(AnalysisSymKind.EnumMember, e.name, c.name, e.loc, syntax?.entryRange(e) ?: e.loc,
                "$name.${e.name}", name, "", false)
            expressions(e.args, c.name)
        }
        for (m in c.members) {
            val p = m.prop
            val f = m.method
            if (p != null && !p.isDelegateField) property(c, p)
            if (f != null && !f.isAccessor) function(f, c.name, true)
            expr(m.initBlock, c.name)
        }
    }

    private fun property(c: ClassDecl, p: PropertyDecl) {
        val sym = c.sym
        val prop = if (sym == null) null else sym.propsByName[p.name]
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
        }
        expr(setter.body, owner)
    }

    private fun block(b: BlockExpr, owner: String) {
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
    }

    private fun stmt(s: Stmt, owner: String, end: Span) {
        when (s) {
            is ExprStmt -> expr(s.expr, owner)
            is VarDeclStmt -> {
                val range = syntax?.localRange(s, end) ?: s.startLoc.merge(s.init.loc)
                variable(AnalysisSymKind.Local, s.name, owner, s.loc, range,
                    typeText(s.typeNode, s.sym?.type), !s.isVal)
                expr(s.init, owner)
            }
            is DestructureStmt -> {
                for (n in s.names) if (n.name != "_") {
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
        val call = checker.errorChecks.calleeOf(e)
        val errors = if (call == null) "" else if (call.fn != null) functionErrors(program.types, call.fn)
                     else semText(call.errors)
        index.exprTypes.add(ExprTypeSite(loc, e.type.name(), errors))
    }

    private fun nameTarget(e: NameExpr): Span =
        e.sym?.loc ?: e.global?.loc ?: propLocation(e.prop)

    private fun callTarget(c: CallExpr): Span {
        val callee = c.opCall?.receiver
        if (callee is NameExpr) return nameTarget(callee)
        if (c.fn != null) return functionLocation(c.fn)
        return c.closureVar?.loc ?: c.closureGlobal?.loc ?: propLocation(c.closureProp)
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
        val q = e.qualified
        val entry = e.enumGlobal
        if (q != null) {
            namespace(e.receiver)
            ref(e.nameLoc, nameTarget(q), write)
        } else if (entry != null) {
            typeReceiver(e.receiver, entry.enumOwner)
            if (!entry.isEnumEntriesArray) ref(e.nameLoc, entry.loc, write)
        } else {
            expr(e.receiver, owner)
            ref(e.nameLoc, propLocation(e.prop), write)
        }
    }

    private fun memberCall(e: MemberCallExpr, owner: String) {
        val q = e.qualified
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
                ref(e.loc, callTarget(e), false)
                expressions(e.args, owner)
            }
            is ObjectLitExpr -> {
                ref(e.loc, classLocation(e.cls), false)
                for (f in e.fields) {
                    ref(f.nameLoc, propLocation(f.prop), false)
                    expr(f.expr ?: f.value, owner)
                }
            }
            is InvokeExpr -> {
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
                    variable(AnalysisSymKind.Parameter, p.name, owner, p.loc, p.loc, typeText(p.typeNode, t), false)
                }
                expr(e.body, owner)
            }
            is TupleExpr -> expressions(e.elems, owner)
            is IndexExpr -> {
                expr(e.target, owner)
                expressions(e.args, owner)
            }
            is NotNullExpr -> expr(e.operand, owner)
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
            is CastExpr -> expr(e.operand, owner)
            is IfExpr -> {
                expr(e.cond, owner)
                expr(e.thenBranch, owner)
                expr(e.elseBranch, owner)
            }
            is WhenExpr -> {
                val v = e.subjectVar
                if (v != null) stmt(v, owner, e.lbrace)
                expr(e.subject, owner)
                for (b in e.branches) {
                    for (cond in b.conds) expr(cond.expr, owner)
                    expr(b.body, owner)
                }
            }
            is TryExpr -> {
                expr(e.operand, owner)
                expr(e.handler, owner)
            }
            is TryBlockExpr -> {
                expr(e.body, owner)
                for (c in e.catches) {
                    variable(AnalysisSymKind.Local, c.name, owner, c.nameLoc,
                        syntax?.paramRange(c.nameLoc, false) ?: c.nameLoc, typeText(c.typeNode, c.sym?.type), false)
                    expr(c.body, owner)
                }
            }
            else -> {}
        }
    }
}
