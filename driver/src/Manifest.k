package driver

import kit.collection.*
import kit.core.*
import kit.text.*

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
    val staticLibs = ArrayList<String>()  // resolved archive paths in link order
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

// Reads the typed keys of [module].
private class ModuleTable(val table: SortedMap<TomlValue>) {
    fun string(key: String, fallback: String): DriverError!String {
        val v = table[key] ?: return fallback
        if (v is TomlString) return v.text
        return DriverError("'$key' must be a string")
    }

    fun list(key: String, fallback: String): DriverError!ArrayList<String> {
        val v = table[key]
        if (v != null) {
            if (v is TomlArray) return v.items
            return DriverError("'$key' must be an array of strings")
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
    return value.fields[field]
}

// kit.toml (`bundle == false`) or a bundle's META/module.toml (`bundle == true`).
fun parseManifest(src: String, filename: String, dir: String, bundle: Boolean): DriverError!Manifest {
    val doc = try parseToml(src, filename)
    val m = Manifest(dir, bundle)
    try fillManifest(m, doc) catch { else -> return DriverError("$filename: error: ${ex.message}") }
    return m
}

// Fills `m` from the document; the error says what is wrong with it.
private fun fillManifest(m: Manifest, doc: TomlDocument): DriverError!Unit {
    val bundle = m.fromBundle
    for (table in doc.keys) {
        if (table.isEmpty()) {
            if (!doc[table]!!.isEmpty()) return DriverError("keys must be inside a table such as [module]")
        } else if (table != "module" && table != "dependencies" && table != (if (bundle) "bundle" else "native")) {
            return DriverError("unknown table '[$table]'")
        }
    }
    val module = doc["module"] ?: return DriverError("missing table [module]")
    for (key in module.keys) {
        if (!knownKey(key, bundle)) return DriverError("unknown key '$key' in [module]")
    }
    val keys = ModuleTable(module)
    m.name = try keys.string("name", m.name)
    m.version = try keys.string("version", m.version)
    m.edition = try keys.string("edition", m.edition)
    val kindText = try keys.string("kind", m.kind.text)
    m.sources = try keys.list("sources", "src")
    m.tests = try keys.list("tests", "test")
    if (m.name.isEmpty()) return DriverError("[module] needs a 'name'")
    if (!validModuleName(m.name))
        return DriverError("invalid module name '${m.name}' (letters, digits, '_' and '-'; not 'std' or 'app')")
    if (kindText != "app" && kindText != "library")
        return DriverError("'kind' must be \"app\" or \"library\", not \"$kindText\"")
    m.kind = if (kindText == "app") ModuleKind.App else ModuleKind.Library
    if (bundle) {
        if (m.kind != ModuleKind.Library) return DriverError("a bundle must hold a library")
        val format = doc["bundle"]?.get("format")
        if (format !is TomlInteger) return DriverError("[bundle] needs an integer 'format'")
        if (format.text != stringOf(bundleFormat))
            return DriverError("bundle format ${format.text} is not supported (this kit reads format $bundleFormat)")
    }

    val nativeTable = doc["native"]
    if (nativeTable != null) {
        for (key in nativeTable.keys) {
            if (key != "static_libs") return DriverError("unknown key '$key' in [native]")
            if (m.kind != ModuleKind.App) return DriverError("[native] static_libs belongs in the root app manifest")
            val libs = nativeTable[key]
            if (libs !is TomlArray) return DriverError("[native] static_libs must be an array of strings")
            for (i in 0 until libs.items.size()) {
                val path = libs.items[i]
                if (path.startsWith("/") || !hasExtension(path, ".a"))
                    return DriverError("[native] static_libs requires relative static archive paths (.a), got '$path'")
                m.staticLibs.add(joinPath(m.dir, path))
            }
        }
    }

    val deps = doc["dependencies"] ?: return
    for (name in deps.keys) {
        if (bundle) {
            val version = onlyField(deps[name], "version")
                ?: return DriverError($"""dependency '$name' must be { version = "..." }""")
            m.bundleDeps.add((name, version))
        } else {
            val path = onlyField(deps[name], "path")
                ?: return DriverError($"""dependency '$name' must be { path = "..." } (only local paths are supported)""")
            m.deps.add((name, joinPath(m.dir, path)))
        }
    }
}
