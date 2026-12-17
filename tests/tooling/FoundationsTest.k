import kit.collection.*
import kit.core.*
import kit.io.*
import kit.test.*

private fun toolingSource(text: String): SourceText = makeSourceText(0, "t.k", text.toByteArray())

fun toolingLineCol(text: String) {
    val src = toolingSource(text)
    val sb = StringBuilder()
    sb.append("lines=").append(src.lineCount()).append(":")
    for (off in -1..text.length + 1) {
        val at = src.lineCol(off)
        sb.append(" ").append(at.line).append(",").append(at.col)
    }
    print(sb.toString())
}

fun toolingLines(text: String) {
    val src = toolingSource(text)
    for (i in -1..src.lineCount()) println("$i[${src.lineText(i)}]")
    for (line in 0..src.lineCount() + 1) print("${src.lineStartOffset(line)} ")
}

// `offset=line:character>offsetOfThatPosition` for every offset.
fun toolingLspRoundTrip(text: String) {
    val src = toolingSource(text)
    for (off in 0..text.length) {
        val p = src.toLspPos(off)
        print("$off=${p.line}:${p.character}>${src.fromLspPos(p.line, p.character)};")
    }
}

fun toolingFromLsp(text: String, line: Int, character: Int) {
    print("${toolingSource(text).fromLspPos(line, character)}")
}

fun toolingInvalidUtf8() {
    val bytes = Array<UByte>(4)
    bytes[0] = 97.toUByte()
    bytes[1] = 255.toUByte()
    bytes[2] = 195.toUByte()  // a lead byte with nothing after it
    bytes[3] = 98.toUByte()
    val src = makeSourceText(0, "t.k", bytes)
    bytes[0] = 122.toUByte()  // the source keeps its own copy
    val p = src.toLspPos(4)
    println("${src.textOf(0, 4)} ${p.character} ${src.fromLspPos(0, 3)}")
    println(
        "[${src.textOf(-5, 1)}][${src.textOf(3, 99)}][${src.textOf(2, 2)}][${src.textOf(3, 1)}]"
    )
}

fun toolingSpans() {
    val a = Span(0, 2, 3)
    val b = Span(0, 10, 4)
    val m = a.merge(b)
    println("${a.end()} ${m.start} ${m.len} ${m == Span(0, 2, 12)} ${a != b} ${b.merge(a) == m}")
    println("${noSpan().merge(a) == a} ${a.merge(noSpan()) == a} ${a.merge(Span(1, 0, 100)) == a}")
    println("${a.hashCode() == Span(0, 2, 3).hashCode()} ${a.isValid()} ${noSpan().isValid()}")
}

fun toolingSlices() {
    val src = toolingSource("hello hello")
    val x = src.slice(0, 5)
    val y = src.slice(Span(0, 6, 5))
    println(
        "${x.equalsSlice(y)} ${x == y} ${x == src.slice(0, 5)} ${x.equalsSlice(src.slice(0, 4))}"
    )
    println("${x.equalsString("hello")} ${x.equalsString("hell")} ${x.equalsString("hellp")}")
    println(
        "${x.startsWith("he")} ${x.startsWith("")} ${x.startsWith("hello!")} ${x.startsWith("el")}"
    )
    println(
        "${x.contentHash() == "hello".hashCode()} ${x.byteAt(1).toInt()} ${x.isEmpty()} ${src.slice(3, 0).isEmpty()}"
    )
    val sb = StringBuilder()
    sb.append("<")
    y.appendTo(sb)
    sb.append(">")
    println("${x.toString()}${sb.toString()}${src.textOf(Span(0, 4, 3))}")
}

fun toolingTrivia(text: String) {
    val diags = Diagnostics()
    val src = diags.addSource("t.k", text.toByteArray())
    val lexed = lexSourceWithTrivia(src, diags)
    for (t in lexed.trivia) println("${t.kind.name} ${t.span.start} [${src.textOf(t.span)}]")
    if (diags.hasErrors()) println(diags.formatAll())
}

// The tokens as `[source](text)`, and how many there are without trivia collection.
fun toolingTokens(text: String) {
    val diags = Diagnostics()
    val src = diags.addSource("t.k", text.toByteArray())
    val tokens = lexSource(src, diags)
    for (t in tokens) print("[${src.textOf(t.loc)}](${t.text})")
    println(" ${tokens.size() == lexSourceWithTrivia(src, diags).tokens.size()}")
    if (diags.hasErrors()) println(diags.formatAll())
}

fun toolingParse(text: String) {
    val diags = Diagnostics()
    val src = diags.addSource("t.k", text.toByteArray())
    val file = parseSourceWithTrivia(src, diags)
    val trivia = file.trivia
    println(
        "${file.source === src} ${if (trivia == null) -1 else trivia.size()} ${file.funs.size()}"
    )
    if (diags.hasErrors()) println(diags.formatAll())
}

fun toolingDiagnostics() {
    val diags = Diagnostics()
    val src = diags.addSource("a.k", "abc\ndef\n".toByteArray())
    println("${src.fileId} ${diags.hasErrors()} ${diags.count()}")
    diags.warning(Span(0, 0, 3), "unused thing", "unused")
    diags.warning(Span(0, 0, 3), "unused thing", "unused")
    println("${diags.hasErrors()} ${diags.count()} ${diags.warnings.size()} [${diags.formatAll()}]")
    val notes = ArrayList<DiagNote>()
    notes.add(DiagNote(Span(0, 0, 1), "declared here"))
    diags.error(Span(0, 5, 1), "bad", "E1", notes)
    diags.error(Span(0, 5, 1), "bad")
    diags.error(noSpan(), "global")
    println("${diags.hasErrors()} ${diags.count()}")
    for (d in diags.allDiagnostics())
        println("${d.severity.name} '${d.code}' ${d.message} ${d.notes.size()}")
    println(diags.formatAll())
    val at = diags.lineColOf(Span(0, 5, 1))
    val none = diags.lineColOf(noSpan())
    println("${at.line},${at.col} ${none.line},${none.col}")
    val virtual = diags.addFile("virtual")
    println(
        "$virtual ${diags.sourceOf(virtual) == null} ${diags.sourceOf(7) == null} ${diags.sourceOf(0)?.path ?: "-"}"
    )
}
private fun toolingType(t: TypeNode): String {
    val sb = StringBuilder()
    sb.append(t.name)
    if (!t.args.isEmpty()) {
        sb.append("<")
        for (a in t.args) sb.append(toolingType(a))
        sb.append(">")
    }
    if (t.nullable) sb.append("?")
    return sb.toString()
}

private fun toolingExpr(e: Expr): String = when (e) {
    is NameExpr -> "name(${e.name})"
    is MemberExpr -> "member(${toolingExpr(e.receiver)},'${e.name}',${e.safe})"
    is CallExpr -> "call(${e.callee},${e.args.size()})"
    else -> "other"
}

private fun toolingCheckReceiver(e: Expr, stringType: SemType) {
    if (e is MemberExpr)
        println("receiver ${e.receiver.type.name()} ${e.receiver.type === stringType}")
}

// What the parser keeps of a broken file, then what the checker makes of it.
fun toolingRecover(text: String) {
    val diags = Diagnostics()
    val program = Program()
    program.addModule("app", false)
    addSource(text.toByteArray(), "t.k", 0, diags, program)
    val file = program.files[0]
    for (imp in file.imports) println("import '${imp.path}' ${imp.incomplete}")
    for (f in file.funs) {
        print("fun ${f.name}(")
        for (p in f.params) print("${p.name}:${toolingType(p.typeNode)}")
        print(")")
        val body = f.body
        if (body is BlockExpr) {
            for (s in body.stmts) {
                if (s is ExprStmt) print(" [${toolingExpr(s.expr)}]")
                if (s is VarDeclStmt) print(" [val ${s.name} = ${toolingExpr(s.init)}]")
            }
        } else if (body != null) print(" = ${toolingExpr(body)}")
        println("")
    }
    for (c in file.classes) println("class ${c.name}")
    Checker(program, diags).run()
    for (f in file.funs) {
        val body = f.body
        if (body is BlockExpr) {
            for (s in body.stmts)
                if (s is ExprStmt) toolingCheckReceiver(s.expr, program.types.stringT)
        } else if (body != null) toolingCheckReceiver(body, program.types.stringT)
    }
    println(diags.formatAll())
}

@Test
fun tooling_source_text_and_span() {
    // Offsets -1 and size+1 clamp to the ends.
    assertThat(captureOutput { toolingLineCol("ab\ncd") }).isEqualTo(
        "lines=2: 1,1 1,1 1,2 1,3 2,1 2,2 2,3 2,3"
    )
    assertThat(captureOutput { toolingLineCol("a\r\nb\r\n") }).isEqualTo(
        "lines=3: 1,1 1,1 1,2 1,3 2,1 2,2 2,3 3,1 3,1"
    )
    assertThat(captureOutput { toolingLineCol("") }).isEqualTo("lines=1: 1,1 1,1 1,1")
    assertThat(captureOutput { toolingLines("ab\r\ncd\r\n") }).isEqualTo(
        "-1[]\n0[ab]\n1[cd]\n2[]\n3[]\n0 0 4 8 8 "
    )

    // é: 2 bytes, 1 UTF-16 unit; €: 3 bytes, 1 unit; 😀: 4 bytes, 2 units. An offset inside a code point maps to its
    // start.
    assertThat(captureOutput { toolingLspRoundTrip("é€😀x\nz") }).isEqualTo(
        "0=0:0>0;1=0:0>0;2=0:1>2;3=0:1>2;4=0:1>2;5=0:2>5;6=0:2>5;7=0:2>5;8=0:2>5;9=0:4>9;10=0:5>10;" +
            "11=1:0>11;12=1:1>12;"
    )
    assertThat(captureOutput { toolingLspRoundTrip("ab\ncd") }).isEqualTo(
        "0=0:0>0;1=0:1>1;2=0:2>2;3=1:0>3;4=1:1>4;5=1:2>5;"
    )
    assertThat(captureOutput { toolingFromLsp("é€😀x\nz", 0, 3) }).isEqualTo("5")  // between the two halves of 😀
    assertThat(captureOutput { toolingFromLsp("é€😀x\nz", 0, 100) }).isEqualTo("10")
    assertThat(captureOutput { toolingFromLsp("é€😀x\nz", -1, 0) }).isEqualTo("0")
    assertThat(captureOutput { toolingFromLsp("é€😀x\nz", 99, 99) }).isEqualTo("12")
    assertThat(captureOutput { toolingFromLsp("ab\r\ncd", 0, 99) }).isEqualTo("2")
    assertThat(captureOutput { toolingInvalidUtf8() }).isEqualTo("a??b 4 3\n[a][b][][]\n")

    assertThat(captureOutput { toolingSpans() }).isEqualTo(
        "5 2 12 true true true\ntrue true true\ntrue true false\n"
    )
    assertThat(captureOutput { toolingSlices() }).isEqualTo(
        "true false true false\ntrue false false\ntrue true false false\ntrue 101 false true\n" +
            "hello<hello>o h\n"
    )
}

@Test
fun tooling_lexer_trivia_and_docs() {
    assertThat(
        captureOutput { toolingTrivia("// one\n/* two */ val x = 1 // three\n/* a /* b */ c */") }
    ).isEqualTo(
        "LineComment 0 [// one]\nBlockComment 7 [/* two */]\nLineComment 27 [// three]\n" +
            "BlockComment 36 [/* a /* b */ c */]\n"
    )
    assertThat(
        captureOutput { toolingTrivia("/** doc */\n/// line doc\n///\n/** a /* b */ */") }
    ).isEqualTo(
        "DocComment 0 [/** doc */]\nDocComment 11 [/// line doc]\nDocComment 24 [///]\n" +
            "DocComment 28 [/** a /* b */ */]\n"
    )
    assertThat(
        captureOutput { toolingTrivia("/**/\n/*** stars */\n//// rule\n//\n/***/") }
    ).isEqualTo(
        "BlockComment 0 [/**/]\nBlockComment 5 [/*** stars */]\nLineComment 19 [//// rule]\n" +
            "LineComment 29 [//]\nBlockComment 32 [/***/]\n"
    )

    // Blank lines: one per empty line, whatever the whitespace in it; none between adjacent comments, after the last
    // line break, or inside a comment or a string.
    assertThat(captureOutput { toolingTrivia("a\n\n\nb") }).isEqualTo(
        "BlankLine 2 []\nBlankLine 3 []\n"
    )
    assertThat(captureOutput { toolingTrivia("a\n  \t\n   \nb") }).isEqualTo(
        "BlankLine 2 [  \t]\nBlankLine 6 [   ]\n"
    )
    assertThat(captureOutput { toolingTrivia("a\r\n\r\n  \r\nb\r\n") }).isEqualTo(
        "BlankLine 3 []\nBlankLine 5 [  ]\n"
    )
    assertThat(captureOutput { toolingTrivia("\nx") }).isEqualTo("BlankLine 0 []\n")
    assertThat(captureOutput { toolingTrivia("x\n\n") }).isEqualTo("BlankLine 2 []\n")
    assertThat(captureOutput { toolingTrivia("// a\n// b\n") }).isEqualTo(
        "LineComment 0 [// a]\nLineComment 5 [// b]\n"
    )
    assertThat(captureOutput { toolingTrivia("// a\r\n\r\n// b\r\n") }).isEqualTo(
        "LineComment 0 [// a]\nBlankLine 6 []\nLineComment 8 [// b]\n"
    )
    assertThat(captureOutput { toolingTrivia("x\n   ") }).isEqualTo("")
    assertThat(captureOutput { toolingTrivia("") }).isEqualTo("")
    assertThat(
        captureOutput { toolingTrivia("/* a\n\nb */ x\n\"\"\"\n\n  y\n\n\"\"\"\n") }
    ).isEqualTo("BlockComment 0 [/* a\n\nb */]\n")
    assertThat(captureOutput { toolingTrivia("\"\${\n\n// in a hole\n x}\"") }).isEqualTo(
        "BlankLine 4 []\nLineComment 5 [// in a hole]\n"
    )
    assertThat(captureOutput { toolingTrivia("/* open") }).isEqualTo(
        "t.k:1:1: error: unterminated block comment\n"
    )

    // Keywords, punctuation and names carry their text; literals are read through their spans.
    assertThat(
        captureOutput { toolingTokens("fun private foo(0x1F, 1.5, 'c', \"s\")<=..<") }
    ).isEqualTo(
        "[fun](fun)[private](private)[foo](foo)[(](()[0x1F]()[,](,)[1.5]()[,](,)['c']()[,](,)[\"s\"]()[)]())" +
            "[<=](<=)[..<](..<)[]() true\n"
    )
    assertThat(captureOutput { toolingTokens("\"a\${b}c\$d\"") }).isEqualTo(
        "[\"](\")[a]()[\${](\$)[b](b)[}](})[c]()[\$](\$)[d](d)[]()[\"](\")[]() true\n"
    )
    assertThat(captureOutput { toolingTokens("\$\$\"\"\"x\$\${y}z\"\"\"") }).isEqualTo(
        "[\$\$\"\"\"](\")[x]()[\$\${](\$)[y](y)[}](})[z]()[\"\"\"](\")[]() true\n"
    )

    assertThat(captureOutput { toolingParse("// c\n\nfun f() {}\n") }).isEqualTo("true 2 1\n")
    assertThat(captureOutput { toolingParse("fun f(0x1F: Int) {}\n") }).contains(
        "found number '0x1F'"
    )
    assertThat(captureOutput { toolingParse("fun f(1.50: Int) {}\n") }).contains(
        "found number '1.50'"
    )
    assertThat(
        captureOutput { toolingParse("fun f(): String = \"\"\"\n    a\n  b\n    \"\"\"\n") }
    ).contains(
        "t.k:3:1: error: a line of a raw string must start with the same whitespace as its closing quotes"
    )
}

@Test
fun tooling_diagnostics_structured() {
    assertThat(captureOutput { toolingDiagnostics() }).isEqualTo(
        "0 false 0\n" + "false 0 1 []\n" + "true 2\n" + "Error 'E1' bad 1\n" +
            "Error '' global 0\n" + "Warning 'unused' unused thing 0\n" + "a.k:2:2: error: bad\n" +
            "error: global\n" + "2,2 0,0\n" + "1 true true a.k\n"
    )
}

@Test
fun tooling_parser_recovery() {
    // A member still being typed keeps its receiver, which the checker types.
    var out = captureOutput { toolingRecover("fun f(s: String) { s. }\n") }
    assertThat(out).contains("fun f(s:String) [member(name(s),'',false)]\n")
    assertThat(out).contains("receiver String true\n")
    assertThat(out).contains("expected identifier after '.', found '}'")
    out = captureOutput { toolingRecover("fun f(s: String?) = s?.\n") }
    assertThat(out).contains("fun f(s:String?) = member(name(s),'',true)\n")
    assertThat(out).contains("receiver String? false\n")
    assertThat(out).contains("expected identifier after '?.'")

    // Unfinished argument and type argument lists keep what was read.
    out = captureOutput { toolingRecover("fun f() { foo(1, 2, }\n") }
    assertThat(out).contains("fun f() [call(foo,2)]\n")
    assertThat(out).contains("expected ')' to close the argument list, found '}'")
    out = captureOutput { toolingRecover("fun f(x: Box<Int, ) {}\n") }
    assertThat(out).contains("fun f(x:Box<Int>)\n")
    assertThat(out).contains("expected '>' to close the type arguments, found ')'")

    // Incomplete imports are recorded and ignored by the checker.
    out = captureOutput { toolingRecover("import foo.\nimport foo\nfun main() {}\n") }
    assertThat(out).contains("import 'foo' true\nimport 'foo' true\nfun main()\n")
    assertThat(out).contains("expected identifier or '*' after '.'")
    assertThat(out).contains("import of 'foo' needs a package")
    assertThat(out.contains("unresolved import")).isFalse()

    // Declarations that follow a broken one survive, soft keywords included.
    out = captureOutput {
        toolingRecover(
            "fun broken() { val x = a. }\nstruct Point(val x: Int)\ntrait Named { fun id(): Int }\n"
        )
    }
    assertThat(out).contains(
        "fun broken() [val x = member(name(a),'',false)]\nclass Point\nclass Named\n"
    )
    out = captureOutput {
        toolingRecover(
            "fun broken(x Int\nstruct Point(val x: Int)\ntrait Named { fun id(): Int }\n"
        )
    }
    assertThat(out).contains("fun broken(x:<error>)\nclass Point\nclass Named\n")
}
