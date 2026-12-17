import kit.collection.*
import kit.core.*
import kit.io.*
import kit.json.*
import kit.test.*

private fun v2Check(label: String, ok: Boolean) {
    if (!ok) println(label)
}

private fun v2Text(src: SourceText): String = src.textOf(0, src.bytes.size)

private fun v2End(src: SourceText, marker: String): Int {
    val at = v2Text(src).indexOf(marker)
    v2Check("missing marker '$marker' in ${src.path}", at >= 0)
    return at + marker.length
}

private fun v2Name(src: SourceText, marker: String, name: String): Span =
    Span(src.fileId, v2End(src, marker) - name.length, name.length)

private fun v2Completion(
    index: AnalysisIndex, src: SourceText, marker: String, expected: Array<String>, excluded: String
) {
    val labels = HashSet<String>()
    for (item in index.completionsAt(src.fileId, v2End(src, marker))) labels.add(item.label)
    for (name in expected) v2Check("completion '$name' after '$marker'", name in labels)
    if (!excluded.isEmpty())
        v2Check("filtered completion '$excluded' after '$marker'", excluded !in labels)
}

private fun v2Candidate(
    index: AnalysisIndex, src: SourceText, marker: String, label: String
): CompletionCandidate? {
    for (item in index.completionsAt(src.fileId, v2End(src, marker)))
        if (item.label == label) return item
    println("missing completion '$label' after '$marker'")
    return null
}

private fun v2Params(c: CompletionCandidate?): String {
    val params = c?.callParams ?: return "none"
    return joinToString(params, ",")
}

// Callables insert their parentheses unless they already follow. Symbols of packages that are not
// imported yet come with the edit that imports them.
private fun v2CallCompletions(index: AnalysisIndex, src: SourceText) {
    v2Check(
        "method inserts a call",
        v2Params(v2Candidate(index, src, "val a = box.dou", "doubled")) == ""
    )
    v2Check(
        "an existing paren suppresses the call",
        v2Candidate(index, src, "    box.doubled", "doubled")?.callParams == null
    )
    v2Check(
        "property inserts no call",
        v2Candidate(index, src, "val e = box.val", "value")?.callParams == null
    )
    val hidden = v2Candidate(index, src, "val b = hiddenN", "hiddenNumber")
    val edit = hidden?.importEdit
    v2Check(
        "auto-import of a function: ${edit?.newText}",
        edit != null && edit.newText == "import library.hiddenNumber\n" && v2Params(hidden) == ""
    )
    v2Check(
        "auto-import of a type",
        v2Candidate(index, src, "val d = Poi", "Point")?.importEdit?.newText ==
            "import library.Point\n"
    )
    v2Check(
        "auto-import keeps an existing paren out of the call",
        v2Candidate(index, src, "val c = hiddenNumber", "hiddenNumber")?.callParams == null
    )
    v2Check(
        "imported symbols need no edit",
        v2Candidate(index, src, "val g = Bo", "Box")?.importEdit == null
    )
    var offered = false
    for (item in index.completionsAt(src.fileId, v2End(src, "val f = ")))
        if (item.importEdit != null) offered = true
    v2Check("no auto-import without a typed prefix", !offered)
}

private fun v2Related(related: ArrayList<DefSite>): String {
    val names = ArrayList<String>()
    for (d in related) names.add(d.name)
    return joinToString(names, ",")
}

// Supertypes and subtypes are the direct ones: `Leaf : Mid : Reader` skips the transitive pair.
private fun v2TypeHierarchy(index: AnalysisIndex, src: SourceText) {
    val leaf = index.typeAt(src.fileId, v2Name(src, "class Leaf", "Leaf").start)
    val mid = index.typeAt(src.fileId, v2Name(src, "trait Mid", "Mid").start)
    val reader = index.typeAt(src.fileId, v2End(src, "import library.Reader") - 6)
    if (leaf == null || mid == null || reader == null) {
        println("type hierarchy items: $leaf $mid $reader")
        return
    }
    v2Check("supertypes of Leaf", v2Related(index.supertypesOf(leaf)) == "Mid")
    v2Check("supertypes of Mid", v2Related(index.supertypesOf(mid)) == "Reader")
    v2Check("subtypes of Mid", v2Related(index.subtypesOf(mid)) == "Leaf")
    v2Check(
        "subtypes of Reader: ${v2Related(index.subtypesOf(reader))}",
        v2Related(index.subtypesOf(reader)) == "Mid,Box"
    )
    v2Check("supertypes of Reader", v2Related(index.supertypesOf(reader)) == "")
    v2Check(
        "a local is no type", index.typeAt(src.fileId, v2Name(src, "(box", "box").start) == null
    )
}

private fun v2ParamHint(hints: ArrayList<InlayHintItem>, at: Int, label: String): Boolean {
    for (hint in hints) if (hint.offset == at && hint.label == label && hint.kind == 2) return true
    return false
}

// Arguments are labelled with their parameter's name, unless that is the argument itself or a lambda.
private fun v2ParameterHints(index: AnalysisIndex, src: SourceText) {
    val hints = index.inlayHints(src.fileId, 0, src.bytes.size)
    v2Check(
        "no parameter hint when the argument is a name equal to the parameter",
        !v2ParamHint(hints, v2End(src, "val h = Box("), "value:")
    )
    v2Check(
        "parameter hint before a first argument", v2ParamHint(hints, v2End(src, "    each("), "n:")
    )
    v2Check(
        "no parameter hint before a lambda",
        index.inlayHints(src.fileId, v2End(src, "each(3, "), v2End(src, "each(3, ")).isEmpty()
    )
}

private fun v2Signature(
    index: AnalysisIndex, src: SourceText, marker: String, count: Int, active: Int, parameter: Int,
    label: String
) {
    val help = index.signatureHelpAt(src.fileId, v2End(src, marker))
    if (help == null) {
        println("missing signature help at '$marker'")
        return
    }
    v2Check(
        "signature count and selection at '$marker'",
        help.signatures.size() == count && help.activeSignature == active &&
            help.activeParameter == parameter
    )
    if (help.activeSignature in 0..<help.signatures.size()) {
        val sig = help.signatures[help.activeSignature]
        v2Check("signature label at '$marker': ${sig.label}", sig.label.contains(label))
        v2Check(
            "active parameter at '$marker' has a type",
            parameter in 0..<sig.params.size() && !sig.params[parameter].typeText.isEmpty()
        )
    }
}

private fun v2Hint(hints: ArrayList<InlayHintItem>, at: Int, label: String): Boolean {
    for (hint in hints) if (hint.offset == at && hint.label == label && hint.kind == 1) return true
    return false
}

private fun v2Queries(index: AnalysisIndex, a: SourceText, b: SourceText) {
    v2Completion(index, b, "number = box.", arrayOf("get", "value", "read", "doubled"), "of")
    v2Completion(index, b, "number = box.g", arrayOf("get"), "value")
    v2Completion(index, b, "Point(number).", arrayOf("shifted", "x"), "get")
    v2Completion(index, b, "fromTrait = reader.", arrayOf("read", "doubled"), "get")
    v2Completion(index, b, "optional = maybe?.", arrayOf("get", "doubled"), "shifted")
    v2Completion(index, b, "label.", arrayOf("length"), "size")
    v2Completion(index, b, "values.", arrayOf("size", "lastIndex"), "length")
    v2Completion(index, b, "Color.", arrayOf("Red", "Blue"), "code")
    v2Completion(index, b, "Factory.", arrayOf("of"), "x")
    v2Completion(
        index, b, "    val value = ", arrayOf("number", "label", "Box", "infer", "return"),
        "recovered"
    )
    v2Completion(index, b, "import ", arrayOf("library"), "Box")
    v2Completion(index, b, "import library.", arrayOf("Box", "Reader", "choice"), "get")
    v2Completion(index, b, "catch { is ", arrayOf("Boom", "Fault"), "println")

    v2Check(
        "function inserts its parameter names",
        v2Params(v2Candidate(index, b, "    val value = ", "choice")) == "left,right" &&
            v2Params(v2Candidate(index, b, "    val value = ", "infer")) == "fail"
    )
    v2Check(
        "a class name is no call",
        v2Candidate(index, b, "    val value = ", "Box")?.callParams == null
    )

    v2Signature(index, b, "val selected = choice(", 2, 1, 0, "left: String")
    v2Signature(index, b, "choice(\"a\",", 2, 1, 1, "right: String")
    v2Signature(index, b, "val sum = choice(", 2, 0, 0, "left: Int")
    v2Signature(index, b, "val box = Box(", 1, 0, 0, "value: Int")
    v2Signature(index, b, "val applied = fn(1,", 1, 0, 1, "(Int, Int)")

    val hints = index.inlayHints(b.fileId, 0, b.bytes.size)
    val local = v2End(b, "var number")
    v2Check("inferred val type hint", v2Hint(hints, v2End(b, "val length"), ": Int"))
    v2Check("type hints drop the package", v2Hint(hints, v2End(b, "val fromFunction"), ": Point"))
    v2Check("no hint when a constructor is called", !v2Hint(hints, v2End(b, "val box"), ": Box"))
    v2Check("inferred var type hint", v2Hint(hints, local, ": Int"))
    v2Check("inferred lambda parameter hint", v2Hint(hints, v2End(b, "{ item"), ": Int"))
    v2Check(
        "inferred error set hint", v2Hint(hints, v2End(b, "fun infer(fail: Boolean): !"), "Boom")
    )
    v2Check(
        "parameter hint at a constructor argument",
        v2ParamHint(hints, v2End(b, "val box = Box("), "value:")
    )
    v2Check(
        "parameter hints follow the resolved overload",
        v2ParamHint(hints, v2End(b, "choice(\"a\", "), "right:") &&
            v2ParamHint(hints, v2End(b, "val sum = choice("), "left:")
    )
    var onClosure = false
    for (hint in hints)
        if (hint.kind == 2 && hint.offset == v2End(b, "val applied = fn(")) onClosure = true
    v2Check("no parameter hint for a function value call", !onClosure)
    val restricted = index.inlayHints(b.fileId, local - 1, local)
    v2Check(
        "range restricts inlay hints", restricted.size() == 1 && v2Hint(restricted, local, ": Int")
    )
    val explicit = v2End(b, "val explicit")
    v2Check("explicit type needs no hint", index.inlayHints(b.fileId, explicit, explicit).isEmpty())

    val box = v2Name(a, "class Box", "Box")
    val point = v2Name(a, "struct Point", "Point")
    val reader = v2Name(a, "trait Reader", "Reader")
    v2Check(
        "type definition of inferred local",
        index.typeDefinitionAt(b.fileId, v2Name(b, "val box", "box").start)?.nameSpan == box
    )
    v2Check(
        "type definition of a function call expression",
        index.typeDefinitionAt(
            b.fileId, v2Name(b, "val fromFunction = pointAt", "pointAt").start
        )?.nameSpan == point
    )
    v2Check(
        "type definition of trait parameter",
        index.typeDefinitionAt(
            b.fileId, v2Name(b, "fromTrait = reader", "reader").start
        )?.nameSpan == reader
    )
    val classes = HashSet<Span>()
    for (d in index.implementationsAt(a.fileId, reader.start)) classes.add(d.nameSpan)
    v2Check(
        "trait implementation locations",
        classes.size() == 2 && box in classes && v2Name(b, "class Other", "Other") in classes
    )
    val methods = HashSet<Span>()
    for (d in index.implementationsAt(a.fileId, v2Name(a, "    fun read", "read").start))
        methods.add(d.nameSpan)
    v2Check(
        "trait method implementation locations",
        methods.size() == 2 && v2Name(a, "override fun read", "read") in methods &&
            v2Name(b, "override fun read", "read") in methods
    )

    val symbols = index.workspaceSymbols("oIc")
    v2Check("case-insensitive substring workspace symbols", symbols.size() == 2)
    for (d in symbols)
        v2Check(
            "workspace symbol is a library overload", d.name == "choice" && d.fileId == a.fileId
        )
    for (name in arrayOf("println", "recovered", "label", "Red"))
        v2Check("workspace excludes '$name'", index.workspaceSymbols(name).isEmpty())

    val lenses = index.codeLenses(b.fileId)
    v2Check("run and test lenses", lenses.size() == 2)
    for (lens in lenses) {
        if (lens.targetName == "main")
            v2Check(
                "main lens",
                lens.title == "Run" && lens.command == "kit.runFile" &&
                    lens.span == v2Name(b, "fun main", "main")
            )
        else
            v2Check(
                "test lens",
                lens.title == "Run Test" && lens.command == "kit.runTest" &&
                    lens.targetName == "exampleTest" &&
                    lens.span == v2Name(b, "fun exampleTest", "exampleTest")
            )
    }
}

private fun v2Renamed(
    index: AnalysisIndex, src: SourceText, marker: String, old: String, name: String
): RenameResult {
    val span = v2Name(src, marker, old)
    val prepared = index.prepareRenameAt(src.fileId, span.start)
    v2Check("prepare rename at '$marker'", prepared?.span == span && prepared?.placeholder == old)
    val rename = index.renameAt(src.fileId, span.start, name)
    v2Check(
        "rename '$old' to '$name': ${rename.error}",
        rename.error.isEmpty() && !rename.edits.isEmpty()
    )
    return rename
}

private fun v2Refused(
    index: AnalysisIndex, src: SourceText, marker: String, old: String, name: String, reason: String
) {
    val rename = index.renameAt(src.fileId, v2Name(src, marker, old).start, name)
    v2Check(
        "refuse '$old' to '$name': ${rename.error}",
        rename.error == reason && rename.edits.isEmpty()
    )
}

private fun v2Renames(index: AnalysisIndex, a: SourceText, b: SourceText) {
    val klass = v2Renamed(index, b, "val box = Box", "Box", "Crate")
    v2Check(
        "class rename updates declaration",
        applySpanEdits(v2Text(a), klass.edits, a.fileId).contains("class Crate(val value: Int)")
    )
    val crateClient = applySpanEdits(v2Text(b), klass.edits, b.fileId)
    v2Check(
        "class rename updates import, constructor and type use",
        crateClient.contains("import library.Crate\n") &&
            crateClient.contains("val box = Crate(explicit)") &&
            crateClient.contains("maybe: Crate?")
    )

    val property = v2Renamed(index, b, "box.value", "value", "payload")
    v2Check(
        "property rename updates cross-file use",
        applySpanEdits(v2Text(b), property.edits, b.fileId).contains("val value = box.payload")
    )
    val propertyLib = applySpanEdits(v2Text(a), property.edits, a.fileId)
    v2Check(
        "property rename updates declaration and internal use",
        propertyLib.contains("class Box(val payload: Int)") &&
            propertyLib.contains("fun get(): Int = payload")
    )

    val trait = v2Renamed(index, a, "    fun read", "read", "fetch")
    val renamedLib = applySpanEdits(v2Text(a), trait.edits, a.fileId)
    val renamedClient = applySpanEdits(v2Text(b), trait.edits, b.fileId)
    v2Check(
        "trait rename moves the entire dispatch slot",
        !renamedLib.contains("read()") && !renamedClient.contains("read()") &&
            renamedLib.contains("    fun fetch(): Int") &&
            renamedLib.contains("override fun fetch()") &&
            renamedClient.contains("override fun fetch()") &&
            renamedClient.contains("reader.fetch()")
    )

    val local = v2Renamed(index, a, "        val x", "x", "number")
    v2Check(
        "renaming a local expands field shorthand",
        applySpanEdits(v2Text(a), local.edits, a.fileId).contains(
            "val number = input\n        return Factory { x = number }"
        )
    )
    val field = v2Renamed(index, a, "    val x", "x", "amount")
    v2Check(
        "renaming a property expands field shorthand across files",
        applySpanEdits(v2Text(b), field.edits, b.fileId).contains("val field = factory.amount") &&
            applySpanEdits(v2Text(a), field.edits, a.fileId).contains("Factory { amount = x }")
    )

    val choice = v2Renamed(index, b, "val sum = choice", "choice", "add")
    // The aliased fixture is checked on a separate index because a shared alias refuses the entire rename.
    val split = applySpanEdits(v2Text(b), choice.edits, b.fileId)
    v2Check(
        "renaming one overload splits the import",
        split.contains("import library.choice\n") && split.contains("import library.add\n") &&
            split.contains("val sum = add(1, 2)") &&
            split.contains("val selected = choice(\"a\", \"b\")")
    )
    val overloads = applySpanEdits(v2Text(a), choice.edits, a.fileId)
    v2Check(
        "only selected overload declaration changes",
        overloads.contains("fun add(left: Int") && overloads.contains("fun choice(left: String")
    )

    v2Refused(index, b, "val box", "box", "fun", "invalid identifier 'fun'")
    v2Refused(index, b, "val box", "box", "_", "invalid identifier '_'")
    v2Refused(
        index, b, "val box", "box", "number",
        "cannot rename 'box': 'number' already exists in scope"
    )
    val string = v2Name(b, "label: String", "String")
    v2Check("cannot prepare stdlib rename", index.prepareRenameAt(b.fileId, string.start) == null)
    v2Refused(index, b, "label: String", "String", "Text", "cannot rename this symbol")
}

private class V2Program(stdDir: String) {
    val diags = Diagnostics()
    val program = Program()
    val module = loadStd(stdDir)

    private fun loadStd(stdDir: String): Int {
        program.externalModule = program.addModule("std", false)
        for (path in testStdPaths(stdDir)) {
            val bytes = try readFileBytes(path) catch {
                else -> panic("cannot read $path")
            }
            addSource(bytes, path, 0, diags, program)
            program.numStdlibFiles++
        }
        return program.addModule("app", false)
    }

    fun add(path: String, text: String): SourceText {
        val id = program.files.size()
        addSource(text.toByteArray(), path, module, diags, program)
        return diags.sourceOf(id)!!
    }
}

fun toolingCheckAnalysisV2(stdDir: String, library: String, client: String, aliased: String) {
    val baseline = V2Program(stdDir)
    val a = baseline.add("library.k", library)
    val b = baseline.add("client.k", client)
    val index = analyzeProgram(baseline.program, baseline.diags)
    if (baseline.diags.hasErrors()) {
        println(baseline.diags.formatAll())
        return
    }
    v2Queries(index, a, b)
    v2Renames(index, a, b)

    val withAlias = V2Program(stdDir)
    val lib = withAlias.add("library.k", library)
    withAlias.add("aliased.k", aliased)
    val partial =
        withAlias.add("partial.k", "import library.Box\nfun partial(box: Box) { box.g }\n")
    val aliasIndex = analyzeProgram(withAlias.program, withAlias.diags)
    v2Check("partial member has a semantic error", withAlias.diags.hasErrors())
    v2Completion(aliasIndex, partial, "box.g", arrayOf("get"), "value")
    v2Refused(
        aliasIndex, lib, "fun choice", "choice", "add",
        "cannot split an aliased import shared by multiple overloads"
    )

    val typing = V2Program(stdDir)
    typing.add("library.k", library)
    val calls = typing.add(
        "calls.k",
        "import library.Box\nimport library.Reader\ntrait Mid : Reader\nclass Leaf : Mid {\n" +
            "    override fun read(): Int = 1\n}\nfun calls(box: Box) {\n    box.doubled()\n    val a = box.dou\n" +
            "    val e = box.val\n    val g = Bo\n    val b = hiddenN\n    val c = hiddenNumber()\n    val d = Poi\n" +
            "    val f = \n}\nfun each(n: Int, block: (Int) -> Int) {}\n" +
            "fun use(value: Int) {\n    val h = Box(value)\n    each(3, { x -> x })\n}\n"
    )
    val typingIndex = analyzeProgram(typing.program, typing.diags)
    v2CallCompletions(typingIndex, calls)
    v2ParameterHints(typingIndex, calls)
    v2TypeHierarchy(typingIndex, calls)
}

private fun v2Action(actions: ArrayList<CodeActionItem>, title: String): CodeActionItem? {
    for (action in actions) if (action.title == title) return action
    println("missing code action '$title'")
    return null
}

private fun v2CheckAction(
    actions: ArrayList<CodeActionItem>, src: SourceText, title: String, kind: String,
    expected: String
) {
    val action = v2Action(actions, title) ?: return
    val text = applySpanEdits(v2Text(src), action.edits, src.fileId)
    v2Check(
        "code action '$title' edits: $text",
        action.kind == kind && text != v2Text(src) && text.contains(expected)
    )
}

fun toolingCheckActionsV2(stdDir: String, library: String, fixes: String, broken: String) {
    val fixture = V2Program(stdDir)
    fixture.add("library.k", library)
    val clean = fixture.add("fixes.k", fixes)
    val bad = fixture.add("actions.k", broken)
    val index = analyzeProgram(fixture.program, fixture.diags)
    v2Check("code action fixture has semantic errors", fixture.diags.hasErrors())

    val warnings = HashSet<String>()
    for (d in fixture.diags.allDiagnostics()) if (d.loc.fileId == clean.fileId) warnings.add(d.code)
    for (code in arrayOf(
        "unused-import", "unused-variable", "redundant-safe-call", "redundant-not-null",
        "redundant-cast"
    )) v2Check("diagnostic for '$code'", code in warnings)
    val edits = index.safeAutoFixes(clean.fileId)
    val fixed = applySpanEdits(fixes, edits, clean.fileId)
    v2Check(
        "apply five safe fixes: $fixed",
        edits.size() == 5 && !fixed.contains("import library.Unused") &&
            fixed.contains("val _unused = 1") && fixed.contains("return safe + (x) + asserted") &&
            fixed.contains("val asserted = x\n") && fixed.contains("val safe = \"hello\".length")
    )

    val recheck = V2Program(stdDir)
    recheck.add("library.k", library)
    val fixedFile = recheck.add("fixes.k", fixed)
    val fixedIndex = analyzeProgram(recheck.program, recheck.diags)
    v2Check(
        "fixed program has zero diagnostics: ${recheck.diags.formatAll()}",
        recheck.diags.allDiagnostics().isEmpty()
    )
    v2Check("fixes are idempotent", fixedIndex.safeAutoFixes(fixedFile.fileId).isEmpty())

    val actions = index.codeActions(bad.fileId, 0, bad.bytes.size, fixture.diags)
    v2CheckAction(
        actions, bad, "Import library.hiddenNumber", "quickfix", "import library.hiddenNumber\n"
    )
    for (word in arrayOf("try", "try?", "try!"))
        v2CheckAction(actions, bad, "Add '$word'", "quickfix", "fun bad(): Int = $word risky()")
    v2CheckAction(
        actions, bad, "Implement missing members of Reader", "quickfix",
        "override fun read(): Int { panic(\"TODO\") }"
    )
    val organized = v2Action(actions, "Organize imports")
    if (organized != null) {
        val text = applySpanEdits(broken, organized.edits, bad.fileId)
        v2Check(
            "organize imports removes unused imports",
            organized.kind == "source.organizeImports" &&
                text.contains("import library.Reader\n") && !text.contains("import library.Unused")
        )
    }
}

private fun v2Doc(uri: String): JsonObject =
    jsonObject().put("textDocument", jsonObject().put("uri", uri))

private fun v2Position(line: Int, character: Int): JsonObject =
    jsonObject().put("line", line).put("character", character)

private fun v2Range(sl: Int, sc: Int, el: Int, ec: Int): JsonObject =
    jsonObject().put("start", v2Position(sl, sc)).put("end", v2Position(el, ec))

private fun v2Location(uri: String, line: Int, column: Int, len: Int): JsonObject =
    jsonObject().put("uri", uri).put("range", v2Range(line, column, line, column + len))

private fun v2At(uri: String, line: Int, column: Int): JsonObject =
    v2Doc(uri).put("position", v2Position(line, column))

private fun v2Exchange(server: LspServer, method: String, params: JsonObject): JsonObject {
    val message =
        jsonObject().put("jsonrpc", "2.0").put("id", 1).put("method", method).put("params", params)
    val replies = server.handleMessage(message.toJson())
    if (replies.size() != 1) {
        println("expected one response for $method, got $replies")
        return jsonObject()
    }
    val reply = (try? parseJson(replies[0]))?.asObject()
    v2Check(
        "JSON-RPC response envelope for $method: $reply",
        reply?.getString("jsonrpc") == "2.0" && reply?.getInt("id") == 1
    )
    return reply ?: jsonObject()
}

private fun v2Request(server: LspServer, method: String, params: JsonObject): JsonValue {
    val reply = v2Exchange(server, method, params)
    val value = reply["result"]
    v2Check("successful $method response: $reply", value != null && reply["error"] == null)
    return value ?: JsonNull()
}

private fun v2Capabilities(server: LspServer, root: String) {
    val initialized = v2Request(server, "initialize", jsonObject().put("rootUri", root))
    val caps = initialized.asObject()?.getObject("capabilities") ?: jsonObject()
    for (name in arrayOf(
        "referencesProvider", "inlayHintProvider", "typeDefinitionProvider",
        "implementationProvider", "workspaceSymbolProvider"
    )) v2Check("advertised $name", caps.getBool(name) == true)
    v2Check(
        "advertised completion triggers",
        caps.getObject("completionProvider")?.getArray("triggerCharacters") ==
            jsonArray().add(".").add("?")
    )
    v2Check(
        "advertised signature triggers",
        caps.getObject("signatureHelpProvider")?.getArray("triggerCharacters") ==
            jsonArray().add("(").add(",")
    )
    v2Check(
        "advertised prepare rename",
        caps.getObject("renameProvider")?.getBool("prepareProvider") == true
    )
    v2Check(
        "advertised action kinds",
        caps.getObject("codeActionProvider")?.getArray("codeActionKinds") ==
            jsonArray().add("quickfix").add("source.organizeImports").add("source.fixAll")
    )
    v2Check(
        "advertised code lenses",
        caps.getObject("codeLensProvider")?.getBool("resolveProvider") == false
    )
    for (name in arrayOf(
        "documentHighlightProvider", "foldingRangeProvider", "callHierarchyProvider",
        "typeHierarchyProvider"
    )) v2Check("advertised $name", caps.getBool(name) == true)
    val tokens = caps.getObject("semanticTokensProvider")
    v2Check(
        "advertised token range and delta",
        tokens?.getBool("range") == true && tokens?.getObject("full")?.getBool("delta") == true
    )
}

private fun v2Highlights(server: LspServer, main: String) {
    val highlights = v2Request(server, "textDocument/documentHighlight", v2At(main, 4, 8))
    val expected =
        jsonArray()
            .add(jsonObject().put("range", v2Range(4, 8, 4, 14)).put("kind", 3))
            .add(jsonObject().put("range", v2Range(6, 15, 6, 21)).put("kind", 2))
    v2Check("highlights of the widget local: $highlights", highlights == expected)
    val none = v2Request(server, "textDocument/documentHighlight", v2At(main, 8, 0))
    v2Check("no highlights off a symbol: $none", none == jsonArray())
}

private fun v2Folds(server: LspServer, main: String) {
    val folds = v2Request(server, "textDocument/foldingRange", v2Doc(main))
    val imports = jsonObject().put("startLine", 0).put("endLine", 1).put("kind", "imports").toJson()
    // `main` spans lines 3-7; its closing brace stays visible.
    val body = jsonObject().put("startLine", 3).put("endLine", 6).toJson()
    val actual = HashSet<String>()
    for (fold in (folds.asArray() ?: jsonArray()).items) actual.add(fold.toJson())
    v2Check("import and function folds: $folds", imports in actual && body in actual)
    // `editorTest() {}` fits on one line.
    v2Check("one-line declarations do not fold: $folds", actual.size() == 2)
}

private fun v2SemanticTokens(server: LspServer, main: String) {
    val full = v2Request(server, "textDocument/semanticTokens/full", v2Doc(main)).asObject()
    val data = full?.getArray("data") ?: jsonArray()
    val id = full?.getString("resultId")
    v2Check(
        "full tokens carry a result id: $full",
        id != null && data.size() > 0 && data.size() % 5 == 0
    )

    // The first token of a range response is relative to the start of the document.
    val range = v2Range(4, 0, 5, 0)
    val partial =
        v2Request(server, "textDocument/semanticTokens/range", v2Doc(main).put("range", range))
    val part = partial.asObject()?.getArray("data") ?: jsonArray()
    v2Check(
        "range tokens are a self-contained subset: $partial",
        part.size() > 0 && part.size() < data.size() && part.size() % 5 == 0 &&
            part[0].asInt() == 4 && part[1].asInt() == 8
    )

    val sameParams = v2Doc(main).put("previousResultId", id ?: "")
    val same = v2Request(server, "textDocument/semanticTokens/full/delta", sameParams).asObject()
    v2Check(
        "unchanged delta has no edits: $same",
        same?.getArray("edits") == jsonArray() && same?.getString("resultId") != id
    )
    val unknown = v2Doc(main).put("previousResultId", "no-such-result")
    val fallback = v2Request(server, "textDocument/semanticTokens/full/delta", unknown).asObject()
    v2Check(
        "unknown result id falls back to full tokens: $fallback", fallback?.getArray("data") == data
    )
}

private fun v2CallHierarchy(server: LspServer, main: String) {
    val prepared = v2Request(server, "textDocument/prepareCallHierarchy", v2At(main, 6, 22))
    val items = prepared.asArray() ?: jsonArray()
    val read = items[0].asObject() ?: jsonObject()
    v2Check(
        "prepared call hierarchy item: $prepared",
        items.size() == 1 && read.getString("name") == "read"
    )
    val notCallable = v2Request(server, "textDocument/prepareCallHierarchy", v2At(main, 4, 8))
    v2Check("a local is not callable: $notCallable", notCallable == jsonArray())

    val incoming = v2Request(server, "callHierarchy/incomingCalls", jsonObject().put("item", read))
    val callers = incoming.asArray() ?: jsonArray()
    val from = callers[0].asObject()?.getObject("from")
    v2Check(
        "main calls read: ${incoming.toJson()}",
        callers.size() == 1 && from?.getString("name") == "main" &&
            callers[0].asObject()?.getArray("fromRanges") == jsonArray().add(v2Range(6, 22, 6, 26))
    )

    val mainItem = v2Request(server, "textDocument/prepareCallHierarchy", v2At(main, 3, 4))
    val outgoing = v2Request(
        server, "callHierarchy/outgoingCalls",
        jsonObject().put("item", mainItem.asArray()?.get(0)?.asObject() ?: jsonObject())
    )
    var callsRead = false
    for (call in (outgoing.asArray() ?: jsonArray()).items)
        if (call.asObject()?.getObject("to")?.getString("name") == "read") callsRead = true
    v2Check("main calls read (outgoing): $outgoing", callsRead)
}

private fun v2TypeHierarchyProtocol(server: LspServer, lib: String, main: String) {
    val source = v2Request(server, "textDocument/prepareTypeHierarchy", v2At(lib, 2, 6))
    val items = source.asArray() ?: jsonArray()
    val trait = items[0].asObject() ?: jsonObject()
    v2Check(
        "prepared type hierarchy item: $source",
        items.size() == 1 && trait.getString("name") == "Source" && trait.getInt("kind") == 11
    )
    val subs = v2Request(server, "typeHierarchy/subtypes", jsonObject().put("item", trait))
    val widget = subs.asArray()?.get(0)?.asObject() ?: jsonObject()
    v2Check(
        "Widget implements Source: $subs",
        subs.asArray()?.size() == 1 && widget.getString("name") == "Widget" &&
            widget.getString("uri") == lib
    )
    val supers = v2Request(server, "typeHierarchy/supertypes", jsonObject().put("item", widget))
    v2Check(
        "Widget's supertype is Source: $supers",
        supers.asArray()?.size() == 1 &&
            supers.asArray()?.get(0)?.asObject()?.getString("name") == "Source"
    )
    val none = v2Request(server, "typeHierarchy/supertypes", jsonObject().put("item", trait))
    v2Check("Source has no supertypes: $none", none == jsonArray())
    val local = v2Request(server, "textDocument/prepareTypeHierarchy", v2At(main, 4, 8))
    v2Check("a local is no type: $local", local == jsonArray())
}

private fun v2FileWatching() {
    val server = LspServer()
    val caps = jsonObject().put(
        "workspace",
        jsonObject().put("didChangeWatchedFiles", jsonObject().put("dynamicRegistration", true))
    )
    v2Request(server, "initialize", jsonObject().put("capabilities", caps))
    val replies = server.handleMessage(
        jsonObject()
            .put("jsonrpc", "2.0")
            .put("method", "initialized")
            .put("params", jsonObject())
            .toJson()
    )
    val registration = (try? parseJson(if (replies.size() == 1) replies[0] else "{}"))?.asObject()
    val watchers =
        registration
            ?.getObject("params")
            ?.getArray("registrations")
            ?.get(0)
            ?.asObject()
            ?.getObject("registerOptions")
            ?.getArray("watchers")
    v2Check(
        "initialized registers file watchers: $replies",
        registration?.getString("method") == "client/registerCapability" &&
            registration?.getString("id") != null && watchers?.size() == 2
    )
    // The client's answer to that request needs no reply of its own.
    val answer = jsonObject().put("jsonrpc", "2.0").put("id", registration?.getString("id") ?: "")
    v2Check(
        "registration response is ignored",
        server.handleMessage(answer.put("result", JsonNull()).toJson()).isEmpty()
    )
    val change = jsonObject().put("uri", "file:///nowhere/Gone.k").put("type", 3)
    val event = jsonObject().put("changes", jsonArray().add(change))
    v2Check(
        "a watched file change outside any document is accepted",
        server
            .handleMessage(
                jsonObject()
                    .put("jsonrpc", "2.0")
                    .put("method", "workspace/didChangeWatchedFiles")
                    .put("params", event)
                    .toJson()
            )
            .isEmpty()
    )
}

private fun v2References(server: LspServer, main: String, lib: String) {
    val declaration = v2Location(lib, 6, 6, 6)
    val imported = v2Location(main, 0, 16, 6)
    val constructed = v2Location(main, 4, 17, 6)
    for (include in arrayOf(true, false)) {
        val params =
            v2At(main, 4, 17).put("context", jsonObject().put("includeDeclaration", include))
        val refs = v2Request(server, "textDocument/references", params).asArray() ?: jsonArray()
        val actual = HashSet<String>()
        for (ref in refs.items) actual.add(ref.toJson())
        v2Check(
            "references with includeDeclaration=$include: $refs",
            refs.size() == (if (include) 3 else 2) && declaration.toJson() in actual == include &&
                imported.toJson() in actual && constructed.toJson() in actual
        )
    }

    val range = v2Range(4, 17, 4, 23)
    val prepare = v2Request(server, "textDocument/prepareRename", v2At(main, 4, 17))
    v2Check(
        "prepare rename of Widget: $prepare",
        prepare == jsonObject().put("range", range).put("placeholder", "Widget")
    )
    val renamed =
        v2Request(server, "textDocument/rename", v2At(main, 4, 17).put("newName", "Gadget"))
    val changes = renamed.asObject()?.getObject("changes")
    val expectedLib =
        jsonArray().add(jsonObject().put("range", v2Range(6, 6, 6, 12)).put("newText", "Gadget"))
    val mainEdits = changes?.getArray(main) ?: jsonArray()
    val want = HashSet<String>()
    for (r in arrayOf(v2Range(0, 16, 0, 22), range))
        want.add(jsonObject().put("range", r).put("newText", "Gadget").toJson())
    v2Check(
        "rename groups edits by URI: $renamed",
        changes?.getArray(lib) == expectedLib && mainEdits.size() == 2
    )
    for (edit in mainEdits.items)
        v2Check("rename updates use or import: $edit", want.remove(edit.toJson()))
    v2Check("both main locations were edited", want.isEmpty())
    val refused = v2Exchange(server, "textDocument/rename", v2At(main, 4, 17).put("newName", "_"))
    val error = refused.getObject("error")
    v2Check(
        "rename refusal: $refused",
        error?.getInt("code") == -32602 &&
            error?.getString("message") == "invalid identifier '_'" && refused["result"] == null
    )
}

// The distinct kinds of the code actions answered for `context.only = [only]`, in first-seen order.
private fun v2ActionKinds(server: LspServer, main: String, only: String): String {
    val context = jsonObject().put("diagnostics", jsonArray()).put("only", jsonArray().add(only))
    val params = v2Doc(main).put("range", v2Range(0, 0, 10, 19)).put("context", context)
    val actions = v2Request(server, "textDocument/codeAction", params).asArray() ?: jsonArray()
    val kinds = ArrayList<String>()
    for (value in actions.items) {
        val kind = value.asObject()?.getString("kind") ?: continue
        if (kind !in kinds) kinds.add(kind)
    }
    return joinToString(kinds, " ")
}

private fun v2EditorActions(server: LspServer, main: String) {
    val hints =
        v2Request(server, "textDocument/inlayHint", v2Doc(main).put("range", v2Range(6, 0, 7, 0)))
    v2Check(
        "inlay hint response: ${hints.toJson()}",
        hints ==
            jsonArray().add(
                jsonObject()
                    .put("position", v2Position(6, 12))
                    .put("label", ": Int")
                    .put("kind", 1)
                    .put("paddingLeft", false)
                    .put("paddingRight", false)
            )
    )

    val params =
        v2Doc(main)
            .put("range", v2Range(0, 0, 10, 19))
            .put("context", jsonObject().put("diagnostics", jsonArray()))
    val actions = v2Request(server, "textDocument/codeAction", params).asArray() ?: jsonArray()
    var prefix = false
    var organize = false
    for (value in actions.items) {
        val action = value.asObject() ?: continue
        val edits = action.getObject("edit")?.getObject("changes")?.getArray(main)
        if (action.getString("title") == "Prefix unused variable 'unused' with '_'") {
            prefix =
                action.getString("kind") == "quickfix" && action.getBool("isPreferred") == true &&
                    edits ==
                        jsonArray().add(
                            jsonObject().put("range", v2Range(5, 8, 5, 8)).put("newText", "_")
                        )
        }
        if (action.getString("title") == "Organize imports") {
            organize =
                action.getString("kind") == "source.organizeImports" && edits != null &&
                    edits.size() == 1 &&
                    edits[0].asObject()?.getString("newText") == "import fixtures.Widget\n"
        }
    }
    v2Check("code action edits: $actions", prefix && organize)

    var fixAll: JsonObject? = null
    for (value in actions.items)
        if (value.asObject()?.getString("kind") == "source.fixAll") fixAll = value.asObject()
    val fixEdits = fixAll?.getObject("edit")?.getObject("changes")?.getArray(main)
    v2Check(
        "fix-all action covers the whole file: $actions", fixEdits != null && fixEdits.size() == 3
    )
    v2Check(
        "only quickfix: ${v2ActionKinds(server, main, "quickfix")}",
        v2ActionKinds(server, main, "quickfix") == "quickfix"
    )
    v2Check(
        "only source: ${v2ActionKinds(server, main, "source")}",
        v2ActionKinds(server, main, "source") == "source.organizeImports source.fixAll"
    )
    v2Check(
        "only fixAll: ${v2ActionKinds(server, main, "source.fixAll")}",
        v2ActionKinds(server, main, "source.fixAll") == "source.fixAll"
    )

    val lenses = v2Request(server, "textDocument/codeLens", v2Doc(main))
    val runFile =
        jsonObject()
            .put("title", "Run")
            .put("command", "kit.runFile")
            .put("arguments", jsonArray().add(main).add("main"))
    val runTest =
        jsonObject()
            .put("title", "Run Test")
            .put("command", "kit.runTest")
            .put("arguments", jsonArray().add(main).add("editorTest"))
    val expected =
        jsonArray()
            .add(jsonObject().put("range", v2Range(3, 4, 3, 8)).put("command", runFile))
            .add(jsonObject().put("range", v2Range(10, 4, 10, 14)).put("command", runTest))
    v2Check("code lens commands, locations and arguments: $lenses", lenses == expected)
}

private fun v2Open(
    project: String, main: String, extra: String, replies: ArrayList<String>
): LspServer {
    val server = LspServer()
    v2Request(server, "initialize", jsonObject().put("rootUri", filePathToUri(project)))
    val text = try! readFileText("$project/src/Main.k")
    val doc =
        jsonObject()
            .put("uri", main)
            .put("languageId", "kit")
            .put("version", 1)
            .put("text", text + extra)
    val open =
        jsonObject()
            .put("jsonrpc", "2.0")
            .put("method", "textDocument/didOpen")
            .put("params", jsonObject().put("textDocument", doc))
    replies.addAll(server.handleMessage(open.toJson()))
    return server
}

// Completion items for callables are snippets that put the cursor inside the inserted parentheses.
private fun v2CompletionSnippets(project: String, main: String) {
    val extra = "fun more(w: fixtures.Widget) {\n    w.re\n    val t = ma\n}\n"
    val server = v2Open(project, main, extra, ArrayList<String>())
    val members = v2Request(server, "textDocument/completion", v2At(main, 12, 8)).asObject()
    var read: JsonObject? = null
    for (value in (members?.getArray("items") ?: jsonArray()).items)
        if (value.asObject()?.getString("label") == "read") read = value.asObject()
    v2Check(
        "method completion is a snippet: $read",
        read?.getString("insertText") == "read()" && read?.getInt("insertTextFormat") == 2
    )
    val scope = v2Request(server, "textDocument/completion", v2At(main, 13, 14)).asObject()
    var mainItem: JsonObject? = null
    for (value in (scope?.getArray("items") ?: jsonArray()).items)
        if (value.asObject()?.getString("label") == "main") mainItem = value.asObject()
    v2Check(
        "function completion is a snippet: $mainItem",
        mainItem?.getString("insertText") == "main()" && mainItem?.getInt("insertTextFormat") == 2
    )
}

// Opening Main.k publishes its unused variables and import with the Unnecessary tag (editors fade them).
private fun v2UnusedTags(project: String, main: String) {
    val replies = ArrayList<String>()
    v2Open(project, main, "", replies)
    var unused = 0
    var tagged = 0
    for (raw in replies) {
        val params = (try? parseJson(raw))?.asObject()?.getObject("params") ?: continue
        if (params.getString("uri") != main) continue
        for (d in (params.getArray("diagnostics") ?: jsonArray()).items) {
            val item = d.asObject() ?: continue
            val code = item.getString("code")
            if (code != "unused-variable" && code != "unused-import") continue
            unused++
            if (item.getArray("tags") == jsonArray().add(1)) tagged++
        }
    }
    v2Check(
        "unused diagnostics carry the Unnecessary tag: $unused/$tagged", unused == 3 && tagged == 3
    )
}

fun toolingCheckLspV2(project: String) {
    val main = filePathToUri("$project/src/Main.k")
    val lib = filePathToUri("$project/src/Lib.k")
    val server = LspServer()
    v2Capabilities(server, filePathToUri(project))

    // Query before opening any document to exercise root discovery from disk.
    val symbols = v2Request(server, "workspace/symbol", jsonObject().put("query", "iDg"))
    val expected = jsonArray().add(
        jsonObject()
            .put("name", "Widget")
            .put("kind", 5)
            .put("containerName", "fixtures")
            .put("location", v2Location(lib, 6, 6, 6))
    )
    v2Check("workspace symbol from unopened Lib.k: $symbols", symbols == expected)
    val ignored = v2Request(server, "workspace/symbol", jsonObject().put("query", "Ignored"))
    v2Check("workspace excludes build/Ignored.k: $ignored", ignored == jsonArray())

    val completion = v2Request(server, "textDocument/completion", v2At(main, 6, 22)).asObject()
    val items = completion?.getArray("items") ?: jsonArray()
    var method = false
    var property = false
    for (value in items.items) {
        val item = value.asObject() ?: continue
        if (item.getString("label") == "read")
            method = item.getInt("kind") == 2 && item.getString("insertText") == "read"
        if (item.getString("label") == "value") property = item.getInt("kind") == 5
    }
    v2Check(
        "member completion response: $completion",
        completion?.getBool("isIncomplete") == false && method && property
    )

    val sig = v2Request(server, "textDocument/signatureHelp", v2At(main, 4, 24)).asObject()
    val signatures = sig?.getArray("signatures") ?: jsonArray()
    v2Check(
        "constructor signature response: $sig",
        sig?.getInt("activeSignature") == 0 && sig?.getInt("activeParameter") == 0 &&
            signatures.size() == 1 &&
            signatures[0].asObject()?.getArray("parameters") ==
                jsonArray().add(jsonObject().put("label", "value").put("documentation", "Int"))
    )

    v2References(server, main, lib)
    v2EditorActions(server, main)
    v2Highlights(server, main)
    v2Folds(server, main)
    v2SemanticTokens(server, main)
    v2CallHierarchy(server, main)
    v2TypeHierarchyProtocol(server, lib, main)
    v2FileWatching()
    v2UnusedTags(project, main)
    v2CompletionSnippets(project, main)

    val type = v2Request(server, "textDocument/typeDefinition", v2At(main, 4, 8))
    v2Check("type definition of inferred widget local: $type", type == v2Location(lib, 6, 6, 6))
    val implementations = v2Request(server, "textDocument/implementation", v2At(lib, 2, 6))
    v2Check(
        "trait implementation location: $implementations",
        implementations == jsonArray().add(v2Location(lib, 6, 6, 6))
    )
}

@Test
fun tooling_analysis_v2() {
    val library = fixture("LspV2Library")
    assertThat(
        captureOutput {
            toolingCheckAnalysisV2("std", library, fixture("LspV2Client"), fixture("LspV2Aliased"))
        }
    ).isEqualTo("")
    assertThat(
        captureOutput {
            toolingCheckActionsV2(
                "std", library, fixture("LspV2Fixes"), fixture("LspV2ActionErrors")
            )
        }
    ).isEqualTo("")
}

@Test
fun tooling_lsp_v2_protocol() {
    val project = try! canonicalPath("tests/data/lsp/v2")
    assertThat(try! readFileText("$project/build/Ignored.k")).contains("class Ignored")
    assertThat(captureOutput { toolingCheckLspV2(project) }).isEqualTo("")
}
