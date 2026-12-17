import kit.collection.*
import kit.core.*
import kit.io.*
import kit.test.*

// Length-prefixed atoms and explicit list lengths keep the dump unambiguous,
// including for decoded string literals. Only parser-owned data is recorded.
private class FmtAstDump {
    private val out = StringBuilder()

    private fun atom(text: String) {
        out.append(text.length).append(":").append(text).append("\n")
    }

    private fun count(n: Int) {
        atom(stringOf(n))
    }

    private fun names(values: ArrayList<String>) {
        count(values.size())
        for (v in values) atom(v)
    }

    private fun types(values: ArrayList<TypeNode>) {
        count(values.size())
        for (v in values) type(v)
    }

    private fun type(t: TypeNode?) {
        if (t == null) {
            atom("absent")
            return
        }
        atom("type ${t.nullable} ${t.isFunc} ${t.isErrorSet} ${t.inferredErrors}")
        atom(t.name)
        types(t.args)
        type(t.retType)
        type(t.errors)
    }

    private fun typeParams(values: ArrayList<TypeParam>) {
        count(values.size())
        for (p in values) {
            atom(p.name)
            atom("${p.isError} ${p.emptyDefault}")
            type(p.bound)
        }
    }

    private fun exprs(values: ArrayList<Expr>) {
        count(values.size())
        for (v in values) expr(v)
    }

    private fun pair(tag: String, a: Expr, b: Expr) {
        atom(tag)
        expr(a)
        expr(b)
    }

    private fun expr(e: Expr?) {
        if (e == null) {
            atom("absent")
            return
        }
        when (e) {
            is IntLitExpr ->
                atom("int ${e.magnitude} ${e.negative} ${e.longSuffix} ${e.unsignedSuffix}")
            is DoubleLitExpr -> atom("double ${e.value} ${1.0 / e.value}")
            is BoolLitExpr -> atom("bool ${e.value}")
            is StringLitExpr -> {
                atom("string")
                atom(e.value)
            }
            is CharLitExpr -> atom("char ${e.value}")
            is NullLitExpr -> atom("null")
            is TemplateExpr -> {
                atom("template")
                exprs(e.parts)
            }
            is ThisExpr -> atom("this")
            is NameExpr -> {
                atom("name")
                atom(e.name)
            }
            is UnaryExpr -> {
                atom("unary ${e.op.name}")
                expr(e.operand)
            }
            is BinaryExpr -> pair("binary ${e.op.name}", e.lhs, e.rhs)
            is ChainExpr -> {
                atom("chain")
                count(e.ops.size())
                for (op in e.ops) atom(op.name)
                exprs(e.operands)
            }
            is IncDecExpr -> {
                atom("incdec ${e.increment} ${e.prefix}")
                expr(e.target)
            }
            is CallExpr -> {
                atom("call ${e.trailingLambda}")
                atom(e.callee)
                types(e.typeArgs)
                exprs(e.args)
            }
            is LambdaExpr -> {
                atom("lambda ${e.hasArrow}")
                count(e.params.size())
                for (p in e.params) {
                    atom(p.name)
                    type(p.typeNode)
                }
                expr(e.body)
            }
            is InvokeExpr -> {
                atom("invoke ${e.trailingLambda}")
                expr(e.target)
                exprs(e.args)
            }
            is MemberCallExpr -> {
                atom("member-call ${e.infix} ${e.safe} ${e.trailingLambda}")
                atom(e.name)
                expr(e.receiver)
                types(e.typeArgs)
                exprs(e.args)
            }
            is MemberExpr -> {
                atom("member ${e.safe}")
                atom(e.name)
                expr(e.receiver)
            }
            is TypeRefExpr -> {
                atom("type-ref")
                type(e.typeNode)
            }
            is ObjectLitExpr -> {
                atom("object-literal")
                atom(e.typeName)
                types(e.typeArgs)
                count(e.fields.size())
                for (f in e.fields) {
                    atom(f.name)
                    expr(f.value)
                }
            }
            is TupleExpr -> {
                atom("tuple")
                names(e.names)
                exprs(e.elems)
            }
            is TempExpr -> {
                atom("temp")
                expr(e.source)
            }
            is IndexExpr -> {
                atom("index")
                expr(e.target)
                exprs(e.args)
            }
            is NotNullExpr -> {
                atom("not-null")
                expr(e.operand)
            }
            is ElvisExpr -> pair("elvis", e.lhs, e.rhs)
            is RangeExpr -> {
                pair("range ${e.rangeKind.name} ${e.isUntilWord}", e.start, e.end)
                expr(e.step)
            }
            is IsExpr -> {
                atom("is ${e.negated}")
                expr(e.operand)
                type(e.target)
            }
            is CastExpr -> {
                atom("cast ${e.safe}")
                expr(e.operand)
                type(e.target)
            }
            is IfExpr -> {
                pair("if", e.cond, e.thenBranch)
                expr(e.elseBranch)
            }
            is WhenExpr -> {
                atom("when")
                expr(e.subject)
                stmt(e.subjectVar)
                count(e.branches.size())
                for (b in e.branches) {
                    atom("branch ${b.isElse}")
                    count(b.conds.size())
                    for (c in b.conds) {
                        atom(c.kind.name)
                        expr(c.expr)
                        type(c.typeTarget)
                    }
                    expr(b.body)
                }
            }
            is BlockExpr -> {
                atom("block")
                count(e.stmts.size())
                for (s in e.stmts) stmt(s)
            }
            is ReturnExpr -> {
                atom("return")
                expr(e.value)
            }
            is ThrowExpr -> {
                atom("throw")
                expr(e.value)
            }
            is TryExpr -> {
                atom("try ${e.kind.name}")
                expr(e.operand)
                expr(e.handler)
            }
            is TryBlockExpr -> {
                atom("try-block")
                expr(e.body)
                count(e.catches.size())
                for (c in e.catches) {
                    atom(c.name)
                    type(c.typeNode)
                    expr(c.body)
                }
            }
            is BreakExpr -> atom("break")
            is ContinueExpr -> atom("continue")
        }
    }

    private fun stmt(s: Stmt?) {
        if (s == null) {
            atom("absent")
            return
        }
        when (s) {
            is ExprStmt -> {
                atom("expr-stmt")
                expr(s.expr)
            }
            is VarDeclStmt -> {
                atom("local ${s.isVal} ${s.isRef}")
                atom(s.name)
                type(s.typeNode)
                expr(s.init)
            }
            is DestructureStmt -> {
                atom("destructure ${s.isVal}")
                count(s.names.size())
                for (n in s.names) atom(n.name)
                expr(s.init)
            }
            is AssignStmt -> pair("assign ${s.op?.name ?: "-"}", s.target, s.value)
            is WhileStmt -> pair("while", s.cond, s.body)
            is DoWhileStmt -> pair("do-while", s.body, s.cond)
            is ForStmt -> {
                atom("for")
                atom(s.varName)
                type(s.varType)
                expr(s.iterable)
                expr(s.body)
            }
        }
    }

    private fun function(f: FunDecl?) {
        if (f == null) {
            atom("absent")
            return
        }
        atom(f.name)
        atom(f.bindingKind.annotation)
        atom(f.bindingName)
        atom(
            "${f.exprBody} ${f.isPrivate} ${f.isInternal} ${f.isProtected} ${f.isExternal} ${f.isAbstract}"
        )
        atom(
            "${f.isOverride} ${f.isFinal} ${f.isOperator} ${f.isTest} ${f.isAccessor} ${f.isConstructor} ${f.isSynthetic}"
        )
        typeParams(f.typeParams)
        count(f.params.size())
        for (p in f.params) {
            atom(p.name)
            atom(stringOf(p.inferred))
            type(p.typeNode)
        }
        type(f.retType)
        expr(f.body)
    }

    private fun property(p: PropertyDecl?) {
        if (p == null) {
            atom("absent")
            return
        }
        atom(p.name)
        atom(
            "${p.isVal} ${p.isPrivate} ${p.isInternal} ${p.isProtected} ${p.isLateinit} ${p.isInline}"
        )
        atom("${p.isDelegated} ${p.isDelegateField} ${p.isLiteralField} ${p.offset}")
        type(p.typeNode)
        expr(p.init)
        expr(p.delegateInit)
        function(p.getter)
        function(p.setter)
    }

    private fun klass(c: ClassDecl) {
        atom(c.name)
        atom(c.layout)
        atom("${c.isPrivate} ${c.isInternal} ${c.isSealed} ${c.isEnum} ${c.isTrait} ${c.isStruct}")
        atom(
            "${c.explicitLayout} ${c.isError} ${c.isErrorObject} ${c.hasConstructorFuns} ${c.hasBody} ${c.hasParens}"
        )
        typeParams(c.typeParams)
        count(c.params.size())
        for (p in c.params) {
            atom(p.name)
            atom("${p.kind.name} ${p.isPrivate} ${p.isInternal} ${p.offset}")
            type(p.typeNode)
        }
        count(c.supertypes.size())
        for (s in c.supertypes) {
            atom(s.name)
            types(s.typeArgs)
            atom(s.delegate ?: "")
            atom(stringOf(s.hasCtorCall))
            exprs(s.ctorArgs)
        }
        count(c.enumEntries.size())
        for (e in c.enumEntries) {
            atom(e.name)
            exprs(e.args)
        }
        count(c.members.size())
        for (m in c.members) {
            atom(m.kind.name)
            property(m.prop)
            expr(m.initBlock)
            function(m.method)
        }
    }

    fun file(f: AstFile): String {
        atom(f.pkg)
        val imports = ArrayList<String>()
        for (i in f.imports) imports.add("${i.path} ${i.star} ${i.alias}")
        names(fmtSorted(imports, true))
        count(f.globals.size())
        for (g in f.globals) {
            atom(g.name)
            atom("${g.isVal} ${g.isPrivate} ${g.isInternal}")
            type(g.typeNode)
            expr(g.init)
        }
        count(f.funs.size())
        for (fn in f.funs) function(fn)
        count(f.classes.size())
        for (c in f.classes) klass(c)
        count(f.aliases.size())
        for (a in f.aliases) {
            atom(a.name)
            atom("${a.isPrivate} ${a.isInternal}")
            type(a.target)
        }
        count(f.tuples.size())
        for (t in f.tuples) {
            atom(t.className())
            atom(stringOf(t.named))
            names(t.fields)
        }
        return out.toString()
    }
}

private fun fmtSorted(values: ArrayList<String>, unique: Boolean): ArrayList<String> {
    for (i in 1 until values.size()) {
        val value = values[i]
        var at = i
        while (at > 0 && values[at - 1].compareTo(value) > 0) {
            values[at] = values[at - 1]
            at--
        }
        values[at] = value
    }
    if (!unique) return values
    val result = ArrayList<String>()
    for (v in values) if (result.isEmpty() || result.last() != v) result.add(v)
    return result
}

private fun trimCommentLine(line: String): String {
    var end = line.length
    while (end > 0) {
        val b = line.byteAt(end - 1).toInt()
        if (b != ' '.code && b != '\t'.code && b != '\r'.code) break
        end--
    }
    return line.substring(0, end)
}

private fun fmtComments(source: SourceText, diags: Diagnostics): ArrayList<String> {
    val result = ArrayList<String>()
    for (t in lexSourceWithTrivia(source, diags).trivia) {
        if (t.kind == TriviaKind.BlankLine) continue
        val text = source.textOf(t.span)
        val comment = StringBuilder()
        comment.append(t.kind.name).append(":")
        var start = 0
        for (i in 0 until text.length) {
            if (text.byteAt(i).toInt() != '\n'.code) continue
            comment.appendLine(trimCommentLine(text.substring(start, i)))
            start = i + 1
        }
        comment.append(trimCommentLine(text.substring(start)))
        result.add(comment.toString())
    }
    return result
}

fun toolingFmtPrint(path: String, input: String) {
    val diags = Diagnostics()
    val result = formatText(path, input, diags)
    if (result == null || diags.hasErrors()) print(diags.formatAll()) else print(result)
}

fun toolingFmtRefused(input: String) {
    val diags = Diagnostics()
    val result = formatText("broken.k", input, diags)
    if (result == null && diags.hasErrors()) print(diags.formatAll())
}

fun toolingFmtInvariants(path: String, input: String, reorderComments: Boolean) {
    val d1 = Diagnostics()
    val formatted = formatText(path, input, d1)
    if (formatted == null || d1.hasErrors()) {
        println("format failed: ${d1.formatAll()}")
        return
    }

    val d2 = Diagnostics()
    val twice = formatText(path, formatted, d2)
    if (twice != formatted || d2.hasErrors()) {
        println("idempotency failed: ${d2.formatAll()}")
        if (twice != null) print(unifiedDiff(path, formatted, twice))
    }

    val parseDiags = Diagnostics()
    val before = parseDiags.addSource(path, input.toByteArray())
    val after = parseDiags.addSource(path, formatted.toByteArray())
    val oldAst = FmtAstDump().file(parseSourceWithTrivia(before, parseDiags))
    val newAst = FmtAstDump().file(parseSourceWithTrivia(after, parseDiags))
    if (oldAst != newAst) {
        println("AST changed")
        print(unifiedDiff(path, oldAst, newAst))
    }

    // Sorting imports can move their attached comments. That fixture checks
    // their new placement explicitly and compares the full multiset here.
    var oldComments = fmtComments(before, parseDiags)
    var newComments = fmtComments(after, parseDiags)
    if (reorderComments) {
        oldComments = fmtSorted(oldComments, false)
        newComments = fmtSorted(newComments, false)
    }
    if (oldComments.size() != newComments.size()) println("comment count changed")
    else
        for (i in 0 until oldComments.size()) {
            if (oldComments[i] != newComments[i]) {
                println("comment changed at $i: [${oldComments[i]}] -> [${newComments[i]}]")
                break
            }
        }
    if (parseDiags.hasErrors()) println(parseDiags.formatAll())
}

fun toolingFmtDiff(path: String, before: String, after: String) {
    print(unifiedDiff(path, before, after))
}

private fun fmtCases(): Array<String> = arrayOf(
    "empty", "whitespace", "imports", "declarations", "types", "literals", "precedence", "wrap",
    "comments"
)

private fun fmtInput(name: String): String = when (name) {
    "empty" -> ""
    "whitespace" -> "\n  \n\t\n"
    else -> fixture(name)
}

private fun checkInvariants(path: String, input: String, reorder: Boolean) {
    val failures = captureOutput { toolingFmtInvariants(path, input, reorder) }
    if (failures != "") panic("$path: $failures")
}

private fun assertOnce(output: String, part: String) {
    val first = output.indexOf(part)
    assertThat(output).contains(part)
    assertThat(output.indexOf(part, first + 1)).isEqualTo(-1)
}

private fun fragments(output: String, expected: Array<String>) {
    for (fragment in expected) assertThat(output).contains(fragment)
}

private fun diff(before: String, after: String): String =
    captureOutput { toolingFmtDiff("src/t.k", before, after) }

@Test
fun tooling_fmt_syntax_and_rewrites() {
    for (name in fmtCases()) {
        val path = name + ".k"
        val out = captureOutput { toolingFmtPrint(path, fmtInput(name)) }
        if (path == "empty.k" || path == "whitespace.k") {
            assertThat(out).isEqualTo("")
        } else if (path == "imports.k") {
            assertThat(out).isEqualTo(
                "package example\n\nimport a.b.*\n// alias lead\n// duplicate lead\n" +
                    "import a.b.C as D  // alias tail\n// duplicate tail\n// z lead\nimport z.q  // z tail\n\nfun id(x: Int) = x\n"
            )
        } else if (path == "declarations.k") {
            fragments(
                out,
                arrayOf(
                    "@Test\nprivate fun testMarker() {}",
                    "@Native(\"fmt_native\")\nprivate external fun stub(): Int",
                    "internal sealed trait Closed {}", "trait Named", "protected fun id(): Int",
                    "internal enum class Simple", "A, B;",
                    "override fun toString(): String = \"label\"",
                    "override fun hashCode(): ULong = 42uL",
                    "class Wrapped(val field: Named) : Named by field",
                    "protected final override fun id(): Int = 1",
                    "override operator fun equals(other: Any): Boolean",
                    "private inline val buffer = Array<Int>(1)",
                    "private lateinit var name: String", "val x by delegate", "get() = 1", "set(v)",
                    "struct Point(val x: Int, val y: Int)",
                    "@StructLayout(LayoutKind.Explicit)\ninternal struct Bits",
                    "@FieldOffset(0) val word: Int",
                    "internal constructor fun make(word: Int): Bits = Bits { word }",
                    "constructor fun make(b: Int): Foo = Foo { a = 1, b }"
                )
            )
            assertOnce(out, "fun toString(")
            assertOnce(out, "fun hashCode(")
            assertOnce(out, ";")
            assertThat(out.contains("__equals")).isFalse()
        } else if (path == "types.k") {
            fragments(
                out,
                arrayOf(
                    "error object A", "object Bare\n",
                    "private object Config : Named(\"x\") {\n    val a = 1\n",
                    "error class B(val n: Int)", "error set S = { A, B }",
                    "type Pair = (x: Int, y: String)?", "type Callback = ((Int) -> Int)?",
                    "fun fail(): S!Int", "fun infer(): !Int", "fun union(): { A, B }!Int",
                    "(x = 1, y = \"two\")", "(1, 2)"
                )
            )
        } else if (path == "literals.k") {
            fragments(
                out,
                arrayOf(
                    "= 0xFF", "= 1_000L", "= 1u", "= 3.14", "= -5", "= -1.5", "= -(-5)",
                    "= (-5).toString()", "'\\n'", "\"\"\"\n    first\n    second\n    \"\"\"",
                    "\$\"\"\"\n    hi \$x \${a + b}\n    \"\"\"", "\"hi \$x \${a + b}\""
                )
            )
        } else if (path == "precedence.k") {
            fragments(
                out,
                arrayOf(
                    "a - (b - c)", "(a < b) < c", "a < b <= c", "!(a && b)", "try? (a ?: b)",
                    "try? a ?: b", "if (a)", "if (b) c\n    } else d", "foo(1) { x -> x }",
                    "foo({ x -> x })", "0..10", "0..<10", "0 until 10 step 2", "10 downTo 0"
                )
            )
            assertThat(out.contains(";")).isFalse()
        } else if (path == "wrap.k") {
            fragments(
                out,
                arrayOf(
                    "fun signature(\n", "call(\n",
                    "firstVeryLongArgumentName, secondVeryLongArgumentName",
                    "\n        .secondVeryLongMethodName", " +\n"
                )
            )
            var start = 0
            while (start < out.length) {
                val end = out.indexOf("\n", start)
                assertThat(end >= start && end - start <= 100).isTrue()
                start = end + 1
            }
        } else if (path == "comments.k") {
            fragments(
                out,
                arrayOf(
                    "// leading\n/// function docs\n", "fun block() {\n    // empty block\n}",
                    "/** class docs */\nclass Empty {\n    /* empty class */\n}",
                    "when {\n    // empty when\n}",
                    "val x = 1  // tail\n\n/* ordinary\n * block */", "val y = 2\n// end of file\n"
                )
            )
            assertThat(out.contains("\n\n\n")).isFalse()
        }
    }

    for (broken in arrayOf("fun broken(", "fun broken() {", "val broken = \"unclosed")) {
        assertThat(captureOutput { toolingFmtRefused(broken) }).contains("broken.k:")
    }
}

@Test
fun tooling_fmt_invariants() {
    for (name in fmtCases()) {
        val path = name + ".k"
        checkInvariants(path, fmtInput(name), path == "imports.k")
    }
}

@Test
fun tooling_fmt_diff() {
    assertThat(diff("same\n", "same\n")).isEqualTo("")

    val headers = "--- a/src/t.k\n+++ b/src/t.k\n"
    assertThat(
        diff("skip\na\nb\nc\nold\nd\ne\nf\nskip\n", "skip\na\nb\nc\nnew\nd\ne\nf\nskip\n")
    ).isEqualTo(headers + "@@ -2,7 +2,7 @@\n a\n b\n c\n-old\n+new\n d\n e\n f\n")
    assertThat(diff("a\n1\n2\n3\n4\n5\n6\n7\nb\n", "A\n1\n2\n3\n4\n5\n6\n7\nB\n")).isEqualTo(
        headers + "@@ -1,4 +1,4 @@\n-a\n+A\n 1\n 2\n 3\n" + "@@ -6,4 +6,4 @@\n 5\n 6\n 7\n-b\n+B\n"
    )
    assertThat(diff("a\n1\n2\n3\n4\n5\n6\nb\n", "A\n1\n2\n3\n4\n5\n6\nB\n")).isEqualTo(
        headers + "@@ -1,8 +1,8 @@\n-a\n+A\n 1\n 2\n 3\n 4\n 5\n 6\n-b\n+B\n"
    )
    assertThat(diff("first\nlast\n", "first\nadded\nlast\n")).isEqualTo(
        headers + "@@ -1,2 +1,3 @@\n first\n+added\n last\n"
    )
    assertThat(diff("first\nremoved\nlast\n", "first\nlast\n")).isEqualTo(
        headers + "@@ -1,3 +1,2 @@\n first\n-removed\n last\n"
    )
    assertThat(diff("", "a\nb\n")).isEqualTo(headers + "@@ -0,0 +1,2 @@\n+a\n+b\n")
    assertThat(diff("a\nb\n", "")).isEqualTo(headers + "@@ -1,2 +0,0 @@\n-a\n-b\n")
    assertThat(diff("a", "a\n")).isEqualTo(
        headers + "@@ -1,1 +1,1 @@\n-a\n\\ No newline at end of file\n+a\n"
    )
    assertThat(diff("a\n", "a")).isEqualTo(
        headers + "@@ -1,1 +1,1 @@\n-a\n+a\n\\ No newline at end of file\n"
    )
}

@Test
fun tooling_fmt_repo_corpus() {
    for (path in arrayOf(
        "compiler/Diag.k", "compiler/syntax/SourceText.k", "compiler/fmt/Doc.k",
        "compiler/fmt/Formatter.k", "std/kit/json/Json.k", "std/kit/io/IO.k", "driver/src/Project.k"
    )) {
        checkInvariants(path, try! readFileText(path), false)
    }
}
