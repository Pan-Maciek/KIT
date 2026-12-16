#include <initializer_list>

#include "compiler/image_support.h"

namespace {

constexpr std::string_view kDocLibrary = R"KIT(package library

/// A value source.
/// Implementations provide a number.
trait Source {
    /// Reads the number.
    fun read(): Int

    /// Reads twice.
    fun twice(): Int = read() + read()
}

/**
 * A generic box.
 * Holds one value.
 */
class Box<T>(val value: T) {
    private var hits: Int = 0

    /// Returns the value.
    fun get(): T = value

    internal fun touch() {
        hits = hits + 1
    }
}

/// A source with a fixed number.
class Fixed(val number: Int) : Source {
    override fun read(): Int = number
}

/// Primary colors.
enum class Color { Red, Green }

class Factory {
    val number: Int

    /// Makes a factory.
    constructor fun of(number: Int): Factory = Factory { number }
}

private class Vault
internal fun auditCount(): Int = 1
private fun sealedKey(): Int = auditCount()

/// Picks a number.
fun choice(n: Int): Int = n

/// Picks a string.
fun choice(s: String): String = s
)KIT";

constexpr std::string_view kDocClient = R"KIT(import library.Box
import library.Fixed

/// Runs the example.
fun exercise(): Int = Box<Int>(Fixed(2).twice()).get()
)KIT";

constexpr std::string_view kGreet = R"KIT(package greet

/// Says hello to someone.
trait Greeter {
    /// The greeting for a name.
    fun greet(name: String): String
}

/// A friendly greeter.
class Hello(val punctuation: String) : Greeter {
    override fun greet(name: String): String = "hello, " + name + punctuation
}

/// Picks a number.
fun pick(n: Int): Int = n

/// Picks a string.
fun pick(s: String): String = s

error object Zero

/// Fails for zero.
fun failIfZero(n: Int): !Int {
    if (n == 0) return Zero
    return n
}
)KIT";

constexpr std::string_view kExtra = R"KIT(package extra

fun unused(): Int = 0
)KIT";

constexpr std::string_view kMain = R"KIT(import greet.pick
import greet.Zero
import greet.Hello
import extra.unused
import greet.Greeter
import greet.failIfZero

var counter = 0

fun welcome(who: Greeter): String = who.greet("kit")

fun main() {
    val friend = Hello("!")
    var total = pick(1)
    total = pick(total)
    counter = total
    println(welcome(friend))
    println(friend.greet(pick("x")))
    val safe = try failIfZero(counter) catch { is Zero -> 0 }
    println("$safe")
}
)KIT";

// Kept apart from the fixtures above, which must check cleanly.
constexpr std::string_view kIncomplete = R"KIT(import kit.core.*; trait Greeter {
    fun greet(name: String): String
}

trait Counter {
    fun count(): Int
}

class Silent : Greeter, Counter {
}

class Done : Counter {
    override fun count(): Int = 1
}
)KIT";

constexpr std::string_view kLint = R"KIT(package lint

fun describe(s: String): Int {
    val sure: String = s!!
    val copy = sure as String
    val unused = 1
    return sure.length + copy.length
}
)KIT";

const char* kDriver = R"KIT(import kit.collection.*; import kit.core.*; import kit.io.*; import kit.json.*; import driver.*

private fun dqCheck(label: String, ok: Boolean) {
    if (!ok) println(label)
}

private fun dqSame(label: String, actual: String, expected: String) {
    if (actual != expected) println("$label: expected [$expected], got [$actual]")
}

private fun dqHas(label: String, text: String, part: String) {
    if (!text.contains(part)) println("$label: missing [$part] in [$text]")
}

private fun dqLacks(label: String, text: String, part: String) {
    if (text.contains(part)) println("$label: unexpected [$part] in [$text]")
}

// Like addSource, keeping the trivia that holds the doc comments.
private fun dqParse(path: String, bytes: ReadOnlyArray<UByte>, module: Int, diags: Diagnostics,
                    program: Program): SourceText {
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
    return source
}

// DriverVm has no executable Resources section: std is read from disk. Returns the user module.
private fun dqLoadStd(stdDir: String, diags: Diagnostics, program: Program): Int {
    program.externalModule = program.addModule("std", false)
    for (path in testStdPaths(stdDir)) {
        val bytes = try readFileBytes(path) catch { else -> panic("cannot read $path") }
        dqParse(path, bytes, 0, diags, program)
        program.numStdlibFiles++
    }
    return program.addModule("app", false)
}

private class DqProgram(stdDir: String) {
    val diags = Diagnostics()
    val program = Program()
    private val module: Int = dqLoadStd(stdDir, diags, program)

    fun add(path: String, text: String): SourceText =
        dqParse(path, text.toByteArray(), module, diags, program)
}

private fun dqJson(label: String, raw: String): JsonObject {
    val value = (try? parseJson(raw))?.asObject()
    dqCheck("$label: not a JSON object: $raw", value != null)
    return value ?: jsonObject()
}

private fun dqArray(label: String, obj: JsonObject, key: String): JsonArray {
    val value = obj.getArray(key)
    dqCheck("$label: no array '$key' in ${obj.toJson()}", value != null)
    return value ?: jsonArray()
}

private fun dqObject(label: String, items: JsonArray, i: Int): JsonObject {
    val value = if (i < items.size()) items[i].asObject() else null
    dqCheck("$label: no object at $i of ${items.toJson()}", value != null)
    return value ?: jsonObject()
}

// The `key` strings of the objects in `items`, comma separated.
private fun dqStrings(items: JsonArray, key: String): String {
    val parts = ArrayList<String>()
    for (value in items.items) parts.add(value.asObject()?.getString(key) ?: "?")
    return joinToString(parts, ",")
}

private fun dqNamed(label: String, items: JsonArray, name: String): JsonObject {
    for (value in items.items) {
        val item = value.asObject() ?: continue
        if (item.getString("name") == name) return item
    }
    println("$label: no item named '$name' in ${items.toJson()}")
    return jsonObject()
}

// --- kit doc --------------------------------------------------------------------------

private fun dqDoc(index: AnalysisIndex, query: String, showAll: Boolean): String {
    val outcome = docRenderIndex(index, query, showAll, false)
    dqCheck("doc '$query' failed: ${outcome.error}", outcome.ok && outcome.error.isEmpty())
    return outcome.output
}

private fun dqDocItems(index: AnalysisIndex, query: String, showAll: Boolean, kind: String): JsonArray {
    val outcome = docRenderIndex(index, query, showAll, true)
    val label = "doc --json '$query'"
    dqCheck("$label failed: ${outcome.error}", outcome.ok)
    val obj = dqJson(label, outcome.output)
    dqCheck("$label envelope: ${outcome.output}", obj.getBool("ok") == true &&
        obj.getString("query") == query && obj.getString("kind") == kind)
    return dqArray(label, obj, "items")
}

private fun dqDocMissing(index: AnalysisIndex, query: String, showAll: Boolean) {
    val text = docRenderIndex(index, query, showAll, false)
    dqCheck("doc '$query' should fail: ${text.output}", !text.ok && text.output.isEmpty())
    dqHas("doc '$query' error", text.error, query)
    val json = docRenderIndex(index, query, showAll, true)
    dqCheck("doc --json '$query' should fail", !json.ok)
    val obj = dqJson("doc --json '$query'", json.output)
    dqCheck("doc --json '$query' error document: ${json.output}",
        obj.getBool("ok") == false && obj.getString("error") == json.error && !json.error.isEmpty())
}

private fun dqDocListings(index: AnalysisIndex) {
    val overview = dqDoc(index, "", false)
    for (part in arrayOf("package <default>\n  fun exercise(): Int  // Runs the example.",
                         "package library\n  class Box<T>(val value: T)  // A generic box.",
                         "trait Source  // A value source.", "enum class Color  // Primary colors.",
                         "class Factory", "fun choice(n: Int): Int  // Picks a number.",
                         "fun choice(s: String): String  // Picks a string."))
        dqHas("overview", overview, part)
    for (part in arrayOf("Vault", "auditCount", "sealedKey", "ArrayList", "Returns the value."))
        dqLacks("overview", overview, part)

    val all = dqDoc(index, "", true)
    for (part in arrayOf("private class Vault", "internal fun auditCount(): Int",
                         "private fun sealedKey(): Int"))
        dqHas("overview --all", all, part)
    dqLacks("overview --all", all, "ArrayList")

    val core = dqDoc(index, "kit.core", false)
    for (part in arrayOf("package kit.core", "trait Any", "class String"))
        dqHas("kit.core listing", core, part)
    dqLacks("kit.core listing", core, "exercise")
    val collections = dqDoc(index, "kit.collection", false)
    for (part in arrayOf("package kit.collection", "trait List<T>", "class ArrayList<T>"))
        dqHas("kit.collection listing", collections, part)
    dqLacks("kit.collection listing", collections, "class Box<T>")
    val jsonPkg = dqDoc(index, "kit.json", false)
    dqHas("kit.json listing", jsonPkg, "JsonValue")

    val pkg = dqDoc(index, "library", false)
    for (part in arrayOf("package library", "class Box<T>(val value: T)", "class Fixed(val number: Int)"))
        dqHas("package listing", pkg, part)
    for (part in arrayOf("exercise", "Vault", "auditCount", "sealedKey"))
        dqLacks("package listing", pkg, part)
    dqHas("package listing --all", dqDoc(index, "library", true), "private class Vault")

    val json = dqDocItems(index, "", false, "overview")
    dqSame("overview --json names", dqStrings(json, "name"),
        "exercise,Box,Color,Factory,Fixed,Source,choice,choice")
    val packaged = dqDocItems(index, "library", false, "package")
    dqSame("package --json names", dqStrings(packaged, "name"),
        "Box,Color,Factory,Fixed,Source,choice,choice")
    val withHidden = dqDocItems(index, "library", true, "package")
    dqSame("private item visibility", dqNamed("--all", withHidden, "Vault").getString("visibility") ?: "", "private")
    dqSame("internal item visibility",
        dqNamed("--all", withHidden, "auditCount").getString("visibility") ?: "", "internal")
    dqCheck("kit.collection --json lists List", dqStrings(dqDocItems(index, "kit.collection", false, "package"), "name").contains("List"))
}

private fun dqDocTypes(index: AnalysisIndex) {
    val box = dqDoc(index, "Box", false)
    dqSame("simple and qualified type queries agree", dqDoc(index, "library.Box", false), box)
    for (part in arrayOf("library.Box — library.k:", "class Box<T>(val value: T)\n    A generic box.\n    Holds one value.",
                         "\nProperties:\n  val value: T", "\nMethods:\n  fun get(): T  // Returns the value."))
        dqHas("Box", box, part)
    for (part in arrayOf("hits", "touch", "toString", "hashCode", "Constructors:"))
        dqLacks("Box", box, part)
    val full = dqDoc(index, "Box", true)
    for (part in arrayOf("private var hits: Int", "internal fun touch()", "Inherited:", "toString", "hashCode"))
        dqHas("Box --all", full, part)

    val factory = dqDoc(index, "Factory", false)
    dqHas("constructors", factory,
        "\nConstructors:\n  constructor fun of(number: Int): Factory  // Makes a factory.")
    dqHas("factory property", factory, "\nProperties:\n  val number: Int")
    val color = dqDoc(index, "library.Color", false)
    dqHas("enum entries", color, "\nEnum entries:\n  Color.Red\n  Color.Green")

    val fixed = dqDoc(index, "Fixed", false)
    for (part in arrayOf("A source with a fixed number.", "Implements: library.Source", "fun read(): Int",
                         "Inherited:", "fun twice(): Int  // from library.Source"))
        dqHas("Fixed", fixed, part)
    dqLacks("Fixed", fixed, "toString")
    dqHas("Fixed --all", dqDoc(index, "Fixed", true), "toString")

    val list = dqDoc(index, "kit.collection.List", false)
    dqSame("kit.collection.List and List agree", dqDoc(index, "List", false), list)
    for (part in arrayOf("trait List<T>", "Methods:", "fun size(): Int"))
        dqHas("kit.collection.List", list, part)
    // List declares hashCode itself; toString only comes from Any.
    dqLacks("kit.collection.List", list, "toString")
    dqHas("kit.collection.List --all", dqDoc(index, "kit.collection.List", true), "toString")

    val items = dqDocItems(index, "library.Box", false, "symbol")
    dqCheck("one Box item: ${items.toJson()}", items.size() == 1)
    val item = dqObject("Box item", items, 0)
    dqSame("Box kind", item.getString("kind") ?: "", "class")
    dqSame("Box qualifiedName", item.getString("qualifiedName") ?: "", "library.Box")
    dqSame("Box signature", item.getString("signature") ?: "", "class Box<T>(val value: T)")
    dqSame("Box doc", item.getString("doc") ?: "", "A generic box.\nHolds one value.")
    dqSame("Box visibility", item.getString("visibility") ?: "", "public")
    dqSame("Box file", item.getString("file") ?: "", "library.k")
    dqCheck("Box location", (item.getInt("line") ?: 0) > 1 && item.getInt("col") == 7 &&
        item.getBool("isStdlib") == false)
    val members = dqArray("Box", item, "members")
    dqSame("Box public members", dqStrings(members, "name"), "value,get")
    dqSame("member doc", dqNamed("Box members", members, "get").getString("doc") ?: "", "Returns the value.")
    val hidden = dqArray("Box --all", dqObject("Box --all", dqDocItems(index, "Box", true, "symbol"), 0), "members")
    dqSame("private member", dqNamed("--all", hidden, "hits").getString("visibility") ?: "", "private")
    dqSame("internal member", dqNamed("--all", hidden, "touch").getString("visibility") ?: "", "internal")
    dqCheck("Any members with --all", dqStrings(hidden, "name").contains("toString"))

    val inherited = dqArray("Fixed", dqObject("Fixed", dqDocItems(index, "Fixed", false, "symbol"), 0), "members")
    dqSame("declared then inherited members", dqStrings(inherited, "name"), "number,read,twice")
}

private fun dqDocMembers(index: AnalysisIndex) {
    val get = dqDoc(index, "library.Box.get", false)
    for (part in arrayOf("library.Box.get — library.k:", "in class Box<T>(val value: T)",
                         "fun get(): T\n    Returns the value."))
        dqHas("Box.get", get, part)
    dqHas("unqualified member", dqDoc(index, "Box.get", false), "fun get(): T")
    dqHas("std member", dqDoc(index, "kit.collection.List.size", false), "fun size(): Int")
    dqHas("std member owner", dqDoc(index, "kit.collection.List.size", false), "in trait List<T>")
    dqHas("enum entry", dqDoc(index, "Color.Red", false), "Color.Red")
    dqHas("overriding member", dqDoc(index, "Fixed.read", false), "library.Fixed.read — ")
    val twice = dqDoc(index, "Fixed.twice", false)
    for (part in arrayOf("library.Source.twice — ", "in class Fixed(val number: Int)",
                         "fun twice(): Int\n    Reads twice."))
        dqHas("inherited default member", twice, part)

    val items = dqDocItems(index, "library.Box.get", false, "symbol")
    val item = dqObject("Box.get", items, 0)
    dqSame("member container signature", item.getString("containerSignature") ?: "", "class Box<T>(val value: T)")
    dqSame("member kind", item.getString("kind") ?: "", "method")
    dqSame("member signature", item.getString("signature") ?: "", "fun get(): T")
    val from = dqObject("Fixed.twice", dqDocItems(index, "Fixed.twice", false, "symbol"), 0)
    dqSame("inherited member container", from.getString("container") ?: "", "library.Source")
    dqSame("looked up on", from.getString("containerSignature") ?: "", "class Fixed(val number: Int)")

    val overloads = dqDoc(index, "choice", false)
    for (part in arrayOf("fun choice(n: Int): Int\n    Picks a number.",
                         "fun choice(s: String): String\n    Picks a string."))
        dqHas("overloads", overloads, part)
    val both = dqDocItems(index, "choice", false, "symbol")
    dqSame("overload signatures", dqStrings(both, "signature"),
        "fun choice(n: Int): Int,fun choice(s: String): String")

    for (query in arrayOf("NoSuchThing", "library.Box.nothing", "Vault", "library.auditCount", "Box.hits",
                          "Box.touch"))
        dqDocMissing(index, query, false)
    dqHas("private type with --all", dqDoc(index, "Vault", true), "private class Vault")
    dqHas("internal function with --all", dqDoc(index, "library.auditCount", true), "internal fun auditCount(): Int")
    dqHas("private member with --all", dqDoc(index, "Box.hits", true), "private var hits: Int")
    dqHas("internal member with --all", dqDoc(index, "Box.touch", true), "internal fun touch()")
}

fun toolingCheckDoc(stdDir: String, library: String, client: String) {
    val fixture = DqProgram(stdDir)
    fixture.add("library.k", library)
    fixture.add("client.k", client)
    val index = analyzeProgram(fixture.program, fixture.diags)
    if (fixture.diags.hasErrors()) {
        println(fixture.diags.formatAll())
        return
    }
    dqDocListings(index)
    dqDocTypes(index)
    dqDocMembers(index)
}

// --- kit query ------------------------------------------------------------------------

private fun dqAt(src: SourceText, marker: String, name: String): LineCol {
    val start = src.textOf(0, src.bytes.size).indexOf(marker)
    dqCheck("invalid marker [$marker] for [$name] in ${src.path}", start >= 0 && marker.endsWith(name))
    return src.lineCol(start + marker.length - name.length)
}

private fun dqPos(src: SourceText, marker: String, name: String): String {
    val at = dqAt(src, marker, name)
    return "${src.path}:${at.line}:${at.col}"
}

private fun dqRun(snap: SemanticSnapshot, sub: String, target: String, showAll: Boolean,
                  includeDecl: Boolean): String {
    val outcome = queryRun(snap, sub, target, showAll, includeDecl, false)
    dqCheck("query $sub '$target' failed: ${outcome.error}",
        outcome.ok && outcome.exitCode == 0 && outcome.error.isEmpty())
    return outcome.output
}

private fun dqRunJson(snap: SemanticSnapshot, sub: String, target: String, showAll: Boolean,
                      includeDecl: Boolean): JsonObject {
    val outcome = queryRun(snap, sub, target, showAll, includeDecl, true)
    val label = "query --json $sub '$target'"
    dqCheck("$label failed: ${outcome.error}", outcome.ok && outcome.exitCode == 0)
    val obj = dqJson(label, outcome.output)
    dqCheck("$label envelope: ${outcome.output}", obj.getBool("ok") == true && obj.getString("subcommand") == sub)
    return obj
}

private fun dqRunFails(snap: SemanticSnapshot, sub: String, target: String, part: String) {
    val text = queryRun(snap, sub, target, false, false, false)
    dqCheck("query $sub '$target' should fail: ${text.output}",
        !text.ok && text.exitCode == 1 && text.output.isEmpty())
    dqHas("query $sub '$target' error", text.error, part)
    val json = queryRun(snap, sub, target, false, false, true)
    dqCheck("query --json $sub '$target' should fail", !json.ok && json.exitCode == 1)
    val obj = dqJson("query --json $sub '$target'", json.output)
    dqCheck("query --json $sub '$target' error document: ${json.output}",
        obj.getBool("ok") == false && obj.getString("error") == text.error)
}

private fun dqSymbols(snap: SemanticSnapshot) {
    val all = dqRun(snap, "symbols", "", false, false)
    for (part in arrayOf("greet.Greeter", "greet.Hello", "greet.failIfZero", "extra.unused", "welcome",
                         "main.k:", "greet.k:", "fun pick(n: Int): Int"))
        dqHas("workspace symbols", all, part)
    dqLacks("workspace symbols", all, "[std]")
    dqLacks("workspace symbols", all, "ArrayList")

    val filtered = dqRun(snap, "symbols", "HELL", false, false)
    dqHas("filtered symbols", filtered, "greet.Hello")
    dqLacks("filtered symbols", filtered, "welcome")
    dqSame("filtered --json names",
        dqStrings(dqArray("symbols", dqRunJson(snap, "symbols", "HELL", false, false), "symbols"), "qualifiedName"),
        "greet.Hello")

    dqHas("--all includes std", dqRun(snap, "symbols", "println", true, false), "[std]")
    dqHas("--all includes locals", dqRun(snap, "symbols", "friend", true, false), "val friend: greet.Hello")
    dqLacks("locals are hidden", dqRun(snap, "symbols", "friend", false, false), "val friend")
    val std = dqArray("symbols --all", dqRunJson(snap, "symbols", "ArrayList", true, false), "symbols")
    dqCheck("std symbol flag: ${std.toJson()}", std.size() > 0 && dqNamed("--all", std, "ArrayList").getBool("stdlib") == true)

    val req = QueryRequest("symbols", "")
    req.file = "greet.k"
    val outline = queryExecute(snap, req)
    dqCheck("outline: ${outline.error}", outline.ok)
    for (part in arrayOf("trait", "Greeter", "class", "Hello", "  method", "failIfZero", "greet.k:"))
        dqHas("outline", outline.output, part)
    dqLacks("outline is one file", outline.output, "welcome")
    req.asJson = true
    val json = dqJson("outline --json", queryExecute(snap, req).output)
    dqSame("outline file", json.getString("file") ?: "", "greet.k")
    val symbols = dqArray("outline", json, "symbols")
    dqSame("outline names", dqStrings(symbols, "name"), "Greeter,Hello,pick,pick,Zero,failIfZero")
    dqSame("outline children",
        dqStrings(dqArray("outline", dqNamed("outline", symbols, "Greeter"), "children"), "name"), "greet")
    req.file = "nowhere.k"
    req.asJson = false
    val missing = queryExecute(snap, req)
    dqCheck("outline of an unknown file", !missing.ok && missing.exitCode == 1)
    dqHas("outline of an unknown file", missing.error, "nowhere.k")
}

private fun dqDefinitions(snap: SemanticSnapshot, greet: SourceText, main: SourceText) {
    val decl = dqAt(greet, "class Hello", "Hello")
    val where = "greet.k:${decl.line}:${decl.col}"
    val byName = dqRun(snap, "def", "Hello", false, false)
    for (part in arrayOf("$where: class greet.Hello", "class Hello(val punctuation: String)", "A friendly greeter."))
        dqHas("def Hello", byName, part)
    dqSame("def by qualified name", dqRun(snap, "def", "greet.Hello", false, false), byName)
    dqSame("def by position of a use", dqRun(snap, "def", dqPos(main, "= Hello", "Hello"), false, false), byName)

    val def = dqRunJson(snap, "def", dqPos(main, "who.greet", "greet"), false, false).getObject("definition")
        ?: jsonObject()
    val at = dqAt(greet, "fun greet", "greet")
    dqSame("def --json name", def.getString("qualifiedName") ?: "", "greet.Greeter.greet")
    dqSame("def --json kind", def.getString("kind") ?: "", "method")
    dqSame("def --json signature", def.getString("signature") ?: "", "fun greet(name: String): String")
    dqSame("def --json doc", def.getString("doc") ?: "", "The greeting for a name.")
    dqSame("def --json file", def.getString("file") ?: "", "greet.k")
    dqCheck("def --json range: ${def.toJson()}", def.getInt("line") == at.line && def.getInt("col") == at.col &&
        def.getInt("endLine") == at.line && def.getInt("endCol") == at.col + 5 && def.getBool("stdlib") == false)

    dqRunFails(snap, "def", "NoSuchThing", "no symbol named 'NoSuchThing'")
    dqRunFails(snap, "def", "pick", "ambiguous")
    dqRunFails(snap, "def", "greet", "greet.Hello.greet")
    dqRunFails(snap, "def", "main.k:999:1", "out of range")
    dqRunFails(snap, "def", "nowhere.k:1:1", "nowhere.k")
    dqRunFails(snap, "def", "", "missing target")
    dqRunFails(snap, "bogus", "Hello", "unknown query")
}

private fun dqReferences(snap: SemanticSnapshot, greet: SourceText, main: SourceText) {
    val decl = dqAt(main, "var counter", "counter")
    val write = dqAt(main, "    counter", "counter")
    val read = dqAt(main, "failIfZero(counter", "counter")
    for (includeDecl in arrayOf(false, true)) {
        val text = dqRun(snap, "refs", "counter", false, includeDecl)
        dqHas("refs write", text, "main.k:${write.line}:${write.col}")
        dqHas("refs read", text, "main.k:${read.line}:${read.col}")
        dqHas("refs write marker", text, "write")
        dqHas("refs source line", text, "counter = total")
        dqCheck("declaration listed iff asked: $text",
            text.contains("main.k:${decl.line}:${decl.col}") == includeDecl)

        val refs = dqArray("refs", dqRunJson(snap, "refs", "counter", false, includeDecl), "references")
        val actual = ArrayList<String>()
        for (value in refs.items) {
            val r = value.asObject() ?: continue
            dqSame("reference file", r.getString("file") ?: "", "main.k")
            actual.add("${r.getInt("line") ?: 0}:${r.getInt("col") ?: 0}:${r.getBool("isWrite") == true}:${r.getBool("isDecl") == true}")
        }
        val uses = "${write.line}:${write.col}:true:false;${read.line}:${read.col}:false:false"
        val expected = if (includeDecl) "${decl.line}:${decl.col}:false:true;$uses" else uses
        dqSame("refs --json includeDecl=$includeDecl", joinToString(actual, ";"), expected)
    }
    val cross = dqRun(snap, "refs", "greet.Hello", false, true)
    for (part in arrayOf(dqPos(greet, "class Hello", "Hello"), dqPos(main, "import greet.Hello", "Hello"),
                         dqPos(main, "= Hello", "Hello")))
        dqHas("cross-file refs", cross, part)
    dqRunFails(snap, "refs", "NoSuchThing", "no symbol named")
}

private fun dqCallers(snap: SemanticSnapshot, greet: SourceText, main: SourceText) {
    val call = dqAt(main, "println(welcome", "welcome")
    val caller = dqAt(main, "fun main", "main")
    val text = dqRun(snap, "callers", "welcome", false, false)
    for (part in arrayOf("main.k:${call.line}:${call.col}", "function", "main", "println(welcome(friend))"))
        dqHas("callers", text, part)
    val callers = dqArray("callers", dqRunJson(snap, "callers", "welcome", false, false), "callers")
    dqCheck("one caller of welcome: ${callers.toJson()}", callers.size() == 1)
    val item = dqObject("callers", callers, 0)
    dqSame("callerName", item.getString("callerName") ?: "", "main")
    dqSame("callerKind", item.getString("callerKind") ?: "", "function")
    dqSame("caller file", item.getString("file") ?: "", "main.k")
    dqCheck("call site and caller: ${item.toJson()}", item.getInt("line") == call.line &&
        item.getInt("col") == call.col && item.getInt("callerLine") == caller.line &&
        item.getInt("callerCol") == caller.col)

    val viaTrait = dqArray("callers",
        dqRunJson(snap, "callers", dqPos(greet, "fun greet", "greet"), false, false), "callers")
    dqSame("callers of the trait method", dqStrings(viaTrait, "callerName"), "welcome")
    val dispatch = dqAt(main, "who.greet", "greet")
    val site = dqObject("trait caller", viaTrait, 0)
    dqCheck("trait call site: ${site.toJson()}",
        site.getInt("line") == dispatch.line && site.getInt("col") == dispatch.col)
    dqHas("callers of the trait method (text)", dqRun(snap, "callers", "Greeter.greet", false, false), "welcome")
    dqRunFails(snap, "callers", "NoSuchThing", "no symbol named")
}

private fun dqImplementations(snap: SemanticSnapshot, greet: SourceText) {
    val impl = dqAt(greet, "class Hello", "Hello")
    val text = dqRun(snap, "impls", "Greeter", false, false)
    dqHas("impls", text, "greet.Hello")
    dqHas("impls location", text, "greet.k:${impl.line}:${impl.col}")
    val types = dqArray("impls", dqRunJson(snap, "impls", "greet.Greeter", false, false), "implementations")
    dqSame("implementing classes", dqStrings(types, "qualifiedName"), "greet.Hello")

    dqHas("method impls", dqRun(snap, "impls", "Greeter.greet", false, false), "greet.Hello.greet")
    val methods = dqArray("impls",
        dqRunJson(snap, "impls", dqPos(greet, "fun greet", "greet"), false, false), "implementations")
    dqSame("overriding methods", dqStrings(methods, "qualifiedName"), "greet.Hello.greet")
    dqRunFails(snap, "impls", "NoSuchThing", "no symbol named")
}

private fun dqTypes(snap: SemanticSnapshot, main: SourceText) {
    val local = dqPos(main, "println(welcome(friend", "friend")
    val text = dqRun(snap, "type", local, false, false)
    dqHas("type of a local", text, "signature: val friend: greet.Hello")
    dqHas("type definition", text, "defined:   greet.Hello")
    val typed = dqRunJson(snap, "type", local, false, false).getObject("type") ?: jsonObject()
    dqSame("local signature", typed.getString("signature") ?: "", "val friend: greet.Hello")
    dqSame("local type definition", typed.getObject("typeDefinition")?.getString("qualifiedName") ?: "",
        "greet.Hello")
    dqSame("infallible", typed.getString("errorSet") ?: "?", "")

    val call = dqPos(main, "try failIfZero", "failIfZero")
    val fallible = dqRun(snap, "type", call, false, false)
    dqHas("fallible call", fallible, "fun failIfZero(n: Int): greet.Zero!Int")
    dqHas("fallible call errors", fallible, "errors:    greet.Zero")
    val atCall = dqRunJson(snap, "type", call, false, false).getObject("type") ?: jsonObject()
    dqSame("call error set", atCall.getString("errorSet") ?: "", "greet.Zero")

    dqHas("type by name", dqRun(snap, "type", "failIfZero", false, false), "errors:    greet.Zero")
    val named = dqRunJson(snap, "type", "greet.failIfZero", false, false).getObject("type") ?: jsonObject()
    dqSame("named signature", named.getString("signature") ?: "", "fun failIfZero(n: Int): greet.Zero!Int")
    dqSame("named error set", named.getString("errorSet") ?: "", "greet.Zero")
    dqSame("named doc", named.getString("doc") ?: "", "Fails for zero.")
    val global = dqRunJson(snap, "type", "counter", false, false).getObject("type") ?: jsonObject()
    dqSame("global signature", global.getString("signature") ?: "", "var counter: Int")
    dqRunFails(snap, "type", "NoSuchThing", "no symbol named")
}

// --- kit refactor ---------------------------------------------------------------------

private fun dqUpdated(outcome: RefactorOutcome, path: String): String {
    for (f in outcome.files) if (f.path == path) return f.updated
    println("no edit of $path")
    return ""
}

private fun dqRefused(label: String, outcome: RefactorOutcome, part: String) {
    dqCheck("$label should be refused", !outcome.ok && outcome.changed() == 0)
    dqHas(label, outcome.error, part)
}

private fun dqRename(snap: SemanticSnapshot) {
    val renamed = refactorRename(snap, "Greeter.greet", "salute")
    dqCheck("rename: ${renamed.error}", renamed.ok && renamed.error.isEmpty() && renamed.changed() == 2)
    dqSame("renamed edit validates", refactorValidate(snap, renamed.files), "")
    val greet = dqUpdated(renamed, "greet.k")
    dqHas("renamed declaration", greet, "    fun salute(name: String): String\n")
    dqHas("renamed override", greet, "override fun salute(name: String)")
    val main = dqUpdated(renamed, "main.k")
    dqHas("renamed trait call", main, "who.salute(\"kit\")")
    dqHas("renamed class call", main, "friend.salute(pick(\"x\"))")
    for (f in renamed.files) {
        dqHas("diff of ${f.path}", f.diff(), "--- a/${f.path}")
        dqHas("diff of ${f.path}", f.diff(), "salute")
        dqCheck("edit count of ${f.path}", f.editCount == 2 && f.original != f.updated)
    }

    dqRefused("collision", refactorRename(snap, "welcome", "main"), "already exists")
    dqRefused("keyword", refactorRename(snap, "welcome", "fun"), "invalid identifier 'fun'")
    dqRefused("std type", refactorRename(snap, "String", "Text"), "cannot rename")
    dqRefused("std function", refactorRename(snap, "kit.io.eprintln", "report"), "cannot rename")
    dqRefused("missing symbol", refactorRename(snap, "NoSuchThing", "other"), "no symbol named")
}

private fun dqOrganize(snap: SemanticSnapshot, stdDir: String, greet: String, extra: String) {
    val organized = refactorOrganizeImports(snap, refactorUserFiles(snap))
    dqCheck("organize: ${organized.error}", organized.ok && organized.changed() == 1)
    dqSame("organized imports validate", refactorValidate(snap, organized.files), "")
    val main = dqUpdated(organized, "main.k")
    dqHas("sorted imports", main,
        "import greet.Greeter\nimport greet.Hello\nimport greet.Zero\nimport greet.failIfZero\nimport greet.pick\n")
    dqLacks("unused import", main, "import extra.unused")
    dqHas("code is kept", main, "fun welcome(who: Greeter): String = who.greet(\"kit\")")

    val again = DqProgram(stdDir)
    again.add("greet.k", greet)
    again.add("extra.k", extra)
    again.add("main.k", main)
    val next = semanticSnapshotOf(again.program, again.diags)
    dqCheck("organized program checks: ${again.diags.formatAll()}", !again.diags.hasErrors())
    val twice = refactorOrganizeImports(next, refactorUserFiles(next))
    dqCheck("organize is idempotent: ${twice.error}", twice.ok && twice.changed() == 0)
}

private fun dqRefusedEdit(snap: SemanticSnapshot, src: SourceText, appended: String, part: String) {
    val original = semanticSourceText(src)
    val files = ArrayList<RefactorFileEdit>()
    files.add(RefactorFileEdit(src.fileId, src.path, original, original + appended, 1))
    val refusal = refactorValidate(snap, files)
    dqCheck("validate must refuse [$appended]", !refusal.isEmpty())
    dqHas("validate [$appended]", refusal, part)
}

private fun dqDiagnostics(snap: SemanticSnapshot) {
    val text = dqRun(snap, "diagnostics", "", false, false)
    dqHas("diagnostics text", text, "main.k:4:1: warning: Remove unused import 'extra.unused' [unused-import]")
    val json = dqRunJson(snap, "diagnostics", "", false, false)
    val items = dqArray("diagnostics", json, "diagnostics")
    dqSame("diagnostic count", "${items.size()}", "1")
    val item = dqObject("diagnostics", items, 0)
    dqSame("diagnostic severity", item.getString("severity") ?: "", "warning")
    dqSame("diagnostic code", item.getString("code") ?: "", "unused-import")
    dqSame("diagnostic message", item.getString("message") ?: "", "Remove unused import 'extra.unused'")
    dqSame("diagnostic file", item.getString("file") ?: "", "main.k")
    dqCheck("diagnostic location: ${item.toJson()}", item.getInt("line") == 4 && item.getInt("col") == 1)
}

private fun dqLintDiagnostics(stdDir: String, lint: String) {
    val fixture = DqProgram(stdDir)
    fixture.add("lint.k", lint)
    val snap = semanticSnapshotOf(fixture.program, fixture.diags)
    dqCheck("lint fixture checks: ${fixture.diags.formatAll()}", !fixture.diags.hasErrors())
    val text = dqRun(snap, "diagnostics", "", false, false)
    for (part in arrayOf("warning: Remove redundant '!!' [redundant-not-null]",
                         "warning: Remove redundant cast [redundant-cast]",
                         "warning: Prefix unused variable 'unused' with '_' [unused-variable]"))
        dqHas("lint diagnostics", text, part)
    val json = dqRunJson(snap, "diagnostics", "", false, false)
    dqSame("lint diagnostic codes", dqStrings(dqArray("lint diagnostics", json, "diagnostics"), "code"),
        "redundant-not-null,redundant-cast,unused-variable")

    val bad = DqProgram(stdDir)
    bad.add("bad.k", "fun broken(): String = 1\n")
    val badSnap = semanticSnapshotOf(bad.program, bad.diags)
    val failed = queryRun(badSnap, "diagnostics", "", false, false, false)
    dqCheck("diagnostics with errors: ${failed.output}", failed.ok && failed.exitCode == 1)
    dqHas("diagnostics error line", failed.output, "bad.k:1:")
    dqHas("diagnostics error message", failed.output, "error: type mismatch")
    val badJson = dqJson("diagnostics errors --json",
        queryRun(badSnap, "diagnostics", "", false, false, true).output)
    dqCheck("diagnostics with errors --json: ${badJson.toJson()}", badJson.getBool("ok") == false)
    val badItems = dqArray("diagnostics errors", badJson, "diagnostics")
    dqCheck("diagnostics error severity", badItems.size() > 0 &&
        dqObject("diagnostics errors", badItems, 0).getString("severity") == "error")
}

fun toolingCheckLintDiagnostics(stdDir: String, lint: String) {
    dqLintDiagnostics(stdDir, lint)
}

fun toolingCheckQueryRefactor(stdDir: String, greet: String, extra: String, main: String) {
    val fixture = DqProgram(stdDir)
    val g = fixture.add("greet.k", greet)
    fixture.add("extra.k", extra)
    val m = fixture.add("main.k", main)
    val snap = semanticSnapshotOf(fixture.program, fixture.diags)
    if (fixture.diags.hasErrors()) {
        println(fixture.diags.formatAll())
        return
    }
    dqSymbols(snap)
    dqDefinitions(snap, g, m)
    dqReferences(snap, g, m)
    dqCallers(snap, g, m)
    dqImplementations(snap, g)
    dqTypes(snap, m)
    dqDiagnostics(snap)
    dqRename(snap)
    dqOrganize(snap, stdDir, greet, extra)

    dqSame("no edits validate", refactorValidate(snap, ArrayList<RefactorFileEdit>()), "")
    dqRefusedEdit(snap, m, "\nfun broken( {\n", "would not parse")
    dqRefusedEdit(snap, m, "\nfun wrong(): String = 1\n", "error(s)")
    dqRefusedEdit(snap, g, "\nfun dangling(): Int = nowhere\n", "nowhere")
    dqCheck("refactorings leave the snapshot alone", !snap.diags.hasErrors() &&
        semanticSourceText(m) == main && semanticSourceText(g) == greet)
}

fun toolingCheckStubTrait(stdDir: String, incomplete: String) {
    val fixture = DqProgram(stdDir)
    val src = fixture.add("incomplete.k", incomplete)
    val snap = semanticSnapshotOf(fixture.program, fixture.diags)
    dqCheck("the fixture is incomplete", fixture.diags.hasErrors())

    val stubbed = refactorStubTrait(snap, "Silent")
    dqCheck("stub-trait: ${stubbed.error}", stubbed.ok && stubbed.changed() == 1)
    dqSame("stubs validate", refactorValidate(snap, stubbed.files), "")
    val text = dqUpdated(stubbed, "incomplete.k")
    dqHas("first trait", text, "override fun greet(name: String): String")
    dqHas("second trait", text, "override fun count(): Int { panic(\"TODO\") }")
    for (f in stubbed.files) dqCheck("one stub per missing member: ${f.editCount}", f.editCount == 2)

    val fixed = DqProgram(stdDir)
    fixed.add("incomplete.k", text)
    analyzeProgram(fixed.program, fixed.diags)
    dqCheck("stubbed program checks: ${fixed.diags.formatAll()} in $text", !fixed.diags.hasErrors())

    val byPosition = refactorStubTrait(snap, dqPos(src, "class Silent", "Silent"))
    dqCheck("stub-trait by position: ${byPosition.error}", byPosition.ok)
    dqSame("same stubs by position", dqUpdated(byPosition, "incomplete.k"), text)
    val done = refactorStubTrait(snap, "Done")
    dqCheck("nothing to stub: ${done.error}", done.ok && done.changed() == 0)
    dqRefused("stub a trait", refactorStubTrait(snap, "Counter"), "not a class or struct")
    dqRefused("stub a missing class", refactorStubTrait(snap, "NoSuchThing"), "no symbol named")
}
)KIT";

std::string call(std::string_view fn, std::initializer_list<std::string_view> texts) {
  static image_test::DriverVm state({{"tooling_doc_query_test.k", kDriver}});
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

}  // namespace

TEST(tooling_doc) {
  CHECK_EQ(call("toolingCheckDoc", {KIT_SOURCE_DIR "/std", kDocLibrary, kDocClient}), "");
}

TEST(tooling_query_diagnostics) {
  CHECK_EQ(call("toolingCheckLintDiagnostics", {KIT_SOURCE_DIR "/std", kLint}), "");
}

TEST(tooling_query_refactor) {
  CHECK_EQ(call("toolingCheckQueryRefactor", {KIT_SOURCE_DIR "/std", kGreet, kExtra, kMain}), "");
  CHECK_EQ(call("toolingCheckStubTrait", {KIT_SOURCE_DIR "/std", kIncomplete}), "");
}
