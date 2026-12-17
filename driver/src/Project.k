package driver

import kit.collection.*
import kit.core.*
import kit.io.*

// kit.toml projects (docs/design/modules.md §3): reading manifests, following local
// `path` dependencies, collecting each module's sources, and `.klib` bundles
// (§4).
//
// Part of kitc, which compiles what is loaded here (compiler/entry/ProjectBuild.k).
// A module's compiled part is only carried around as the bytes of its image.

// `module` is the name of the module the file belongs to. `bundleName` is the
// entry the file gets in a bundle of the project, if it is one of the root
// module's (non-test) sources.
class SourceFile(
    val filename: String,
    val source: ReadOnlyArray<UByte>,
    val module: String,
    val bundleName: String?
)

// A module that sees itself, std and the modules in `deps`.
class ModuleSpec(val name: String, val deps: ArrayList<String>)

class Project(
    val root: Manifest,
    val modules: ArrayList<Manifest>,  // dependencies first, the root last
    val specs: ArrayList<ModuleSpec>,  // parallel to `modules`
    val files: ArrayList<SourceFile>
)

// The name of the assertion library's module.
val testModule = "std-test"

private val metaEntry = "META/module.toml"
private val imageEntry = "module.kimg"

fun readManifest(dir: String): DriverError!Manifest {
    val file = joinPath(dir, "kit.toml")
    val src = try readFileText(file) catch { else -> return DriverError("error: cannot read '$file'") }
    return try parseManifest(src, file, dir, false)
}

// --- bundles ------------------------------------------------------------------------

// Whether `path` is a `.klib` file.
fun isBundlePath(path: String): Boolean = hasExtension(path, ".klib") && isFile(path)

// A `.klib` bundle's bytes as a dependency; `path` names it in messages.
fun parseBundle(bytes: ReadOnlyArray<UByte>, path: String): DriverError!Manifest {
    val entries = try readZip(bytes) catch { else -> return DriverError("$path: error: ${ex.message}") }
    return try bundleOf(entries, path)
}

private fun findEntry(entries: List<ZipEntry>, name: String): ZipEntry? {
    for (i in 0 until entries.size()) {
        if (entries[i].name == name) return entries[i]
    }
    return null
}

private fun bundleOf(entries: List<ZipEntry>, path: String): DriverError!Manifest {
    val meta = findEntry(entries, metaEntry) ?: return DriverError("$path: error: missing $metaEntry")
    val text = try stringFromBytes(meta.data, meta.data.size)
        catch { else -> return DriverError("$path: error: $metaEntry is not valid UTF-8") }
    val m = try parseManifest(text, "$path!/$metaEntry", path, true)
    val image = findEntry(entries, imageEntry) ?: return DriverError("$path: error: missing $imageEntry")
    m.prebuilt = copyOfRange(image.data, 0, image.data.size)
    for (i in 0 until entries.size()) {
        val e = entries[i]
        if (e.name.startsWith("src/") && e.name.endsWith(".k"))
            m.bundleSources.add(SourceFile("$path!/${e.name}", e.data, m.name, null))
    }
    return m
}

fun readBundle(path: String): DriverError!Manifest {
    val bytes = try readFileBytes(path) catch { else -> return DriverError("error: cannot read '$path'") }
    return try parseBundle(bytes, path)
}

private fun tomlString(s: String): String {
    val out = StringBuilder()
    out.append('"')
    for (i in 0 until s.length) {
        val c = s.byteAt(i).toInt()
        if (c == '"'.code || c == '\\'.code) out.append('\\')
        out.appendByte(s.byteAt(i))
    }
    out.append('"')
    return out.toString()
}

private fun bundleMeta(project: Project): String {
    val m = project.root
    val meta = StringBuilder()
    meta.append($"""
        [bundle]
        format = $bundleFormat

        [module]
        name = ${tomlString(m.name)}
        version = ${tomlString(m.version)}

        """)
    if (!m.edition.isEmpty()) meta.append("edition = ${tomlString(m.edition)}\n")
    meta.append("kind = ${tomlString(m.kind.text)}\n")
    var header = false
    for (dep in m.deps) {
        for (d in project.modules) {
            if (d.name != dep.name) continue
            if (!header) meta.append("\n[dependencies]\n")
            header = true
            meta.append("${dep.name} = { version = ${tomlString(d.version)} }\n")
        }
    }
    return meta.toString()
}

// The `.klib` bytes for the project's root module, given the image of its part.
fun writeBundle(project: Project, partImage: ReadOnlyArray<UByte>): ImmutableArray<UByte> {
    val entries = ArrayList<ZipEntry>()
    entries.add(ZipEntry(metaEntry, bundleMeta(project).toByteArray()))
    entries.add(ZipEntry(imageEntry, partImage))
    for (f in project.files) {
        val name = f.bundleName
        if (name != null) entries.add(ZipEntry(name, f.source))
    }
    return writeZip(entries)
}

// --- projects -----------------------------------------------------------------------

// Whether `path` names a project: a directory with a kit.toml, or a kit.toml file.
fun isProjectPath(path: String): Boolean {
    if (fileName(path) == "kit.toml") return isFile(path)
    return isDirectory(path) && isFile(joinPath(path, "kit.toml"))
}

// Adds the .k files in `dir` to `out`, descending into subdirectories (except those
// `skipsSourceDirectory` names) when `recurse`.
fun collectKitFiles(dir: String, recurse: Boolean, out: ArrayList<String>): DriverError!Unit {
    val entries = try listDirectory(dir) catch {
        else -> return DriverError("cannot list '$dir'")
    }
    for (e in entries) {
        val path = joinPath(dir, e.name)
        if (e.isDirectory) {
            if (recurse && !skipsSourceDirectory(e.name)) try collectKitFiles(path, recurse, out)
        } else if (e.isFile && hasExtension(e.name, ".k")) {
            out.add(path)
        }
    }
}

private fun dependencyNames(m: Manifest): ArrayList<String> {
    val names = ArrayList<String>()
    for (d in m.deps) names.add(d.name)
    for (d in m.bundleDeps) names.add(d.name)
    return names
}

private fun cycleError(stack: ArrayList<String>, name: String): DriverError {
    val cycle = StringBuilder()
    for (i in stack.indexOf(name) until stack.size()) cycle.append("${stack[i]} -> ")
    return DriverError("error: module dependency cycle: ${cycle.toString()}$name")
}

// Walks the dependency graph; the first problem ends the walk.
private class Loader {
    val loaded = ArrayList<Manifest>()                // dependencies before dependents
    private val dirOf = HashMap<String, String>()     // module name -> canonical dir (or bundle file)
    private val byName = HashMap<String, Manifest>()
    private val stack = ArrayList<String>()
    val ordered = ArrayList<Manifest>()
    private val done = HashSet<String>()

    // Reads the module at `dir` and what its manifest points to.
    // `expectedName`: the name of the dependency that points there.
    fun visit(dir: String, expectedName: String?): DriverError!Unit {
        val m = if (expectedName != null && isBundlePath(dir)) try readBundle(dir) else try readManifest(dir)
        try add(m, dir, expectedName)
    }

    private fun add(m: Manifest, dir: String, expectedName: String?): DriverError!Unit {
        val canonical = try? canonicalPath(dir) ?: dir
        if (expectedName != null && m.name != expectedName)
            return DriverError(
                "error: dependency '$expectedName' points to '$dir', whose module is named '${m.name}' " +
                    "(dependencies cannot be renamed)"
            )
        if (m.name in stack) return cycleError(stack, m.name)
        val known = dirOf[m.name]
        if (known != null) {
            if (known == canonical) return  // already loaded
            return DriverError("error: two different modules are named '${m.name}': '$known' and '$canonical'")
        }
        stack.add(m.name)
        for (dep in m.deps) try visit(dep.value, dep.name)
        stack.pop()
        dirOf[m.name] = canonical
        byName[m.name] = m
        loaded.add(m)
    }

    // A bundle names its dependencies only; another module of the project must
    // provide each.
    fun checkBundleDependencies(): DriverError!Unit {
        for (m in loaded) {
            for (dep in m.bundleDeps) {
                if (dep.name !in byName)
                    return DriverError(
                        "error: bundle '${m.dir}' needs module '${dep.name}' (version ${dep.value}), which is not " +
                            "part of this project; add it to [dependencies]"
                    )
            }
        }
    }

    // Fills `ordered`: dependencies first. Only now can bundles close a cycle.
    fun order(m: Manifest): DriverError!Unit {
        if (m.name in done) return
        if (m.name in stack) return cycleError(stack, m.name)
        stack.add(m.name)
        for (name in dependencyNames(m)) try order(byName[name]!!)
        stack.pop()
        done.add(m.name)
        ordered.add(m)
    }
}

// Adds every `.k` file under `dir`, in path order (component by component).
// `prefix` is the path of `dir` inside the source directory.
private fun collectSources(
    dir: String,
    prefix: String,
    module: String,
    inBundle: Boolean,
    out: ArrayList<SourceFile>
): DriverError!Unit {
    val entries = try listDirectory(dir) catch { else -> return DriverError("error: cannot list '$dir'") }
    for (i in 0 until entries.size()) {
        val e = entries[i]
        val path = joinPath(dir, e.name)
        if (e.isDirectory) {
            try collectSources(path, "$prefix${e.name}/", module, inBundle, out)
        } else if (e.isFile && hasExtension(e.name, ".k")) {
            val source = try readFileBytes(path) catch { else -> return DriverError("error: cannot read '$path'") }
            val bundleName: String? = if (inBundle) "src/$prefix${e.name}" else null
            out.add(SourceFile(path, source, module, bundleName))
        }
    }
}

// The sources of one module that is not a bundle.
private fun moduleSources(
    m: Manifest,
    isRoot: Boolean,
    withTests: Boolean,
    out: ArrayList<SourceFile>
): DriverError!Unit {
    for (sourceDir in m.sources) {
        val dir = joinPath(m.dir, sourceDir)
        if (!isDirectory(dir)) return DriverError("error: module '${m.name}': source directory '$dir' does not exist")
        try collectSources(dir, "", m.name, isRoot, out)
    }
    if (!withTests) return
    for (testDir in m.tests) {
        val dir = joinPath(m.dir, testDir)
        if (!isDirectory(dir)) continue  // a module without tests
        try collectSources(dir, "", m.name, false, out)
    }
}

// Loads the project at `path` and every module it depends on (transitively).
// `testLibrary`: given for a test build, which compiles the root module's test
// directories into it, with these files as the module `testModule`.
fun loadProject(path: String, testLibrary: ArrayList<SourceFile>?): DriverError!Project {
    var rootDir = if (fileName(path) == "kit.toml") parentPath(path) else path
    if (rootDir.isEmpty()) rootDir = "."

    val loader = Loader()
    try loader.visit(rootDir, null)
    try loader.checkBundleDependencies()
    try loader.order(loader.loaded.last())

    val modules = loader.ordered
    val specs = ArrayList<ModuleSpec>()
    val files = ArrayList<SourceFile>()
    for (i in 0 until modules.size()) {
        val m = modules[i]
        specs.add(ModuleSpec(m.name, dependencyNames(m)))
        if (m.fromBundle) {
            files.addAll(m.bundleSources)
            continue
        }
        val isRoot = i + 1 == modules.size()
        try moduleSources(m, isRoot, testLibrary != null && isRoot, files)
    }
    val root = modules.last()
    if (testLibrary != null) {
        // Only the root module sees the assertion library.
        specs.last().deps.add(testModule)
        val library = Manifest("", false)
        library.name = testModule
        modules.addAt(0, library)
        specs.addAt(0, ModuleSpec(testModule, ArrayList<String>()))
        val withLibrary = ArrayList<SourceFile>()
        withLibrary.addAll(testLibrary)
        withLibrary.addAll(files)
        return Project(root, modules, specs, withLibrary)
    }
    return Project(root, modules, specs, files)
}
