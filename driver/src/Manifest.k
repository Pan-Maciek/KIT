package driver

// kit.toml (and a bundle's META/module.toml), docs/design/modules.md §3 and §4.

// Version of the `.klib` layout ([bundle] format in META/module.toml).
val bundleFormat = 2

// `value` is a path for a kit.toml dependency and a version for a bundle's.
type Dependency = (name: String, value: String)

// `kind` in kit.toml.
enum class ModuleKind(val text: String) { App("app"), Library("library") }

class Manifest(val dir: String, val fromBundle: Boolean) {
    var name = ""
    var version = "0.0.0"
    var edition = ""
    var kind = ModuleKind.App
    var sources = ArrayList<String>()
    var tests = ArrayList<String>()
    val deps = ArrayList<Dependency>()        // name -> directory (or .klib)
    val bundleDeps = ArrayList<Dependency>()  // name -> version
    // A module read from a bundle (`dir` is the .klib file): its part is
    // precompiled and its sources are only type-checked against.
    var prebuilt: ImmutableArray<UByte>? = null  // the part's image
    val bundleSources = ArrayList<SourceFile>()
}

fun validModuleName(s: String): Boolean {
    if (s.isEmpty() || !isAsciiLetter(s.byteAt(0).toInt())) return false
    for (i in 1 until s.length) {
        val c = s.byteAt(i).toInt()
        if (!isAsciiLetterOrDigit(c) && c != '_'.code && c != '-'.code) return false
    }
    return s != "std" && s != "app"
}

// Reads the typed keys of [module]; the first wrong type is left in `error`.
private class ModuleTable(val table: SortedMap<TomlValue>) {
    var error = ""

    fun string(key: String, fallback: String): String {
        val v = table.get(key) ?: return fallback
        if (v is TomlString) return v.text
        if (error.isEmpty()) error = "'$key' must be a string"
        return fallback
    }

    fun list(key: String, fallback: String): ArrayList<String> {
        val v = table.get(key)
        if (v != null) {
            if (v is TomlArray) return v.items
            if (error.isEmpty()) error = "'$key' must be an array of strings"
        }
        val out = ArrayList<String>()
        out.add(fallback)
        return out
    }
}

private fun knownKey(key: String, bundle: Boolean): Boolean =
    key == "name" || key == "version" || key == "edition" || key == "kind" ||
        (!bundle && (key == "sources" || key == "tests"))

// The only field of `{ field = "..." }`, or null if `value` is anything else.
private fun onlyField(value: TomlValue?, field: String): String? {
    if (value !is TomlInlineTable) return null
    if (value.fields.size() != 1) return null
    return value.fields.get(field)
}

// kit.toml (`bundle == false`) or a bundle's META/module.toml (`bundle == true`).
fun parseManifest(src: String, filename: String, dir: String, bundle: Boolean): Outcome<Manifest> {
    val parsed = parseToml(src, filename)
    return when (parsed) {
        is Fail -> Fail<Manifest>(parsed.message)
        is Ok -> {
            val m = Manifest(dir, bundle)
            val message = fillManifest(m, parsed.value)
            if (message == null) Ok<Manifest>(m) else Fail<Manifest>("$filename: error: $message")
        }
    }
}

// Fills `m` from the document; returns what is wrong with it, if anything.
private fun fillManifest(m: Manifest, doc: TomlDocument): String? {
    val bundle = m.fromBundle
    for (table in doc.keys) {
        if (table.isEmpty()) {
            if (!doc.get(table)!!.isEmpty()) return "keys must be inside a table such as [module]"
        } else if (table != "module" && table != "dependencies" && !(bundle && table == "bundle")) {
            return "unknown table '[$table]'"
        }
    }
    val module = doc.get("module") ?: return "missing table [module]"
    for (key in module.keys) {
        if (!knownKey(key, bundle)) return "unknown key '$key' in [module]"
    }
    val keys = ModuleTable(module)
    m.name = keys.string("name", m.name)
    m.version = keys.string("version", m.version)
    m.edition = keys.string("edition", m.edition)
    val kindText = keys.string("kind", m.kind.text)
    m.sources = keys.list("sources", "src")
    m.tests = keys.list("tests", "test")
    if (!keys.error.isEmpty()) return keys.error
    if (m.name.isEmpty()) return "[module] needs a 'name'"
    if (!validModuleName(m.name))
        return "invalid module name '${m.name}' (letters, digits, '_' and '-'; not 'std' or 'app')"
    if (kindText != "app" && kindText != "library") return "'kind' must be \"app\" or \"library\", not \"$kindText\""
    m.kind = if (kindText == "app") ModuleKind.App else ModuleKind.Library
    if (bundle) {
        if (m.kind != ModuleKind.Library) return "a bundle must hold a library"
        val format = doc.get("bundle")?.get("format")
        if (format !is TomlInteger) return "[bundle] needs an integer 'format'"
        if (format.text != stringOf(bundleFormat))
            return "bundle format ${format.text} is not supported (this kit reads format $bundleFormat)"
    }

    val deps = doc.get("dependencies") ?: return null
    for (name in deps.keys) {
        if (bundle) {
            val version = onlyField(deps.get(name), "version")
                ?: return $"""dependency '$name' must be { version = "..." }"""
            m.bundleDeps.add((name, version))
        } else {
            val path = onlyField(deps.get(name), "path")
                ?: return $"""dependency '$name' must be { path = "..." } (only local paths are supported)"""
            m.deps.add((name, joinPath(m.dir, path)))
        }
    }
    return null
}
