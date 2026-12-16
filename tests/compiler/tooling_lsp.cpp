#include <initializer_list>

#include "compiler/image_support.h"
#include "compiler/support.h"

namespace {

constexpr std::string_view kLibrary = R"KIT(package library

/// A value source.
/// Implementations provide a number.
trait Source {
    fun read(): Int
}

/**
 * A generic box.
 * Holds one value.
 */
class Box<T>(val value: T) {
    fun get(): T = value
}

class Fixed(val number: Int) : Source {
    override fun read(): Int = number
}

class Forward(val field: Source) : Source by field

struct Point(val x: Int) {
    fun doubled(): Int = x + x
}

enum class Color(val code: Int) {
    Red(1), Blue(2)
}

class Factory {
    val number: Int
    var extra = 1
    constructor fun of(number: Int): Factory = Factory { number, extra = 2 }
}

/// Detached documentation.

fun choice(n: Int) = n + 1
fun choice(s: String): String = s
fun wrapped(box: Box<Int>): Int = box.get()
)KIT";

constexpr std::string_view kClient = R"KIT(import kit.collection.*; import kit.core.*; import kit.io.*; import library.Box
import library.Fixed
import library.Forward
import library.Color
import library.Factory
import library.choice

error object Boom
error class Fault(val reason: Int)
error set Failure = { Boom, Fault }
type Count = Int
val limit = 3
var total = 0

/// Can fail.
fun infer(fail: Boolean): !Int {
    if (fail) return Boom
    return 17
}

fun exercise(label: String) {
    val box: Box<Int> = Box<Int>(limit)
    val forwarded = Forward(Fixed(2))
    val factory = Factory.of(box.get())
    var count = factory.number
    count = choice(count)
    ++count
    total = count
    val name = choice(label)
    val color = Color.Red
    val (left, right) = (1, 2)
    for (step in 0..left) total = total + step
    val transform: (Int) -> Int = { item -> item + right }
    val recovered = try infer(false) catch { is Boom -> 0 }
    val caught = try { 2 } catch (problem: IllegalArgumentException) { 0 }
    val list = ArrayList<Int>()
    list.add(transform(recovered))
    eprintln(name)
}
)KIT";

const char* kDriver = R"KIT(import kit.collection.*; import kit.core.*; import kit.io.*; import kit.json.*;
private fun verify(label: String, ok: Boolean) {
    if (!ok) println(label)
}

private fun same(label: String, actual: String, expected: String) {
    if (actual != expected) println("$label: expected [$expected], got [$actual]")
}

private fun offset(src: SourceText, context: String, name: String): Int {
    val start = src.textOf(0, src.bytes.size).indexOf(context)
    if (start < 0 || !context.endsWith(name)) {
        println("invalid query marker: [$context] for [$name]")
        return -1
    }
    return start + context.length - name.length
}

private fun definition(index: AnalysisIndex, src: SourceText, marker: String, name: String,
                       dest: SourceText, decl: String, kind: AnalysisSymKind) {
    val at = offset(src, marker, name)
    val to = offset(dest, decl, name)
    val found = index.definitionAt(src.fileId, at)
    verify("definition of $marker: ${found?.qualifiedName} ${found?.nameSpan?.start}",
        found?.nameSpan == Span(dest.fileId, to, name.length) && found?.kind == kind)
}

private fun def(index: AnalysisIndex, src: SourceText, marker: String, name: String,
                kind: AnalysisSymKind, signature: String, docs: String) {
    definition(index, src, marker, name, src, marker, kind)
    val at = offset(src, marker, name)
    val d = index.definitionAt(src.fileId, at) ?: return
    same("source spelling of $marker", src.textOf(d.nameSpan), name)
    same("signature of $marker", d.signature, signature)
    same("docs of $marker", d.docComment, docs)
    val hover = index.hoverAt(src.fileId, at)
    verify("hover range of $marker", hover?.span == d.nameSpan)
    same("hover signature of $marker", hover?.signature ?: "<missing>", signature)
    same("hover docs of $marker", hover?.docComment ?: "<missing>", docs)
}

private fun hover(index: AnalysisIndex, src: SourceText, marker: String, name: String,
                  signature: String, errors: String) {
    val at = offset(src, marker, name)
    val value = index.hoverAt(src.fileId, at)
    verify("hover range of $marker", value?.span == Span(src.fileId, at, name.length))
    same("hover signature of $marker", value?.signature ?: "<missing>", signature)
    same("hover errors of $marker", value?.errorSetText ?: "<missing>", errors)
}

private fun outline(src: SourceText, symbols: ArrayList<DocSymbol>): String {
    val sb = StringBuilder()
    var previous = -1
    for (s in symbols) {
        val name = s.selectionRange
        val range = s.range
        verify("outline range for ${s.name}", range.fileId == src.fileId && name.fileId == src.fileId &&
            name.len > 0 && range.start >= 0 && range.end() <= src.bytes.size &&
            range.start <= name.start && name.end() <= range.end() && range.len > name.len)
        verify("outline order at ${s.name}", name.start > previous)
        previous = name.start
        same("outline spelling", src.textOf(name), s.name)
        for (c in s.children) {
            verify("child ${c.name} lies within ${s.name}", range.start <= c.range.start &&
                c.range.end() <= range.end())
        }
        sb.append(s.kind.name).append(" ").append(s.name)
        if (!s.children.isEmpty()) sb.append(" [").append(outline(src, s.children)).append("]")
        sb.append(";")
    }
    return sb.toString()
}

private fun tokenOrder(src: SourceText, tokens: ArrayList<SemToken>) {
    verify("nonempty token list for ${src.path}", !tokens.isEmpty())
    var end = 0
    for (t in tokens) {
        val s = t.span
        verify("token bounds/order in ${src.path} at ${s.start}", s.fileId == src.fileId &&
            s.start >= end && s.len > 0 && s.end() <= src.bytes.size &&
            src.toLspPos(s.start).line == src.toLspPos(s.end()).line)
        end = s.end()
    }
}

private fun token(src: SourceText, tokens: ArrayList<SemToken>, marker: String, name: String,
                  kind: Int, modifiers: Int) {
    val span = Span(src.fileId, offset(src, marker, name), name.length)
    for (t in tokens) {
        if (t.span == span) {
            verify("token $marker: got type ${t.tokenType}, flags ${t.modifiers}; expected $kind, $modifiers",
                t.tokenType == kind && t.modifiers == modifiers)
            return
        }
    }
    println("missing token $marker")
}

fun toolingCheckAnalysis(stdDir: String, library: String, client: String) {
    val diags = Diagnostics()
    val program = Program()
    program.externalModule = program.addModule("std", false)
    // DriverVm has no executable Resources section. Load the same std sources from disk.
    val files = try listDirectory(stdDir) catch { else -> { println("cannot list std"); return } }
    for (file in files) {
        if (!file.isFile || !file.name.endsWith(".k")) continue
        val path = "$stdDir/${file.name}"
        val bytes = try readFileBytes(path) catch { else -> { println("cannot read $path"); return } }
        addSource(bytes, path, 0, diags, program)
        program.numStdlibFiles++
    }
    val module = program.addModule("app", false)
    val aId = program.files.size()
    addSource(library.toByteArray(), "library.k", module, diags, program)
    addSource(client.toByteArray(), "client.k", module, diags, program)
    val index = analyzeProgram(program, diags)
    if (diags.hasErrors()) {
        print(diags.formatAll())
        return
    }
    val a = diags.sourceOf(aId)!!
    val b = diags.sourceOf(aId + 1)!!

    def(index, a, "trait Source", "Source", AnalysisSymKind.Trait,
        "trait Source", "A value source.\nImplementations provide a number.")
    def(index, a, "class Box", "Box", AnalysisSymKind.Class,
        "class Box<T>(val value: T)", "A generic box.\nHolds one value.")
    def(index, a, "Box<T", "T", AnalysisSymKind.TypeParam, "T", "")
    def(index, a, "struct Point", "Point", AnalysisSymKind.Struct, "struct Point(val x: Int)", "")
    def(index, a, "enum class Color", "Color", AnalysisSymKind.Enum, "enum class Color(val code: Int)", "")
    def(index, a, "    Red", "Red", AnalysisSymKind.EnumMember, "Color.Red", "")
    def(index, a, "fun get", "get", AnalysisSymKind.Method, "fun get(): T", "")
    def(index, a, "constructor fun of", "of", AnalysisSymKind.ConstructorFun,
        "constructor fun of(number: Int): Factory", "")
    def(index, a, "fun of(number", "number", AnalysisSymKind.Parameter, "number: Int", "")
    def(index, a, "Box<T>(val value", "value", AnalysisSymKind.Property, "val value: T", "")
    def(index, a, "var extra", "extra", AnalysisSymKind.Property, "var extra: Int", "")
    def(index, a, "fun choice", "choice", AnalysisSymKind.Function, "fun choice(n: Int): Int", "")

    def(index, b, "error object Boom", "Boom", AnalysisSymKind.ErrorObject, "error object Boom", "")
    def(index, b, "error class Fault", "Fault", AnalysisSymKind.ErrorClass, "error class Fault(val reason: Int)", "")
    def(index, b, "error set Failure", "Failure", AnalysisSymKind.ErrorSet, "error set Failure = { Boom, Fault }", "")
    def(index, b, "type Count", "Count", AnalysisSymKind.TypeAlias, "type Count = Int", "")
    def(index, b, "val limit", "limit", AnalysisSymKind.Global, "val limit: Int", "")
    def(index, b, "var total", "total", AnalysisSymKind.Global, "var total: Int", "")
    def(index, b, "val box", "box", AnalysisSymKind.Local, "val box: Box<Int>", "")
    def(index, b, "var count", "count", AnalysisSymKind.Local, "var count: Int", "")
    def(index, b, "for (step", "step", AnalysisSymKind.Local, "val step: Int", "")
    def(index, b, "val (left", "left", AnalysisSymKind.Local, "val left: Int", "")
    def(index, b, "left, right", "right", AnalysisSymKind.Local, "val right: Int", "")
    def(index, b, "catch (problem", "problem", AnalysisSymKind.Local, "val problem: IllegalArgumentException", "")
    def(index, b, "{ item", "item", AnalysisSymKind.Parameter, "item: Int", "")

    definition(index, a, ": Source by field", "field", a, "Forward(val field", AnalysisSymKind.Property)
    definition(index, a, ") : Source", "Source", a, "trait Source", AnalysisSymKind.Trait)
    definition(index, b, "import library.Box", "Box", a, "class Box", AnalysisSymKind.Class)
    definition(index, a, "fun wrapped(box: Box", "Box", a, "class Box", AnalysisSymKind.Class)
    definition(index, b, "val box: Box", "Box", a, "class Box", AnalysisSymKind.Class)
    definition(index, b, "= Box", "Box", a, "class Box", AnalysisSymKind.Class)
    definition(index, b, "Factory.of", "of", a, "constructor fun of", AnalysisSymKind.ConstructorFun)
    definition(index, b, "box.get", "get", a, "fun get", AnalysisSymKind.Method)
    definition(index, b, "factory.number", "number", a, "    val number", AnalysisSymKind.Property)
    definition(index, b, "Color.Red", "Red", a, "    Red", AnalysisSymKind.EnumMember)
    definition(index, b, "Box<Int>(limit", "limit", b, "val limit", AnalysisSymKind.Global)
    definition(index, a, "get(): T = value", "value", a, "Box<T>(val value", AnalysisSymKind.Property)

    hover(index, b, "fun infer", "infer", "fun infer(fail: Boolean): Boom!Int", "Boom")
    hover(index, b, "try infer", "infer", "fun infer(fail: Boolean): Boom!Int", "Boom")
    hover(index, b, "count = choice", "choice", "fun choice(n: Int): Int", "")
    hover(index, b, "val name = choice", "choice", "fun choice(s: String): String", "")
    hover(index, b, "return 17", "17", "Int", "")
    val literal = offset(b, "return 17", "17")
    var typed = false
    for (e in index.exprTypes) if (e.span == Span(b.fileId, literal, 2) && e.typeText == "Int") typed = true
    verify("literal ExprTypeSite", typed)

    same("library outline", outline(a, index.documentSymbols(a.fileId)),
        "Trait Source [Method read;];Class Box [Property value;Method get;];" +
        "Class Fixed [Property number;Method read;];Class Forward [Property field;];" +
        "Struct Point [Property x;Method doubled;];Enum Color [Property code;EnumMember Red;EnumMember Blue;];" +
        "Class Factory [Property number;Property extra;ConstructorFun of;];Function choice;Function choice;Function wrapped;")
    same("client outline", outline(b, index.documentSymbols(b.fileId)),
        "ErrorObject Boom;ErrorClass Fault [Property reason;];ErrorSet Failure;TypeAlias Count;" +
        "Global limit;Global total;Function infer;Function exercise;")

    val aTokens = index.semanticTokens(a.fileId)
    val bTokens = index.semanticTokens(b.fileId)
    tokenOrder(a, aTokens)
    tokenOrder(b, bTokens)
    token(a, aTokens, "class Box", "Box", 2, 7)
    token(a, aTokens, "struct Point", "Point", 3, 7)
    token(a, aTokens, "trait Source", "Source", 4, 7)
    token(a, aTokens, "enum class Color", "Color", 5, 7)
    token(b, bTokens, "Color.Red", "Red", 6, 4)
    token(a, aTokens, "Box<T", "T", 7, 7)
    token(b, bTokens, "count = choice", "choice", 8, 4)
    token(b, bTokens, "box.get", "get", 9, 4)
    token(b, bTokens, "factory.number", "number", 10, 4)
    token(b, bTokens, "choice(label", "label", 12, 4)
    token(b, bTokens, "val box", "box", 11, 7)
    token(b, bTokens, "var count", "count", 11, 3)
    token(b, bTokens, "    count", "count", 11, 16)
    token(b, bTokens, "++count", "count", 11, 16)
    token(b, bTokens, "label: String", "String", 2, 12)
    token(b, bTokens, "    eprintln", "eprintln", 8, 12)
    token(b, bTokens, "val list = ArrayList", "ArrayList", 2, 12)

    val box = index.definitionAt(a.fileId, offset(a, "class Box", "Box")) ?: return
    val uses = index.referencesOf(box.id, false)
    val withDecl = index.referencesOf(box.id, true)
    verify("Box reference count including declaration", uses.size() == 4 && withDecl.size() == 5)
    verify("Box declaration is first", !withDecl.isEmpty() && withDecl[0] == box.nameSpan)
    for (marker in arrayOf("import library.Box", "val box: Box", "= Box")) {
        val span = Span(b.fileId, offset(b, marker, "Box"), 3)
        verify("Box references include $marker", span in uses && span in withDecl)
    }
    val libraryUse = Span(a.fileId, offset(a, "fun wrapped(box: Box", "Box"), 3)
    verify("Box references include same-file type use", libraryUse in uses && libraryUse in withDecl)
    val value = index.definitionAt(a.fileId, offset(a, "Box<T>(val value", "value")) ?: return
    val localUses = index.referencesOf(value.id, false)
    verify("same-file property references", localUses.size() == 1 &&
        Span(a.fileId, offset(a, "get(): T = value", "value"), 5) in localUses)
}

fun toolingRecovery(text: String) {
    val diags = Diagnostics()
    val program = Program()
    program.addModule("app", false)
    addSource(text.toByteArray(), "partial.k", 0, diags, program)
    analyzeProgram(program, diags)
    for (d in diags.allDiagnostics()) println(d.message)
}

private fun rpc(method: String, params: JsonObject): JsonObject =
    jsonObject().put("jsonrpc", "2.0").put("method", method).put("params", params)

private fun parsed(raw: String): JsonObject {
    val result = (try? parseJson(raw))?.asObject()
    verify("valid JSON object: $raw", result != null)
    return result ?: jsonObject()
}

private fun exchange(server: LspServer, raw: String): JsonObject {
    val replies = server.handleMessage(raw)
    verify("one reply for $raw: $replies", replies.size() == 1)
    if (replies.size() != 1) return jsonObject()
    val reply = parsed(replies[0])
    verify("JSON-RPC response envelope: $reply", reply.getString("jsonrpc") == "2.0")
    return reply
}

private fun request(server: LspServer, method: String, params: JsonObject): JsonValue {
    val raw = rpc(method, params).put("id", "request-1").toJson()
    val reply = exchange(server, raw)
    verify("string id echoed: $reply", reply.getString("id") == "request-1")
    val result = reply["result"]
    verify("result for $method: $reply", result != null && reply["error"] == null)
    return result ?: JsonNull()
}

private fun docParams(uri: String): JsonObject =
    jsonObject().put("textDocument", jsonObject().put("uri", uri))

private fun position(line: Int, character: Int): JsonObject =
    jsonObject().put("line", line).put("character", character)

private fun range(sl: Int, sc: Int, el: Int, ec: Int): JsonObject =
    jsonObject().put("start", position(sl, sc)).put("end", position(el, ec))

private fun notify(server: LspServer, method: String, params: JsonObject): ArrayList<String> =
    server.handleMessage(rpc(method, params).toJson())

private fun open(server: LspServer, uri: String, text: String): ArrayList<String> {
    val doc = jsonObject().put("uri", uri).put("languageId", "kit").put("version", 1).put("text", text)
    return notify(server, "textDocument/didOpen", jsonObject().put("textDocument", doc))
}

private fun change(server: LspServer, uri: String, version: Int, text: String): ArrayList<String> {
    val doc = jsonObject().put("uri", uri).put("version", version)
    val changes = jsonArray().add(jsonObject().put("text", text))
    return notify(server, "textDocument/didChange",
        jsonObject().put("textDocument", doc).put("contentChanges", changes))
}

private fun published(messages: ArrayList<String>, uri: String): JsonArray {
    var found = 0
    var items = jsonArray()
    for (raw in messages) {
        val msg = parsed(raw)
        verify("publishDiagnostics notification envelope: $raw", msg.getString("jsonrpc") == "2.0" &&
            msg.getString("method") == "textDocument/publishDiagnostics" && msg["id"] == null)
        val params = msg.getObject("params")
        if (params?.getString("uri") != uri) continue
        val diagnostics = params?.getArray("diagnostics")
        verify("diagnostics array for $uri", diagnostics != null)
        if (diagnostics != null) items = diagnostics
        found++
    }
    verify("one diagnostics notification for $uri: $messages", found == 1)
    return items
}

private fun equalJson(label: String, actual: JsonValue?, expected: JsonValue) {
    if (actual != expected) println("$label: expected ${expected.toJson()}, got ${actual?.toJson()}")
}

private fun decodedTokens(result: JsonValue) {
    val data = result.asObject()?.getArray("data") ?: jsonArray()
    verify("nonempty semantic token data in groups of five: $result", data.size() >= 5 && data.size() % 5 == 0)
    var line = 0
    var column = 0
    var end = 0
    for (i in 0 until data.size() / 5) {
        val start = i * 5
        val dl = data[start].asInt() ?: -1
        val dc = data[start + 1].asInt() ?: -1
        val length = data[start + 2].asInt() ?: -1
        val kind = data[start + 3].asInt() ?: -1
        val mods = data[start + 4].asInt() ?: -1
        verify("valid semantic token $i: $dl $dc $length $kind $mods",
            dl >= 0 && dc >= 0 && length > 0 && kind in 0..12 && mods in 0..31)
        line += dl
        column = if (dl == 0) column + dc else dc
        verify("decoded semantic token $i at $line:$column follows previous end $end", dl > 0 || column >= end)
        end = column + length
    }
}

fun toolingCheckLsp(project: String) {
    val uri = filePathToUri("$project/src/Main.k")
    val peer = filePathToUri("$project/src/Peer File.k")
    same("escaped URI", filePathToUri("/tmp/kit files/é+%.k"), "file:///tmp/kit%20files/%C3%A9%2B%25.k")
    same("decoded URI", uriToFilePath("file:///tmp/kit%20files/%C3%A9%2B%25.k") ?: "", "/tmp/kit files/é+%.k")
    verify("invalid URI escapes", uriToFilePath("file:///tmp/a%2") == null &&
        uriToFilePath("file:///tmp/a%GG") == null && uriToFilePath("file:///tmp/a%00") == null)

    val server = LspServer()
    val init = request(server, "initialize", jsonObject()).asObject()
    verify("server name", init?.getObject("serverInfo")?.getString("name") == "kit")
    val caps = init?.getObject("capabilities")
    for (key in arrayOf("hoverProvider", "definitionProvider", "documentSymbolProvider", "documentFormattingProvider")) {
        verify("initialize capability $key", caps?.getBool(key) == true)
    }
    val semantic = caps?.getObject("semanticTokensProvider")
    verify("full semantic token support", semantic?.getBool("full") == true)
    val legend = semantic?.getObject("legend")
    equalJson("13 token types in legend order", legend?.getArray("tokenTypes"),
        jsonArray().add("namespace").add("type").add("class").add("struct").add("interface")
            .add("enum").add("enumMember").add("typeParameter").add("function").add("method")
            .add("property").add("variable").add("parameter"))
    equalJson("5 token modifiers in legend order", legend?.getArray("tokenModifiers"),
        jsonArray().add("declaration").add("definition").add("readonly").add("defaultLibrary").add("modification"))
    verify("initialized produces no messages", notify(server, "initialized", jsonObject()).isEmpty())

    val bad = open(server, uri, "fun bad() { /*é😀*/ missing }\n")
    val diagnostics = published(bad, uri)
    equalJson("diagnostic UTF-16 range and metadata", diagnostics,
        jsonArray().add(jsonObject().put("range", range(0, 20, 0, 27))
            .put("severity", 1).put("source", "kit").put("message", "unresolved reference 'missing'")))

    val fixed = "error object Boom\n/// Computes a number.\nfun run(fail: Boolean): !Int {\n" +
        "    if (fail) return Boom\n    return 17\n}\n" +
        "struct Point(val x: Int)\nfun  main(){}\n" +
        "fun emoji(): Int = /*é😀*/ try! run(false)\nfun cross(): Int = helper()\n"
    equalJson("didChange clears diagnostics", published(change(server, uri, 2, fixed), uri), jsonArray())
    val peerOpen = open(server, peer, "/// Overlay.\nfun helper(): Int = 8\n")
    equalJson("peer overlay diagnostics", published(peerOpen, peer), jsonArray())
    equalJson("original document diagnostics", published(peerOpen, uri), jsonArray())

    val onDecl = docParams(uri).put("position", position(2, 4))
    val onCall = docParams(uri).put("position", position(8, 32))
    val markdown = jsonObject().put("kind", "markdown")
        .put("value", "```kit\nfun run(fail: Boolean): Boom!Int\n```\n\nComputes a number.")
    equalJson("declaration hover", request(server, "textDocument/hover", onDecl),
        jsonObject().put("contents", markdown).put("range", range(2, 4, 2, 7)))
    equalJson("emoji-shifted call hover", request(server, "textDocument/hover", onCall),
        jsonObject().put("contents", markdown).put("range", range(8, 32, 8, 35)))
    equalJson("same-file definition", request(server, "textDocument/definition", onCall),
        jsonObject().put("uri", uri).put("range", range(2, 4, 2, 7)))
    val onCross = docParams(uri).put("position", position(9, 19))
    equalJson("cross-file overlay definition", request(server, "textDocument/definition", onCross),
        jsonObject().put("uri", peer).put("range", range(1, 4, 1, 10)))

    val symbols = request(server, "textDocument/documentSymbol", docParams(uri)).asArray()
    verify("six top-level symbols", symbols?.size() == 6)
    if (symbols != null && symbols.size() == 6) {
        val structure = symbols[2].asObject()
        verify("Point is a struct document symbol", structure?.getString("name") == "Point" &&
            structure?.getInt("kind") == 23)
        val children = structure?.getArray("children")
        verify("Point contains one property", children?.size() == 1)
        if (children != null && children.size() == 1) {
            val child = children[0].asObject()
            verify("x is a property document symbol", child?.getString("name") == "x" && child?.getInt("kind") == 7)
            equalJson("struct child selection range", child?.getObject("selectionRange"), range(6, 17, 6, 18))
        }
        verify("run is a function document symbol", symbols[1].asObject()?.getString("name") == "run" &&
            symbols[1].asObject()?.getInt("kind") == 12)
    }
    decodedTokens(request(server, "textDocument/semanticTokens/full", docParams(uri)))

    val formatting = docParams(uri).put("options", jsonObject().put("tabSize", 4).put("insertSpaces", true))
    published(change(server, uri, 3, "fun  main(){}"), uri)
    val formatted = "fun main() {}\n"
    equalJson("single full-document formatting edit", request(server, "textDocument/formatting", formatting),
        jsonArray().add(jsonObject().put("range", range(0, 0, 0, 13)).put("newText", formatted)))
    published(change(server, uri, 4, formatted), uri)
    equalJson("already formatted", request(server, "textDocument/formatting", formatting), jsonArray())
    val broken = published(change(server, uri, 5, "fun main("), uri)
    verify("broken overlay has syntax diagnostics", broken.size() > 0)
    equalJson("broken source formatting", request(server, "textDocument/formatting", formatting), jsonArray())

    equalJson("didClose clears diagnostics", published(notify(server, "textDocument/didClose", docParams(uri)), uri),
        jsonArray())
    equalJson("disk source restored after didClose",
        request(server, "textDocument/definition", docParams(uri).put("position", position(0, 4))),
        jsonObject().put("uri", uri).put("range", range(0, 4, 0, 8)))

    val unknown = exchange(server, rpc("noSuchMethod", jsonObject()).put("id", 42).toJson())
    verify("unknown method error", unknown.getInt("id") == 42 &&
        unknown.getObject("error")?.getInt("code") == -32601 && unknown["result"] == null)
    val invalid = exchange(server, "{")
    verify("parse error", invalid["id"]?.isNull() == true && invalid.getObject("error")?.getInt("code") == -32700)
    equalJson("shutdown result", request(server, "shutdown", jsonObject()), JsonNull())
    verify("shutdown waits for exit", !server.exiting)
    verify("exit after shutdown emits nothing", notify(server, "exit", jsonObject()).isEmpty())
    verify("orderly exit status", server.exiting && server.exitCode == 0)
    val premature = LspServer()
    verify("premature exit emits nothing", notify(premature, "exit", jsonObject()).isEmpty())
    verify("premature exit status", premature.exiting && premature.exitCode == 1)
}
)KIT";

std::string call(std::string_view fn, std::initializer_list<std::string_view> texts) {
  static image_test::DriverVm state({{"tooling_lsp_test.k", kDriver}});
  Vm& vm = *state.vm;
  HandleScope scope(vm.heap());
  std::vector<std::unique_ptr<Handle<StringObject>>> handles;
  std::vector<Value> args;
  for (std::string_view text : texts) {
    handles.push_back(std::make_unique<Handle<StringObject>>(
        vm.heap(), vm.heap().alloc_string(vm.types().string_mt(), text)));
    REQUIRE(handles.back()->get() != nullptr);
  }
  for (const auto& handle : handles) {
    args.push_back(Value{Type::ref_string(), reinterpret_cast<uint64_t>(handle->get())});
  }
  std::string out;
  std::expected<Value, std::string> result;
  {
    image_test::OutputCaptureGuard capture(vm, &out);
    result = vm.call(fn, args);
  }
  while (!handles.empty()) handles.pop_back();
  if (!result) std::println(stderr, "  runtime error: {}", result.error());
  REQUIRE(result.has_value());
  return out;
}

struct LspProject {
  std::filesystem::path path;

  LspProject() {
    auto pattern = (std::filesystem::temp_directory_path() / "kit-lsp-XXXXXX").string();
    const char* dir = ::mkdtemp(pattern.data());
    REQUIRE(dir != nullptr);
    path = std::filesystem::canonical(dir);
  }

  ~LspProject() {
    std::error_code ignored;
    std::filesystem::remove_all(path, ignored);
  }

  void write(std::string_view file, std::string_view content) const {
    std::ofstream out(path / file);
    out << content;
    out.close();
    REQUIRE(out.good());
  }
};

}  // namespace

TEST(tooling_analysis_index) {
  CHECK_EQ(call("toolingCheckAnalysis", {KIT_SOURCE_DIR "/std", kLibrary, kClient}), "");
  CHECK_EQ(call("toolingRecovery", {"fun f(): Int"}), "expected function body ('{' or '='), found end of file\n");
  CHECK_EQ(call("toolingRecovery", {"val = 1; val = 2"}),
           "expected identifier (property name), found '='\n");
  CHECK_EQ(call("toolingRecovery", {"fun f(x: ) {}"}), "expected identifier (type name), found ')'\n");
  CHECK_EQ(call("toolingRecovery", {"fun f(a: String) { ++a. }"}),
           "expected identifier after '.', found '}'\n");
}

TEST(tooling_lsp_v1_protocol) {
  LspProject project;
  REQUIRE(std::filesystem::create_directory(project.path / "src"));
  project.write("kit.toml", "[module]\nname = \"lsp-fixture\"\nkind = \"app\"\n");
  project.write("src/Main.k", "fun disk(): Int = 1\n");
  project.write("src/Peer File.k", "fun helper(): Int = 2\n");
  CHECK_EQ(call("toolingCheckLsp", {project.path.string()}), "");
}
