import kit.collection.*
import kit.text.*

import kit.core.*

class CompletionCandidate(
    val label: String, val kind: Int, val detail: String, val docComment: String,
    val insertText: String, val sortKey: String
) {
    // The parameter names when accepting the item should also insert the call's parentheses.
    var callParams: ArrayList<String>? = null
    // For a top-level symbol that is not imported yet: the edit that imports it.
    var importEdit: SpanEdit? = null
}

class SigParamInfo(val label: String, val typeText: String)
class SigInfo(val label: String, val docComment: String, val params: ArrayList<SigParamInfo>)
class SignatureHelpResult(
    val signatures: ArrayList<SigInfo>, val activeSignature: Int, val activeParameter: Int
)

private fun completionKind(k: AnalysisSymKind): Int = when (k) {
    AnalysisSymKind.Method -> 2
    AnalysisSymKind.Function -> 3
    AnalysisSymKind.ConstructorFun -> 4
    AnalysisSymKind.Property -> 5
    AnalysisSymKind.Local, AnalysisSymKind.Parameter, AnalysisSymKind.Global -> 6
    AnalysisSymKind.Trait -> 8
    AnalysisSymKind.Enum -> 13
    AnalysisSymKind.EnumMember -> 20
    AnalysisSymKind.Struct -> 22
    AnalysisSymKind.Object -> 9
    AnalysisSymKind.TypeParam -> 25
    else -> 7
}

private val completionWords = arrayOf("fun", "val", "var", "if", "else", "when", "while", "do", "for", "in",
    "return", "break", "continue", "try", "try?", "try!", "catch", "throw", "class", "object", "struct", "trait",
    "sealed", "enum", "error", "type", "import", "package", "true", "false", "null", "this")

internal fun analysisOwner(index: AnalysisIndex, fileId: Int, offset: Int): String {
    for (d in index.defs) if (d.fileId == fileId && isAnalysisType(d.kind) &&
        offset in d.fullSpan.start..d.fullSpan.end()) return d.qualifiedName
    return ""
}

internal fun analysisVisibleName(file: AnalysisFile, d: DefSite): String {
    var visible = d.containerName == file.pkg || d.containerName.isEmpty()
    for (imp in file.imports) {
        if (imp.star && imp.path == d.containerName) visible = true
        if (!imp.star && imp.path == d.qualifiedName) return if (imp.alias.isEmpty()) d.name else imp.alias
    }
    return if (visible) d.name else ""
}

internal fun analysisLocalVisible(index: AnalysisIndex, d: DefSite, fileId: Int, offset: Int): Boolean {
    if (d.fileId != fileId) return false
    val scope = index.scopes[d.nameSpan] ?: return false
    return offset in scope.start..scope.end() && (d.kind != AnalysisSymKind.Local || d.fullSpan.end() <= offset)
}

private fun beforeTypeArgs(tokens: ArrayList<Token>, before: Int): Int {
    var end = before - 1
    if (end >= 0 && tokens[end].kind == Tk.Gt) {
        var depth = 1
        end--
        while (end >= 0 && depth > 0) {
            if (tokens[end].kind == Tk.Gt) depth++
            if (tokens[end].kind == Tk.Lt) depth--
            end--
        }
    }
    return end
}

// Re-lex only the requested file. The index need not keep tokens or trivia for the entire workspace.
private class CompletionQuery(
    val index: AnalysisIndex, val file: AnalysisFile, val source: SourceText, val offset: Int
) {
    val tokens = lexSource(source, Diagnostics())
    val id = source.fileId
    val owner = analysisOwner(index, id, offset)
    val result = ArrayList<CompletionCandidate>()
    private val seen = HashSet<String>()
    private var prefix = ""
    // Calls get no parentheses in an import, or when the name is already followed by `(`.
    private var inImport = false
    private val parenFollows = parenAfterWord(source, offset)

    private fun offer(
        label: String, kind: Int, detail: String, doc: String, rank: Int
    ): CompletionCandidate? {
        if (label.isEmpty() || !prefix.isEmpty() && !analysisLower(label).contains(prefix))
            return null
        if (!seen.add(label)) return null
        val c = CompletionCandidate(label, kind, detail, doc, label, "${rank}_$label")
        result.add(c)
        return c
    }

    private fun callParams(c: CompletionCandidate, d: DefSite) {
        if (inImport || parenFollows) return
        if (d.kind != AnalysisSymKind.Function && d.kind != AnalysisSymKind.Method &&
            d.kind != AnalysisSymKind.ConstructorFun) return
        val sig = index.signatures[d.nameSpan] ?: return
        val names = ArrayList<String>()
        for (p in sig.params) names.add(p.label)
        c.callParams = names
    }

    private fun symbol(d: DefSite, name: String, rank: Int) {
        if (!analysisAccessible(index, d, id, owner)) return
        val c = offer(name, completionKind(d.kind), d.signature, d.docComment, rank) ?: return
        callParams(c, d)
    }

    // Top-level symbols of packages the file does not import yet, with the edit that imports them.
    // Only offered for a typed prefix, and only for names that start with it.
    private fun importable() {
        if (prefix.isEmpty()) return
        val offered = HashSet<String>()
        for (d in index.defs) {
            if (!isAnalysisTop(d.kind) || d.containerName.isEmpty() || d.containerName == file.pkg)
                continue
            if (!analysisLower(d.name).startsWith(prefix) || d.name in seen ||
                d.nameSpan in index.internalNames) continue
            if (!analysisAccessible(index, d, id, owner) || !analysisVisibleName(file, d).isEmpty())
                continue
            if (!offered.add(d.qualifiedName)) continue
            val c = CompletionCandidate(
                d.name, completionKind(d.kind), d.signature, d.docComment, d.name, "5_${d.name}"
            )
            c.importEdit = analysisImportEdit(source, file, d.qualifiedName)
            callParams(c, d)
            result.add(c)
        }
    }

    private fun packages(path: String) {
        val base = if (path.isEmpty()) "" else "$path."
        for (d in index.defs) {
            if (!isAnalysisTop(d.kind) || !analysisAccessible(index, d, id, owner)) continue
            if (d.containerName == path) {
                if (!path.isEmpty()) symbol(d, d.name, 1)
            } else if (d.containerName.startsWith(base)) {
                val rest = d.containerName.substring(base.length)
                val dot = rest.indexOf('.')
                val name = if (dot < 0) rest else rest.substring(0, dot)
                offer(name, 9, "package $base$name", "", 1)
            }
        }
    }

    private fun members(type: String, staticOnly: Boolean) {
        if (type.isEmpty()) return
        for (direct in arrayOf(true, false)) for (d in index.defs) {
            if ((d.containerName == type) != direct) continue
            if (!direct && (staticOnly || !analysisInherits(index, type, d.containerName))) continue
            val appropriate = if (staticOnly) d.kind == AnalysisSymKind.EnumMember || d.kind == AnalysisSymKind.ConstructorFun
                              else d.kind == AnalysisSymKind.Method || d.kind == AnalysisSymKind.Property
            if (appropriate) symbol(d, d.name, 0)
        }
    }

    private fun scope() {
        var i = index.defs.size()
        while (i > 0) {
            i--
            val d = index.defs[i]
            if (isAnalysisLocal(d.kind) && analysisLocalVisible(index, d, id, offset)) symbol(d, d.name, 0)
        }
        var hasThis = !owner.isEmpty()
        for (d in index.defs) if (d.kind == AnalysisSymKind.ConstructorFun && d.fileId == id &&
            offset in d.fullSpan.start..d.fullSpan.end()) hasThis = false
        if (hasThis) members(owner, false)
        for (std in arrayOf(false, true)) for (d in index.defs) {
            if (std != d.isStdlib || !isAnalysisTop(d.kind)) continue
            val name = analysisVisibleName(file, d)
            if (!name.isEmpty()) symbol(d, name, if (std) 3 else if (id == d.fileId ||
                d.containerName != file.pkg) 1 else 2)
        }
        for (word in completionWords) offer(word, 14, "keyword", "", 4)
        importable()
    }

    fun run() {
        var i = 0
        while (i < tokens.size() && tokens[i].loc.start < offset) i++
        i--
        if (i >= 0 && tokens[i].loc.end() >= offset) {
            val t = tokens[i]
            if (!t.text.isEmpty() && (isAsciiLetter(t.text.byteAt(0).toInt()) || t.text.startsWith("_"))) {
                prefix = analysisLower(source.textOf(t.loc.start, offset))
                i--
            }
        }
        if (i >= 0 && tokens[i].kind == Tk.KwIs) {
            var inner: HandlerSite? = null
            for (h in file.handlers) if (offset in h.span.start..h.span.end() &&
                (inner == null || h.span.len < inner.span.len)) inner = h
            if (inner != null && !inner.errors.isEmpty()) {
                for (loc in inner.errors) {
                    val d = index.atLocation(loc) ?: continue
                    val name = analysisVisibleName(file, d)
                    symbol(d, if (name.isEmpty()) d.name else name, 0)
                }
                return
            }
        }
        if (i >= 0 && tokens[i].text == "import") {
            inImport = true
            packages("")
            return
        }
        if (i < 0 || (tokens[i].kind != Tk.Dot && tokens[i].kind != Tk.QuestionDot)) {
            scope()
            return
        }
        val receiver = file.receivers[tokens[i].loc.start]
        if (receiver != null) {
            when (receiver.builtin) {
                SemTypeKind.String -> offer("length", 5, "val length: Int", "", 0)
                SemTypeKind.Char -> offer("code", 5, "val code: Int", "", 0)
                SemTypeKind.Array -> {
                    offer("size", 5, "val size: Int", "", 0)
                    offer("lastIndex", 5, "val lastIndex: Int", "", 0)
                }
                else -> {}
            }
            members(index.atLocation(receiver.target)?.qualifiedName ?: "", false)
            return
        }
        val end = beforeTypeArgs(tokens, i)
        if (end < 0 || tokens[end].kind != Tk.Ident) return
        var path = tokens[end].text
        var j = end
        while (j >= 2 && tokens[j - 1].kind == Tk.Dot && tokens[j - 2].kind == Tk.Ident) {
            j -= 2
            path = tokens[j].text + "." + path
        }
        if (j == 0 || tokens[j - 1].text != "import") {
            for (d in index.defs) if (isAnalysisType(d.kind) && analysisAccessible(index, d, id, owner) &&
                (d.qualifiedName == path || analysisVisibleName(file, d) == path)) {
                // An object's name is a value: its own members.
                members(d.qualifiedName, d.kind != AnalysisSymKind.Object && d.kind != AnalysisSymKind.ErrorObject)
                return
            }
        }
        inImport = j > 0 && tokens[j - 1].text == "import"
        packages(path)
    }
}

// Whether the identifier under the cursor is already followed by an opening parenthesis.
private fun parenAfterWord(source: SourceText, offset: Int): Boolean {
    var at = offset
    while (at < source.bytes.size) {
        val b = source.bytes[at].toInt()
        if (!(isAsciiLetter(b) || b >= 48 && b <= 57 || b == 95)) break
        at++
    }
    return at < source.bytes.size && source.bytes[at].toInt() == 40
}

internal fun analysisCompletions(index: AnalysisIndex, fileId: Int, offset: Int): ArrayList<CompletionCandidate> {
    val file = index.files[fileId] ?: return ArrayList<CompletionCandidate>()
    val src = index.sources[fileId] ?: return ArrayList<CompletionCandidate>()
    if (offset !in 0..src.bytes.size) return ArrayList<CompletionCandidate>()
    val query = CompletionQuery(index, file, src, offset)
    query.run()
    return query.result
}

private class ArgumentList(val token: Int, val kind: Tk) {
    var commas = 0
}

internal fun analysisSignatures(index: AnalysisIndex, fileId: Int, offset: Int): SignatureHelpResult? {
    val file = index.files[fileId] ?: return null
    val src = index.sources[fileId] ?: return null
    if (offset !in 0..src.bytes.size) return null
    val tokens = lexSource(src, Diagnostics())
    val stack = ArrayList<ArgumentList>()
    for (i in 0 until tokens.size()) {
        val t = tokens[i]
        if (t.loc.start >= offset) break
        when (t.kind) {
            Tk.LParen, Tk.LBrace, Tk.LBracket, Tk.TemplateExprStart -> stack.add(ArgumentList(i, t.kind))
            Tk.Lt -> if (typeArgsThenCallAt(tokens, i) || (!stack.isEmpty() && stack.last().kind == Tk.Lt))
                stack.add(ArgumentList(i, t.kind))
            Tk.Gt -> if (!stack.isEmpty() && stack.last().kind == Tk.Lt) stack.pop()
            Tk.RParen, Tk.RBrace, Tk.RBracket, Tk.TemplateExprEnd -> if (!stack.isEmpty()) stack.pop()
            Tk.Comma -> { if (!stack.isEmpty()) stack.last().commas++ }
            else -> {}
        }
    }
    while (!stack.isEmpty()) {
        val args = stack.pop()
        if (args.kind != Tk.LParen || args.token == 0) continue
        val site = file.calls[tokens[args.token].loc.start]
        val infos = ArrayList<SigInfo>()
        val closure = site?.closure
        if (closure != null) {
            infos.add(closure)
            return SignatureHelpResult(infos, 0, args.commas)
        }
        val target = if (site == null) null else index.atLocation(site.target)
        val callee = beforeTypeArgs(tokens, args.token)
        if (callee < 0) continue
        val prev = tokens[callee]
        if (target == null && prev.kind != Tk.Ident) continue
        if (site == null && callee >= 1 && (tokens[callee - 1].kind == Tk.KwFun ||
            tokens[callee - 1].kind == Tk.KwClass)) continue
        val owner = analysisOwner(index, fileId, offset)
        val receiver = if (callee >= 1) file.receivers[tokens[callee - 1].loc.start] else null
        val type = if (receiver == null) owner else index.atLocation(receiver.target)?.qualifiedName ?: ""
        var active = 0
        for (d in index.defs) {
            val info = index.signatures[d.nameSpan] ?: continue
            if (target != null) {
                if (target.qualifiedName != d.qualifiedName || target.kind != d.kind) continue
            } else if (isAnalysisTop(d.kind)) {
                if (receiver != null || analysisVisibleName(file, d) != prev.text) continue
            } else if (d.name != prev.text || !analysisInherits(index, type, d.containerName)) continue
            if (!analysisAccessible(index, d, fileId, owner)) continue
            if (target != null && target.id == d.id) active = infos.size()
            infos.add(info)
        }
        if (!infos.isEmpty()) return SignatureHelpResult(infos, active, args.commas)
    }
    return null
}
