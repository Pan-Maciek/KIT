// `kit doc` (docs/design/tooling.md §5.1): prints the signature, doc comment and members of
// the symbols of a project, some .k files or the bundled std. Everything shown comes from an
// AnalysisIndex, the same snapshot the language server answers from.

import driver.*

// What a query printed. `output` is the text or JSON for stdout (empty for a failed text
// query) and `error` says why the query failed.
class DocQueryOutcome(val ok: Boolean, val output: String, val error: String)

private val kDocUsage = "usage: kit doc [--all] [--json] [--path PATH | -p PATH] [QUERY]"

// --- symbol selection ---------------------------------------------------------------

private fun docVisibility(index: AnalysisIndex, d: DefSite): String =
    if (d.nameSpan in index.privateNames) "private"
    else if (d.nameSpan in index.internalNames) "internal"
    else if (d.nameSpan in index.protectedNames) "protected"
    else "public"

// Members are looked up per file, so that equally named types (a user's `List` and
// std's) keep their own members.
private fun docOwnerKey(fileId: Int, owner: String): String = "$fileId:$owner"

private fun docIsMemberKind(k: AnalysisSymKind): Boolean =
    k == AnalysisSymKind.Method || k == AnalysisSymKind.ConstructorFun ||
        k == AnalysisSymKind.Property || k == AnalysisSymKind.EnumMember

// The visible symbols of an index, arranged for lookup.
private class DocDb(val index: AnalysisIndex, val showAll: Boolean) {
    val userTops = ArrayList<DefSite>()  // the loaded project's top-level symbols
    val libraryTops = ArrayList<DefSite>()  // std and std-test
    val stdTops = ArrayList<DefSite>()
    private val members = HashMap<String, ArrayList<DefSite>>()
    private val traits = HashMap<String, ArrayList<DefSite>>()
    private val traitList = ArrayList<DefSite>()

    init {
        for (d in index.defs) {
            if (d.kind == AnalysisSymKind.Trait) {
                traitList.add(d)
                var same = traits[d.qualifiedName]
                if (same == null) {
                    same = ArrayList<DefSite>()
                    traits[d.qualifiedName] = same
                }
                same.add(d)
            }
            if (!visible(d)) continue
            if (isAnalysisTop(d.kind)) {
                if (isLibrary(d)) libraryTops.add(d) else userTops.add(d)
                if (d.isStdlib) stdTops.add(d)
            } else if (docIsMemberKind(d.kind)) {
                val key = docOwnerKey(d.fileId, d.containerName)
                var list = members[key]
                if (list == null) {
                    list = ArrayList<DefSite>()
                    members[key] = list
                }
                list.add(d)
            }
        }
    }

    fun visible(d: DefSite): Boolean {
        if (showAll) return true
        val v = docVisibility(index, d)
        return v != "private" && v != "internal"
    }

    // std-test is bundled but, unlike std, is not numbered among the stdlib files.
    private fun isLibrary(d: DefSite): Boolean {
        if (d.isStdlib) return true
        val source = index.sources[d.fileId] ?: return false
        return source.path.startsWith("std-test/")
    }

    fun membersOf(type: DefSite): ArrayList<DefSite> =
        members[docOwnerKey(type.fileId, type.qualifiedName)] ?: ArrayList<DefSite>()

    // Every trait `type` implements, directly or not.
    fun ancestorsOf(type: DefSite): ArrayList<DefSite> {
        val out = ArrayList<DefSite>()
        for (t in traitList) {
            if (t.id == type.id || (type.qualifiedName, t.qualifiedName) !in index.ancestors)
                continue
            // With two traits of one name, a std type means std's and a user type means its own.
            val same = traits[t.qualifiedName]!!
            var hasPreferred = false
            for (other in same) if (other.isStdlib == type.isStdlib) hasPreferred = true
            if (!hasPreferred || t.isStdlib == type.isStdlib) out.add(t)
        }
        return out
    }

    // The properties and methods `type` gets from its traits and does not override.
    fun inheritedMembers(type: DefSite): ArrayList<DefSite> {
        val parents = ancestorsOf(type)
        // Declarations of the type and its traits, hidden ones included: any of them can
        // override a trait member.
        val own = HashSet<Span>()
        val owners = HashSet<String>()
        owners.add(docOwnerKey(type.fileId, type.qualifiedName))
        for (p in parents) owners.add(docOwnerKey(p.fileId, p.qualifiedName))
        for (d in index.defs) {
            if (docIsMemberKind(d.kind) && docOwnerKey(d.fileId, d.containerName) in owners)
                own.add(d.nameSpan)
        }
        val signatures = HashSet<String>()
        for (d in membersOf(type)) signatures.add(d.signature)
        val out = ArrayList<DefSite>()
        for (p in parents) {
            for (m in membersOf(p)) {
                if (m.kind != AnalysisSymKind.Method && m.kind != AnalysisSymKind.Property) continue
                if (docVisibility(index, m) == "private" || overridden(m, own)) continue
                if (signatures.add(m.signature)) out.add(m)
            }
        }
        return out
    }

    private fun overridden(base: DefSite, own: HashSet<Span>): Boolean {
        val sites = index.implementations[base.nameSpan] ?: return false
        for (s in sites) if (s in own) return true
        return false
    }
}

// --- queries ------------------------------------------------------------------------

private fun docLastDot(s: String): Int {
    var i = s.length - 1
    while (i >= 0 && s.byteAt(i).toInt() != '.'.code) i--
    return i
}

// The top-level symbols `name` refers to: the project's own before the library's,
// and a full qualified name before a simple one. `std.X` names std's X.
private fun docFindTops(db: DocDb, name: String): ArrayList<DefSite> {
    val exact = ArrayList<DefSite>()
    val simple = ArrayList<DefSite>()
    for (d in db.userTops) {
        if (d.qualifiedName == name) exact.add(d) else if (d.name == name) simple.add(d)
    }
    if (!exact.isEmpty()) return exact
    if (!simple.isEmpty()) return simple
    for (d in db.libraryTops) if (d.qualifiedName == name || d.name == name) exact.add(d)
    if (exact.isEmpty() && name.startsWith("std.")) {
        val rest = name.substring(4)
        for (d in db.stdTops) if (d.qualifiedName == rest || d.name == rest) exact.add(d)
    }
    return exact
}

// A member a query named, with the type it was looked up on.
private class DocMemberHit(val owner: DefSite, val member: DefSite)

// `Type.member`: the members declared by the type, or else those it inherits.
private fun docFindMembers(db: DocDb, query: String): ArrayList<DocMemberHit> {
    val hits = ArrayList<DocMemberHit>()
    val dot = docLastDot(query)
    if (dot <= 0 || dot + 1 >= query.length) return hits
    val name = query.substring(dot + 1)
    for (type in docFindTops(db, query.substring(0, dot))) {
        if (!isAnalysisType(type.kind)) continue
        var found = false
        for (m in db.membersOf(type)) {
            if (m.name != name) continue
            hits.add(DocMemberHit(type, m))
            found = true
        }
        if (found) continue
        for (m in db.inheritedMembers(type)) if (m.name == name) hits.add(DocMemberHit(type, m))
    }
    return hits
}

// Sorted by package then name; overloads keep their declaration order.
private fun docSorted(items: ArrayList<DefSite>): ArrayList<DefSite> {
    val out = ArrayList<DefSite>()
    for (d in items) {
        var lo = 0
        var hi = out.size()
        while (lo < hi) {
            val mid = (lo + hi) / 2
            var order = out[mid].containerName.compareTo(d.containerName)
            if (order == 0) order = out[mid].name.compareTo(d.name)
            if (order <= 0) lo = mid + 1 else hi = mid
        }
        out.addAt(lo, d)
    }
    return out
}

// --- rendering ----------------------------------------------------------------------

private fun docKindName(k: AnalysisSymKind): String = when (k) {
    AnalysisSymKind.Class -> "class"
    AnalysisSymKind.Trait -> "trait"
    AnalysisSymKind.Struct -> "struct"
    AnalysisSymKind.Enum -> "enum"
    AnalysisSymKind.EnumMember -> "enumMember"
    AnalysisSymKind.ErrorObject -> "errorObject"
    AnalysisSymKind.ErrorClass -> "errorClass"
    AnalysisSymKind.ErrorSet -> "errorSet"
    AnalysisSymKind.TypeAlias -> "typeAlias"
    AnalysisSymKind.Function -> "function"
    AnalysisSymKind.Method -> "method"
    AnalysisSymKind.ConstructorFun -> "constructor"
    AnalysisSymKind.Property -> "property"
    AnalysisSymKind.Global -> "global"
    AnalysisSymKind.Parameter -> "parameter"
    AnalysisSymKind.Local -> "local"
    AnalysisSymKind.TypeParam -> "typeParameter"
}

private fun docSignature(db: DocDb, d: DefSite): String {
    val v = docVisibility(db.index, d)
    return if (v == "public") d.signature else "$v ${d.signature}"
}

private fun docSummary(d: DefSite): String {
    val end = d.docComment.indexOf('\n')
    return if (end < 0) d.docComment else d.docComment.substring(0, end)
}

// The declaring file, relative to the working directory when it is inside it.
private fun docFile(db: DocDb, d: DefSite, cwd: String): String {
    val source = db.index.sources[d.fileId] ?: return ""
    var path = source.path
    // A project whose sources are "." lists them as `dir/./file.k`.
    var dot = path.indexOf("/./")
    while (dot >= 0) {
        path = path.substring(0, dot) + path.substring(dot + 2)
        dot = path.indexOf("/./")
    }
    if (!cwd.isEmpty() && path.startsWith("$cwd/")) path = path.substring(cwd.length + 1)
    while (path.startsWith("./")) path = path.substring(2)
    return path
}

private class DocReport(val db: DocDb, val query: String) {
    private val cwd: String = try? canonicalPath(".") ?: ""
    private val lines = ArrayList<String>()

    fun text(): String = joinToString(lines, "\n")

    private fun line(s: String) {
        lines.add(s)
    }

    private fun location(d: DefSite): String {
        val source = db.index.sources[d.fileId] ?: return ""
        return "${docFile(db, d, cwd)}:${source.lineCol(d.nameSpan.start).line}"
    }

    // Each line of `text`, indented; empty lines stay empty.
    private fun indented(text: String, indent: String) {
        if (text.isEmpty()) return
        var start = 0
        for (i in 0..text.length) {
            if (i < text.length && text.byteAt(i).toInt() != '\n'.code) continue
            line(if (i == start) "" else indent + text.substring(start, i))
            start = i + 1
        }
    }

    private fun summaryLine(d: DefSite, indent: String) {
        val summary = docSummary(d)
        val tail = if (summary.isEmpty()) "" else "  // $summary"
        line("$indent${docSignature(db, d)}$tail")
    }

    // One line per symbol under a header per package. `items` must be sorted.
    fun listing(items: ArrayList<DefSite>, rootName: String) {
        var pkg: String? = null
        for (d in items) {
            if (pkg == null || pkg != d.containerName) {
                if (pkg != null) line("")
                pkg = d.containerName
                line("package ${if (d.containerName.isEmpty()) rootName else d.containerName}")
            }
            summaryLine(d, "  ")
        }
    }

    private fun header(d: DefSite) {
        if (!lines.isEmpty()) line("")
        line("${d.qualifiedName} — ${location(d)}")
    }

    fun symbol(d: DefSite) {
        header(d)
        line(docSignature(db, d))
        indented(d.docComment, "    ")
        if (!isAnalysisType(d.kind)) return

        val names = ArrayList<String>()
        for (p in db.ancestorsOf(d)) if (db.showAll || !isUniversal(p)) names.add(p.qualifiedName)
        if (!names.isEmpty()) {
            line("")
            line("Implements: ${joinToString(names, ", ")}")
        }
        val declared = db.membersOf(d)
        section("Constructors", declared, AnalysisSymKind.ConstructorFun)
        section("Enum entries", declared, AnalysisSymKind.EnumMember)
        section("Properties", declared, AnalysisSymKind.Property)
        section("Methods", declared, AnalysisSymKind.Method)
        val inherited = inheritedShown(d)
        if (inherited.isEmpty()) return
        line("")
        line("Inherited:")
        for (m in inherited) line("  ${docSignature(db, m)}  // from ${m.containerName}")
    }

    // Every class gets `Any`'s methods, so a type's overview lists them only with --all.
    private fun isUniversal(d: DefSite): Boolean =
        d.isStdlib && (d.qualifiedName == "Any" || d.containerName == "Any")

    private fun inheritedShown(type: DefSite): ArrayList<DefSite> {
        val out = ArrayList<DefSite>()
        for (m in db.inheritedMembers(type)) if (db.showAll || !isUniversal(m)) out.add(m)
        return out
    }

    private fun section(title: String, members: ArrayList<DefSite>, kind: AnalysisSymKind) {
        var started = false
        for (m in members) {
            if (m.kind != kind) continue
            if (!started) {
                line("")
                line("$title:")
                started = true
            }
            summaryLine(m, "  ")
        }
    }

    fun member(hit: DocMemberHit) {
        header(hit.member)
        line("in ${docSignature(db, hit.owner)}")
        line(docSignature(db, hit.member))
        indented(hit.member.docComment, "    ")
    }

    // The JSON of `d`; `withMembers` also lists a type's declared and inherited members.
    fun json(d: DefSite, withMembers: Boolean): JsonObject {
        val source = db.index.sources[d.fileId]
        val at = if (source == null) LineCol(0, 0) else source.lineCol(d.nameSpan.start)
        val members = jsonArray()
        if (withMembers && isAnalysisType(d.kind)) {
            for (m in db.membersOf(d)) members.add(json(m, false))
            for (m in inheritedShown(d)) members.add(json(m, false))
        }
        return jsonObject()
            .put("name", d.name)
            .put("qualifiedName", d.qualifiedName)
            .put("kind", docKindName(d.kind))
            .put("signature", d.signature)
            .put("doc", d.docComment)
            .put("type", d.typeText)
            .put("errors", d.errorSetText)
            .put("container", d.containerName)
            .put("file", docFile(db, d, cwd))
            .put("line", at.line)
            .put("col", at.col)
            .put("visibility", docVisibility(db.index, d))
            .put("isStdlib", d.isStdlib)
            .put("members", members)
    }
}

private fun docSuccess(query: String, kind: String, items: JsonArray): DocQueryOutcome {
    val out = jsonObject().put("ok", true).put("query", query).put("kind", kind).put("items", items)
    return DocQueryOutcome(true, out.toJson(), "")
}

private fun docFailure(message: String, asJson: Boolean): DocQueryOutcome {
    val output = if (asJson) jsonObject().put("ok", false).put("error", message).toJson() else ""
    return DocQueryOutcome(false, output, message)
}

// An overview or package listing of `items`.
private fun docList(
    printer: DocReport, kind: String, items: ArrayList<DefSite>, rootName: String, asJson: Boolean
): DocQueryOutcome {
    val sorted = docSorted(items)
    if (asJson) {
        val arr = jsonArray()
        for (d in sorted) arr.add(printer.json(d, false))
        return docSuccess(printer.query, kind, arr)
    }
    printer.listing(sorted, rootName)
    return DocQueryOutcome(true, printer.text(), "")
}

// Answers `query` ("" for the overview) from `index`. `showAll` includes private and
// internal declarations.
fun docRenderIndex(
    index: AnalysisIndex, query: String, showAll: Boolean, asJson: Boolean
): DocQueryOutcome {
    val db = DocDb(index, showAll)
    val printer = DocReport(db, query)
    if (query.isEmpty()) {
        return if (db.userTops.isEmpty()) docList(printer, "overview", db.stdTops, "std", asJson)
        else docList(printer, "overview", db.userTops, "<default>", asJson)
    }
    if (query == "std") return docList(printer, "package", db.stdTops, "std", asJson)

    val inPackage = ArrayList<DefSite>()
    for (d in db.userTops) if (d.containerName == query) inPackage.add(d)
    if (!inPackage.isEmpty()) return docList(printer, "package", inPackage, "<default>", asJson)

    val items = jsonArray()
    val tops = docFindTops(db, query)
    for (d in tops) {
        if (asJson) items.add(printer.json(d, true)) else printer.symbol(d)
    }
    if (tops.isEmpty()) {
        val hits = docFindMembers(db, query)
        if (hits.isEmpty()) return docFailure("no documentation found for '$query'", asJson)
        for (hit in hits) {
            if (asJson) {
                items.add(
                    printer.json(hit.member, false).put("containerSignature", hit.owner.signature)
                )
            } else printer.member(hit)
        }
    }
    return if (asJson) docSuccess(query, "symbol", items)
    else DocQueryOutcome(true, printer.text(), "")
}

// --- loading ------------------------------------------------------------------------

// The program being documented: std and std-test, then whatever is added. Sources are
// parsed with their trivia, which holds the doc comments.
private class DocProgram {
    val program = Program()
    val diags = Diagnostics()  // documentation is best-effort: never reported

    init {
        program.externalModule = program.addModule("std", false)
        val std = bundledStdFiles()
        for (f in std) add(f.filename, f.source, 0)
        program.numStdlibFiles = std.size()
        val tests = program.addModule(testModule, true)
        for (f in bundledStdTestFiles()) add(f.filename, f.source, tests)
    }

    fun add(path: String, bytes: ReadOnlyArray<UByte>, module: Int) {
        val source = diags.addSource(path, bytes)
        val parsed = parseSourceWithTrivia(source, diags)
        program.files.add(parsed)
        program.fileModule.add(module)
        program.fileNames.add(fileName(path))
        program.file.globals.addAll(parsed.globals)
        program.file.classes.addAll(parsed.classes)
        program.file.funs.addAll(parsed.funs)
        program.file.aliases.addAll(parsed.aliases)
        program.file.tuples.addAll(parsed.tuples)
    }

    fun addFromDisk(path: String, module: Int): DriverError!Unit {
        val bytes = try readFileBytes(path) catch {
            else -> return DriverError("cannot read '$path'")
        }
        add(path, bytes, module)
    }
}

private fun docSkipsDirectory(name: String): Boolean =
    name == "stage" || name == "target" || name == "node_modules" || name.startsWith(".") ||
        name.startsWith("build")

// Adds the .k files in `dir` to `out`, descending into subdirectories when `recurse`.
private fun docCollectFiles(
    dir: String, recurse: Boolean, out: ArrayList<String>
): DriverError!Unit {
    val entries = try listDirectory(dir) catch {
        else -> return DriverError("cannot list '$dir'")
    }
    for (i in 0 until entries.size()) {
        val e = entries[i]
        val path = joinPath(dir, e.name)
        if (e.isDirectory) {
            if (recurse && !docSkipsDirectory(e.name)) try docCollectFiles(path, recurse, out)
        } else if (e.isFile && hasExtension(e.name, ".k")) {
            out.add(path)
        }
    }
}

// Analyzes what `--path` names, or the working directory without it.
private fun docLoadIndex(path: String?): DriverError!AnalysisIndex {
    val files = ArrayList<String>()  // sources to add beside those of a project
    var root: String? = null
    if (path == null) {
        if (isProjectPath(".")) root = "." else try docCollectFiles(".", false, files)
    } else if (isProjectPath(path)) {
        root = path
    } else {
        root = findProjectRoot(path)
        if (isFile(path)) files.add(path) else try docCollectFiles(path, true, files)
        if (root == null && files.isEmpty()) return DriverError("no .k files in '$path'")
    }

    val loaded = DocProgram()
    val program = loaded.program
    var mainModule = -1
    val projectFiles = HashSet<String>()
    if (root != null) {
        // Tests are not part of a project's documentation, so no test library here.
        val project = try loadProject(root, null)
        for (spec in project.specs) {
            if (spec.name == testModule) continue
            val id = program.addModule(spec.name, true)
            program.moduleDeps[id].addAll(spec.deps)
        }
        mainModule = program.moduleIndex(project.root.name)!!
        for (f in project.files) {
            if (f.module == testModule) continue
            loaded.add(f.filename, f.source, program.moduleIndex(f.module)!!)
            projectFiles.add(try? canonicalPath(f.filename) ?: f.filename)
        }
    } else {
        mainModule = program.addModule("app", false)
    }
    // A named file may lie outside the project's source directories (a test, say).
    for (file in files) {
        if (try? canonicalPath(file) ?: file !in projectFiles)
            try loaded.addFromDisk(file, mainModule)
    }
    return analyzeProgram(program, loaded.diags)
}

// --- command ------------------------------------------------------------------------

private fun docUsageError(message: String): Nothing {
    eprintln("kit doc: $message")
    eprintln(kDocUsage)
    flushStdout()
    exitProcess(2)
}

private fun docFinish(outcome: DocQueryOutcome) {
    if (!outcome.output.isEmpty()) println(outcome.output)
    else if (!outcome.ok) eprintln("kit doc: ${outcome.error}")
    flushStdout()
    if (!outcome.ok) exitProcess(1)
}

// `kit doc [--all] [--json] [--path PATH | -p PATH] [QUERY]`.
fun cmdDoc(args: Array<String>) {
    var showAll = false
    var asJson = false
    var path: String? = null
    var query: String? = null
    var i = 1
    while (i < args.size) {
        val a = args[i]
        if (a == "--all" || a == "-a") {
            showAll = true
        } else if (a == "--json") {
            asJson = true
        } else if (a == "--path" || a == "-p") {
            if (i + 1 >= args.size) docUsageError("$a needs a path")
            if (path != null) docUsageError("only one --path is allowed")
            i++
            path = args[i]
        } else if (a.startsWith("-")) {
            docUsageError("unknown flag '$a'")
        } else {
            if (query != null) docUsageError("only one query is allowed")
            query = a
        }
        i++
    }

    if (path != null) {
        if (!isFile(path) && !isDirectory(path)) {
            docFinish(docFailure("'$path': no such file or directory", asJson))
        } else if (isFile(path) && !isProjectPath(path) && !hasExtension(path, ".k")) {
            docUsageError("'$path' is not a .k file")
        }
    }

    val index = try docLoadIndex(path) catch {
        else -> {
            docFinish(docFailure(ex.message, asJson))
            return
        }
    }
    docFinish(docRenderIndex(index, query ?: "", showAll, asJson))
}
