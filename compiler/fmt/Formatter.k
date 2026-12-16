// `kit fmt` (docs/design/tooling.md §3): the entry points and everything above the level of expressions, from
// the file down to declarations, blocks and statements. Expressions are in FormatExpr.k. Both build one document
// (Doc.k) from the AST, in source order, as Comments.k requires.

// `source` formatted, or null after reporting why it cannot be: a file with syntax errors is left alone.

import kit.collection.*
import kit.core.*

fun formatSource(source: SourceText, diags: Diagnostics): String? {
    val file = parseSourceWithTrivia(source, diags)
    if (diags.hasErrors()) return null
    val trivia = file.trivia!!
    val formatter = Formatter(source, CommentCursor(source, trivia))
    val result = renderDoc(formatter.file(file), kFmtLineWidth)
    val problem = fmtCheck(source, trivia, result)
    if (problem != null) {
        diags.error(Span(source.fileId, 0, 0), "kit fmt: internal error, the file is left as it is: $problem")
        return null
    }
    return result
}

fun formatText(path: String, text: String, diags: Diagnostics): String? {
    val src = diags.addSource(path, text.toByteArray())
    return formatSource(src, diags)
}

// Guards against a formatter bug reaching a file: what is wrong with `result` as a formatting of `source`, or
// null. It must parse, and hold every comment as often as the source does.
private fun fmtCheck(source: SourceText, trivia: ArrayList<Trivia>, result: String): String? {
    val diags = Diagnostics()
    val again = parseSourceWithTrivia(diags.addSource(source.path, result.toByteArray()), diags)
    if (diags.hasErrors()) return "the result does not parse (${diags.errors[0].message})"
    val before = fmtCommentCounts(source, trivia)
    val after = fmtCommentCounts(again.source!!, again.trivia!!)
    for (text in before.keys) {
        if ((after.counts.get(text) ?: 0) != (before.counts.get(text) ?: 0)) return "the comment '$text' is not kept"
    }
    if (after.total != before.total) return "comments are added"
    return null
}

private class FmtCommentCounts {
    val keys: ArrayList<String> = ArrayList<String>()
    val counts: HashMap<String, Int> = HashMap<String, Int>()
    var total: Int = 0
}

// The comments of a file by their text, whitespace at the ends of lines aside.
private fun fmtCommentCounts(source: SourceText, trivia: ArrayList<Trivia>): FmtCommentCounts {
    val result = FmtCommentCounts()
    for (t in trivia) {
        if (t.kind == TriviaKind.BlankLine) continue
        val sb = StringBuilder()
        for (i in t.span.start until t.span.end()) {
            val b = source.bytes[i].toInt()
            if (b != ' '.code && b != '\t'.code && b != '\r'.code) sb.appendByte(source.bytes[i])
        }
        val text = sb.toString()
        val n = result.counts.get(text)
        if (n == null) result.keys.add(text)
        result.counts.put(text, (n ?: 0) + 1)
        result.total++
    }
    return result
}

// One `import` with the comments that move with it.
private class FmtImport(val decl: ImportDecl) {
    val lead: ArrayList<Doc> = ArrayList<Doc>()
    val tail: DocList = DocList()

    fun compare(other: FmtImport): Int {
        val byPath = decl.path.compareTo(other.decl.path)
        if (byPath != 0) return byPath
        if (decl.star != other.decl.star) return if (decl.star) 1 else -1
        return decl.alias.compareTo(other.decl.alias)
    }

    fun text(): String =
        if (decl.star) "import ${decl.path}.*"
        else if (decl.alias.isEmpty()) "import ${decl.path}"
        else "import ${decl.path} as ${decl.alias}"
}

// A member of a class body, or a struct field that the parser made a constructor parameter.
private class FmtMember(val start: Int, val member: ClassMember?, val field: CtorParam?)

class Formatter(val source: SourceText, val comments: CommentCursor) {
    val exprs: ExprFormatter = ExprFormatter(this)
    private var pkgPrefix: String = ""
    // The name of the class or struct whose `constructor fun` is being written, else "".
    var ctorClass: String = ""

    // --- The file ---

    fun file(file: AstFile): Doc {
        val out = DocList()
        if (!file.pkg.isEmpty()) {
            pkgPrefix = "${file.pkg}."
            comments.leadingCommentsBefore(file.pkgLoc.start, out, false)
            out.text("package ${file.pkg}")
        }
        if (!file.imports.isEmpty()) imports(file.imports, out)
        var headed = !file.pkg.isEmpty() || !file.imports.isEmpty()
        // The four lists are each in source order.
        var g = 0
        var f = 0
        var k = 0
        var a = 0
        val none = source.bytes.size + 1
        while (true) {
            val gs = if (g < file.globals.size()) file.globals[g].startLoc.start else none
            val fs = if (f < file.funs.size()) file.funs[f].startLoc.start else none
            val ks = if (k < file.classes.size()) file.classes[k].startLoc.start else none
            val tas = if (a < file.aliases.size()) file.aliases[a].startLoc.start else none
            var first = gs
            if (fs < first) first = fs
            if (ks < first) first = ks
            if (tas < first) first = tas
            if (first == none) break
            comments.leadingCommentsBefore(first, out, headed)
            headed = false
            if (first == gs) {
                out.add(global(file.globals[g]))
                g++
            } else if (first == fs) {
                out.add(function(file.funs[f]))
                f++
            } else if (first == ks) {
                out.add(classDecl(file.classes[k]))
                k++
            } else {
                out.add(typeAlias(file.aliases[a]))
                a++
            }
        }
        comments.dangling(none, out)
        return out.toDoc()
    }

    private fun imports(decls: ArrayList<ImportDecl>, out: DocList) {
        val sorted = ArrayList<FmtImport>()
        for (i in 0 until decls.size()) {
            val d = decls[i]
            if (i == 0) {
                comments.trailing(d.loc.start, out)
                comments.detachedBefore(d.loc.start, out)
            }
            val imp = FmtImport(d)
            // A comment at the end of the line above is the `package`'s or the previous import's.
            val above = DocList()
            comments.trailing(d.loc.start, above)
            for (c in above.docs) {
                if (sorted.isEmpty()) out.add(c) else sorted.last().tail.add(c)
            }
            imp.lead.addAll(comments.takeBefore(d.loc.start))
            comments.trailingCommentOnSameLine(d.endLoc.end(), imp.tail)
            sorted.add(imp)
        }
        // Insertion sort, which keeps equal imports in order.
        for (i in 1 until sorted.size()) {
            val imp = sorted[i]
            var at = i
            while (at > 0 && sorted[at - 1].compare(imp) > 0) {
                sorted[at] = sorted[at - 1]
                at--
            }
            sorted[at] = imp
        }
        var i = 0
        var firstLine = true
        while (i < sorted.size()) {
            var same = i + 1
            while (same < sorted.size() && sorted[same].compare(sorted[i]) == 0) same++
            // A blank line between the `package` or file comment and the imports.
            if (firstLine && !out.isEmpty()) out.hardLine()
            firstLine = false
            for (j in i until same) {
                for (c in sorted[j].lead) {
                    if (!out.isEmpty()) out.hardLine()
                    out.add(c)
                }
            }
            if (!out.isEmpty()) out.hardLine()
            out.text(sorted[i].text())
            for (j in i until same) {
                if (!sorted[j].tail.isEmpty()) out.add(sorted[j].tail.toDoc())
            }
            i = same
        }
    }

    // --- Types ---

    private fun unqualified(name: String): String =
        if (!pkgPrefix.isEmpty() && name.startsWith(pkgPrefix)) name.substring(pkgPrefix.length) else name

    fun typeText(t: TypeNode): String {
        val sb = StringBuilder()
        appendType(sb, t)
        return sb.toString()
    }

    fun typeArgsText(args: ArrayList<TypeNode>): String {
        if (args.isEmpty()) return ""
        val sb = StringBuilder()
        sb.append("<")
        appendTypes(sb, args)
        sb.append(">")
        return sb.toString()
    }

    private fun appendTypes(sb: StringBuilder, types: ArrayList<TypeNode>) {
        for (i in 0 until types.size()) {
            if (i > 0) sb.append(", ")
            appendReturnType(sb, types[i])
        }
    }

    // A type with its error side, `E!T` or `!T`.
    private fun appendReturnType(sb: StringBuilder, t: TypeNode) {
        val errors = t.errors
        if (errors != null) {
            appendType(sb, errors)
            sb.append("!")
        } else if (t.inferredErrors) {
            sb.append("!")
        }
        appendType(sb, t)
    }

    private fun appendType(sb: StringBuilder, t: TypeNode) {
        if (t.isErrorSet) {
            if (t.args.isEmpty()) {
                sb.append("{}")
            } else {
                sb.append("{ ")
                appendTypes(sb, t.args)
                sb.append(" }")
            }
        } else if (t.isFunc) {
            if (t.nullable) sb.append("(")
            sb.append("(")
            appendTypes(sb, t.args)
            sb.append(") -> ")
            appendReturnType(sb, t.retType!!)
            if (t.nullable) sb.append(")")
        } else if (t.name.startsWith("__tuple.")) {
            val names = t.name.substring(8)
            var from = 0
            sb.append("(")
            for (i in 0 until t.args.size()) {
                var end = from
                while (end < names.length && names.byteAt(end).toInt() != '.'.code) end++
                if (i > 0) sb.append(", ")
                sb.append(names.substring(from, end))
                sb.append(": ")
                appendReturnType(sb, t.args[i])
                from = end + 1
            }
            sb.append(")")
        } else {
            sb.append(t.name)
            if (!t.args.isEmpty()) {
                sb.append("<")
                appendTypes(sb, t.args)
                sb.append(">")
            }
        }
        if (t.nullable) sb.append("?")
    }

    private fun typeParamsText(params: ArrayList<TypeParam>): String {
        if (params.isEmpty()) return ""
        val sb = StringBuilder()
        sb.append("<")
        for (i in 0 until params.size()) {
            val p = params[i]
            if (i > 0) sb.append(", ")
            if (p.isError) sb.append("error ")
            sb.append(p.name)
            val bound = p.bound
            if (bound != null) {
                sb.append(": ")
                appendType(sb, bound)
            }
            if (p.emptyDefault) sb.append(" = {}")
        }
        sb.append(">")
        return sb.toString()
    }

    // --- Declarations ---

    private fun visibility(isPrivate: Boolean, isInternal: Boolean): String =
        if (isPrivate) "private " else if (isInternal) "internal " else ""

    private fun global(g: GlobalDecl): Doc {
        val out = DocList()
        out.text(visibility(g.isPrivate, g.isInternal))
        out.text(if (g.isVal) "val " else "var ")
        out.text(unqualified(g.name))
        val tn = g.typeNode
        if (tn != null) out.text(": ${typeText(tn)}")
        out.text(" =")
        out.add(exprs.assigned(g.init))
        return out.toDoc()
    }

    private fun typeAlias(alias: TypeAliasDecl): Doc {
        val out = DocList()
        out.text(visibility(alias.isPrivate, alias.isInternal))
        val target = alias.target
        if (target.isErrorSet && !target.args.isEmpty() && !target.nullable) {
            out.text("error set ${unqualified(alias.name)} = ")
            val members = DocList()
            for (i in 0 until target.args.size()) {
                val m = target.args[i]
                if (i > 0) {
                    members.text(",")
                    comments.lineEnd(m.loc.start, members)
                    members.line()
                }
                comments.inlineBefore(m.loc.start, members)
                members.text(typeText(m))
            }
            if (!target.args.isEmpty()) comments.beforeClose(target.args[0].loc.start, '}'.code, members)
            val body = DocList()
            body.text("{")
            val inner = DocList()
            inner.line()
            inner.add(dGroup(members.toDoc()))
            body.add(dIndent(inner.toDoc()))
            body.line()
            body.text("}")
            out.add(dGroup(body.toDoc()))
        } else {
            out.text("type ${unqualified(alias.name)} = ${typeText(target)}")
        }
        return out.toDoc()
    }

    private fun nativeText(name: String): String {
        val sb = StringBuilder()
        sb.append("@Native(\"")
        for (i in 0 until name.length) {
            val b = name.byteAt(i)
            val c = b.toInt()
            if (c == '"'.code || c == '\\'.code || c == '$'.code) sb.append("\\")
            if (c == '\n'.code) sb.append("\\n")
            else if (c == '\t'.code) sb.append("\\t")
            else if (c == '\r'.code) sb.append("\\r")
            else sb.appendByte(b)
        }
        sb.append("\")")
        return sb.toString()
    }

    private fun function(fn: FunDecl): Doc {
        val out = DocList()
        if (fn.isTest) {
            out.text("@Test")
            out.hardLine()
        }
        if (!fn.nativeName.isEmpty()) {
            out.text(nativeText(fn.nativeName))
            out.hardLine()
        }
        out.text(visibility(fn.isPrivate, fn.isInternal))
        if (fn.isProtected) out.text("protected ")
        if (fn.isFinal) out.text("final ")
        if (fn.isOverride) out.text("override ")
        if (fn.isOperator) out.text("operator ")
        if (fn.isExternal) out.text("external ")
        if (fn.isConstructor) out.text("constructor ")
        out.text("fun ")
        if (!fn.typeParams.isEmpty()) out.text("${typeParamsText(fn.typeParams)} ")
        out.text(if (fn.isOperator && fn.name == "__equals") "equals" else unqualified(fn.name))
        val starts = ArrayList<Int>()
        for (p in fn.params) starts.add(p.loc.start)
        out.add(exprs.delimited("(", ')', starts, fn.loc.start, { i ->
            val p = fn.params[i]
            dText("${p.name}: ${typeText(p.typeNode)}")
        }))
        val ret = fn.retType
        if (ret != null) {
            val sb = StringBuilder()
            sb.append(": ")
            appendReturnType(sb, ret)
            out.text(sb.toString())
        }
        val body = fn.body
        if (body != null) {
            if (fn.exprBody) {
                out.text(" =")
                out.add(exprs.assigned(body))
            } else {
                out.text(" ")
                out.add(block(body as BlockExpr))
            }
        }
        return out.toDoc()
    }

    private fun ctorParam(p: CtorParam): Doc {
        val out = DocList()
        if (p.offset >= 0) out.text("@FieldOffset(${p.offset}) ")
        out.text(visibility(p.isPrivate, p.isInternal))
        if (p.kind == CtorParamKind.Val) out.text("val ")
        else if (p.kind == CtorParamKind.Var) out.text("var ")
        out.text("${p.name}: ${typeText(p.typeNode)}")
        return out.toDoc()
    }

    private fun ctorParams(params: ArrayList<CtorParam>, from: Int): Doc {
        val starts = ArrayList<Int>()
        for (p in params) starts.add(p.loc.start)
        return exprs.delimited("(", ')', starts, from, { i -> ctorParam(params[i]) })
    }

    private fun superType(s: SuperTypeEntry): Doc {
        val out = DocList()
        out.text(s.name)
        out.text(typeArgsText(s.typeArgs))
        if (s.hasCtorCall) out.add(exprs.arguments(s.ctorArgs, s.loc.start))
        val delegate = s.delegate
        if (delegate != null) out.text(" by $delegate")
        return out.toDoc()
    }

    private fun supertypes(entries: ArrayList<SuperTypeEntry>): Doc {
        val list = DocList()
        for (i in 0 until entries.size()) {
            val s = entries[i]
            if (i > 0) {
                list.text(",")
                comments.lineEnd(s.loc.start, list)
                list.line()
            }
            // Behind the `:` of the first, a comment has no line to itself.
            if (i == 0) comments.safeBefore(s.loc.start, list)
            else comments.inlineBefore(s.loc.start, list)
            list.add(superType(s))
        }
        return dGroup(dIndent(list.toDoc()))
    }

    private fun classDecl(cd: ClassDecl): Doc {
        val out = DocList()
        if (!cd.layout.isEmpty()) {
            out.text("@StructLayout(LayoutKind.${cd.layout})")
            out.hardLine()
        }
        out.text(visibility(cd.isPrivate, cd.isInternal))
        val name = unqualified(cd.name)
        if (cd.isError) {
            out.text(if (cd.isErrorObject) "error object " else "error class ")
            out.text(name)
            if (!cd.isErrorObject) out.add(ctorParams(cd.params, cd.loc.start))
            return out.toDoc()
        }
        if (cd.isSealed) out.text("sealed ")
        if (cd.isEnum) out.text("enum ")
        out.text(if (cd.isTrait) "trait " else if (cd.isStruct) "struct " else if (cd.isObject) "object " else "class ")
        out.text(name)
        out.text(typeParamsText(cd.typeParams))
        if (cd.hasParens) out.add(ctorParams(cd.params, cd.loc.start))
        if (!cd.supertypes.isEmpty()) {
            out.text(" : ")
            out.add(supertypes(cd.supertypes))
        }
        if (cd.hasBody) {
            out.text(" ")
            out.add(classBody(cd, name))
        }
        return out.toDoc()
    }

    private fun initStart(blk: BlockExpr): Int {
        var at = blk.loc.start
        while (at > 0) {
            val b = source.bytes[at - 1].toInt()
            if (b != ' '.code && b != '\t'.code && b != '\r'.code && b != '\n'.code) break
            at--
        }
        return if (at >= 4 && source.textOf(at - 4, at) == "init") at - 4 else blk.loc.start
    }

    // The members written in the body, in source order.
    private fun bodyMembers(cd: ClassDecl): ArrayList<FmtMember> {
        val members = ArrayList<FmtMember>()
        for (m in cd.members) {
            var start = 0
            val prop = m.prop
            val method = m.method
            val init = m.initBlock
            if (prop != null) {
                if (prop.isDelegateField) continue
                start = prop.startLoc.start
            } else if (method != null) {
                if (method.isAccessor || method.isSynthetic) continue
                start = method.startLoc.start
            } else if (init != null) {
                start = initStart(init)
            }
            members.add(FmtMember(start, m, null))
        }
        if (!cd.isStruct || !cd.hasConstructorFuns) return members
        // The fields of such a struct were moved to its parameters; put them back where they were.
        val all = ArrayList<FmtMember>()
        var at = 0
        for (p in cd.params) {
            while (at < members.size() && members[at].start < p.loc.start) {
                all.add(members[at])
                at++
            }
            all.add(FmtMember(p.loc.start, null, p))
        }
        while (at < members.size()) {
            all.add(members[at])
            at++
        }
        return all
    }

    private fun member(cd: ClassDecl, className: String, m: FmtMember): Doc {
        val field = m.field
        if (field != null) return ctorParam(field)
        val cm = m.member!!
        val prop = cm.prop
        if (prop != null) return property(prop)
        val method = cm.method
        if (method != null) {
            if (method.isConstructor) ctorClass = className
            val doc = function(method)
            ctorClass = ""
            return doc
        }
        val out = DocList()
        out.text("init ")
        out.add(block(cm.initBlock!!))
        return out.toDoc()
    }

    private fun entryDoc(entry: EnumEntryDecl): Doc {
        if (entry.args.isEmpty()) return dText(entry.name)
        return dConcat2(dText(entry.name), exprs.arguments(entry.args, entry.loc.start))
    }

    // The entries of an enum, as many to a line as fit.
    private fun enumEntries(entries: ArrayList<EnumEntryDecl>, out: DocList) {
        for (i in 0 until entries.size()) {
            val e = entries[i]
            if (i == 0) {
                comments.leadingCommentsBefore(e.loc.start, out, false)
                out.add(entryDoc(e))
                continue
            }
            out.text(",")
            if (comments.hasBefore(e.loc.start)) {
                comments.leadingCommentsBefore(e.loc.start, out, false)
                out.add(entryDoc(e))
            } else {
                val next = DocList()
                next.line()
                next.add(entryDoc(e))
                out.add(dGroup(next.toDoc()))
            }
        }
    }

    private fun classBody(cd: ClassDecl, className: String): Doc {
        val members = bodyMembers(cd)
        val entries = cd.enumEntries
        val out = DocList()
        out.text("{")
        val rbrace = cd.rbrace.start
        var first = rbrace
        if (!entries.isEmpty()) first = entries[0].loc.start
        else if (!members.isEmpty()) first = members[0].start
        val opened = out.docs.size()
        comments.lineEnd(first, out)
        val commented = out.docs.size() > opened
        val inner = DocList()
        enumEntries(entries, inner)
        // `;` ends the entries of an enum that has members.
        if (cd.isEnum && !members.isEmpty()) {
            comments.beforeClose(first, ';'.code, inner)
            inner.text(";")
        }
        for (m in members) {
            comments.leadingCommentsBefore(m.start, inner, false)
            inner.add(member(cd, className, m))
        }
        comments.dangling(rbrace, inner)
        if (inner.isEmpty()) {
            if (commented) out.hardLine()
        } else if (members.isEmpty() && !entries.isEmpty()) {
            val lines = DocList()
            lines.line()
            lines.add(inner.toDoc())
            val whole = DocList()
            whole.add(dIndent(lines.toDoc()))
            whole.line()
            out.add(whole.toDoc())
            out.text("}")
            return dGroup(out.toDoc())
        } else {
            val lines = DocList()
            lines.hardLine()
            lines.add(inner.toDoc())
            out.add(dIndent(lines.toDoc()))
            out.hardLine()
        }
        out.text("}")
        return out.toDoc()
    }

    private fun property(p: PropertyDecl): Doc {
        val out = DocList()
        out.text(visibility(p.isPrivate, p.isInternal))
        if (p.isProtected) out.text("protected ")
        if (p.isLateinit) out.text("lateinit ")
        if (p.isInline) out.text("inline ")
        out.text(if (p.isVal) "val " else "var ")
        out.text(p.name)
        val tn = p.typeNode
        if (tn != null) out.text(": ${typeText(tn)}")
        val delegate = p.delegateInit
        val init = p.init
        if (delegate != null) {
            out.text(" by ")
            comments.safeBefore(startOf(delegate).start, out)
            out.add(exprs.expr(delegate, 0, false))
        } else if (init != null) {
            out.text(" =")
            out.add(exprs.assigned(init))
        } else {
            accessors(p, out)
        }
        return out.toDoc()
    }

    // `get()` and `set(v)`, in the order written. An abstract property has accessors without a body.
    private fun accessors(p: PropertyDecl, out: DocList) {
        var get = p.getter
        var set = p.setter
        if (get != null && get.body == null) get = null
        if (set != null && set.body == null) set = null
        if (get == null && set == null) return
        val setFirst = get != null && set != null && set.startLoc.start < get.startLoc.start
        val lines = DocList()
        for (i in 0 until 2) {
            val fn = if ((i == 0) != setFirst) get else set
            if (fn == null) continue
            comments.ownLinesBefore(fn.startLoc.start, lines)
            if (get != null && set != null) lines.hardLine() else lines.line()
            val body = fn.body!!
            if (fn === get) {
                lines.text("get()")
            } else {
                lines.text("set(${fn.params[0].name})")
            }
            if (fn.exprBody) {
                lines.text(" =")
                lines.add(exprs.assigned(body))
            } else {
                lines.text(" ")
                lines.add(block(body as BlockExpr))
            }
        }
        out.add(dGroup(dIndent(lines.toDoc())))
    }

    // --- Blocks and statements ---

    // Whether `blk` was written with braces (not made for a body that is a single statement).
    fun isBraced(blk: BlockExpr): Boolean =
        blk.loc.start < source.bytes.size && source.bytes[blk.loc.start].toInt() == '{'.code &&
            blk.rbrace.start > blk.loc.start

    private fun stmtStart(s: Stmt): Int = when (s) {
        is VarDeclStmt -> s.startLoc.start
        is AssignStmt -> startOf(s.target).start
        is ExprStmt -> s.loc.start
        is DestructureStmt -> s.loc.start
        is WhileStmt -> s.loc.start
        is DoWhileStmt -> s.loc.start
        is ForStmt -> s.loc.start
    }

    // The statements of a block or lambda body as lines, with the comments before `rbrace`.
    fun statements(stmts: ArrayList<Stmt>, rbrace: Int, out: DocList) {
        for (s in stmts) {
            comments.leadingCommentsBefore(stmtStart(s), out, false)
            out.add(statement(s))
        }
        comments.dangling(rbrace, out)
    }

    // The comments at the end of the line of the `{` before `stmts`.
    fun openingComments(stmts: ArrayList<Stmt>, rbrace: Int, out: DocList) {
        comments.lineEnd(if (stmts.isEmpty()) rbrace else stmtStart(stmts[0]), out)
    }

    fun block(blk: BlockExpr): Doc {
        val out = DocList()
        out.text("{")
        val rbrace = blk.rbrace.start
        val opened = out.docs.size()
        openingComments(blk.stmts, rbrace, out)
        val commented = out.docs.size() > opened
        val inner = DocList()
        statements(blk.stmts, rbrace, inner)
        if (!inner.isEmpty()) {
            val lines = DocList()
            lines.hardLine()
            lines.add(inner.toDoc())
            out.add(dIndent(lines.toDoc()))
            out.hardLine()
        } else if (commented) {
            out.hardLine()
        }
        out.text("}")
        return out.toDoc()
    }

    fun statement(s: Stmt): Doc {
        val out = DocList()
        when (s) {
            is ExprStmt -> out.add(exprs.statementExpr(s.expr))
            is VarDeclStmt -> {
                if (s.isRef) out.text("ref ")
                out.text(if (s.isVal) "val " else "var ")
                out.text(s.name)
                val tn = s.typeNode
                if (tn != null) out.text(": ${typeText(tn)}")
                out.text(" =")
                out.add(exprs.assigned(s.init))
            }
            is DestructureStmt -> {
                val starts = ArrayList<Int>()
                for (n in s.names) starts.add(n.loc.start)
                out.text(if (s.isVal) "val " else "var ")
                out.add(exprs.delimited("(", ')', starts, s.names[0].loc.start, { i -> dText(s.names[i].name) }))
                out.text(" =")
                out.add(exprs.assigned(s.init))
            }
            is AssignStmt -> {
                out.add(exprs.expr(s.target, 0, true))
                out.text(assignText(s.op))
                out.add(exprs.assigned(s.value))
            }
            is WhileStmt -> {
                out.text("while (")
                out.add(exprs.enclosed(s.cond))
                out.text(")")
                out.add(exprs.body(s.body))
            }
            is DoWhileStmt -> {
                out.text("do")
                out.add(exprs.body(s.body))
                out.text(" while (")
                out.add(exprs.enclosed(s.cond))
                out.text(")")
            }
            is ForStmt -> {
                out.text("for (")
                out.text(s.varName)
                val tn = s.varType
                if (tn != null) out.text(": ${typeText(tn)}")
                out.text(" in ")
                out.add(exprs.enclosed(s.iterable))
                out.text(")")
                out.add(exprs.body(s.body))
            }
        }
        return out.toDoc()
    }

    private fun assignText(op: BinaryOp?): String {
        if (op == null) return " ="
        return when (op) {
            BinaryOp.Add -> " +="
            BinaryOp.Sub -> " -="
            BinaryOp.Mul -> " *="
            BinaryOp.Div -> " /="
            else -> " %="
        }
    }
}
