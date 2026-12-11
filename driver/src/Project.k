package driver

// kit.toml projects (docs/modules.md §3): reading manifests, following local
// `path` dependencies, collecting each module's sources, and `.klib` bundles
// (§4).
//
// Part of kitc, which compiles what is loaded here (compiler/ProjectBuild.k).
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

fun readManifest(dir: String): Outcome<Manifest> {
    val file = joinPath(dir, "kit.toml")
    val src = readFileText(file) ?: return Fail<Manifest>("error: cannot read '$file'")
    return parseManifest(src, file, dir, false)
}

// --- bundles ------------------------------------------------------------------------

// Whether `path` is a `.klib` file.
fun isBundlePath(path: String): Boolean = hasExtension(path, ".klib") && isFile(path)

// A `.klib` bundle's bytes as a dependency; `path` names it in messages.
fun parseBundle(bytes: ReadOnlyArray<UByte>, path: String): Outcome<Manifest> {
    val zip = readZip(bytes)
    return when (zip) {
        is Fail<List<ZipEntry>> -> Fail<Manifest>("$path: error: ${zip.message}")
        is Ok<List<ZipEntry>> -> bundleOf(zip.value, path)
    }
}

private fun findEntry(entries: List<ZipEntry>, name: String): ZipEntry? {
    for (i in 0 until entries.size()) {
        if (entries.get(i).name == name) return entries.get(i)
    }
    return null
}

private fun bundleOf(entries: List<ZipEntry>, path: String): Outcome<Manifest> {
    val meta = findEntry(entries, metaEntry) ?: return Fail<Manifest>("$path: error: missing $metaEntry")
    val text = stringFromBytes(meta.data, meta.data.size)
        ?: return Fail<Manifest>("$path: error: $metaEntry is not valid UTF-8")
    val parsed = parseManifest(text, "$path!/$metaEntry", path, true)
    if (parsed !is Ok<Manifest>) return parsed
    val m = parsed.value
    val image = findEntry(entries, imageEntry) ?: return Fail<Manifest>("$path: error: missing $imageEntry")
    m.prebuilt = copyOfRange(image.data, 0, image.data.size)
    for (i in 0 until entries.size()) {
        val e = entries.get(i)
        if (e.name.startsWith("src/") && e.name.endsWith(".k"))
            m.bundleSources.add(SourceFile("$path!/${e.name}", e.data, m.name, null))
    }
    return parsed
}

fun readBundle(path: String): Outcome<Manifest> {
    val bytes = readFileBytes(path) ?: return Fail<Manifest>("error: cannot read '$path'")
    return parseBundle(bytes, path)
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
    meta.append("[bundle]\nformat = $bundleFormat\n\n[module]\n")
    meta.append("name = ${tomlString(m.name)}\nversion = ${tomlString(m.version)}\n")
    if (!m.edition.isEmpty()) meta.append("edition = ${tomlString(m.edition)}\n")
    meta.append("kind = ${tomlString(m.kind)}\n")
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

private fun dependencyNames(m: Manifest): ArrayList<String> {
    val names = ArrayList<String>()
    for (d in m.deps) names.add(d.name)
    for (d in m.bundleDeps) names.add(d.name)
    return names
}

private fun cycleError(stack: ArrayList<String>, name: String): String {
    val cycle = StringBuilder()
    for (i in stack.indexOf(name) until stack.size()) cycle.append("${stack[i]} -> ")
    return "error: module dependency cycle: ${cycle.toString()}$name"
}

// Walks the dependency graph. The methods return an error message, or null.
private class Loader {
    val loaded = ArrayList<Manifest>()                // dependencies before dependents
    private val dirOf = HashMap<String, String>()     // module name -> canonical dir (or bundle file)
    private val byName = HashMap<String, Manifest>()
    private val stack = ArrayList<String>()
    val ordered = ArrayList<Manifest>()
    private val done = HashSet<String>()

    // Reads the module at `dir` and what its manifest points to.
    // `expectedName`: the name of the dependency that points there.
    fun visit(dir: String, expectedName: String?): String? {
        val read = if (expectedName != null && isBundlePath(dir)) readBundle(dir) else readManifest(dir)
        return when (read) {
            is Fail<Manifest> -> read.message
            is Ok<Manifest> -> add(read.value, dir, expectedName)
        }
    }

    private fun add(m: Manifest, dir: String, expectedName: String?): String? {
        val canonical = canonicalPath(dir) ?: dir
        if (expectedName != null && m.name != expectedName)
            return "error: dependency '$expectedName' points to '$dir', whose module is named '${m.name}' " +
                "(dependencies cannot be renamed)"
        if (stack.contains(m.name)) return cycleError(stack, m.name)
        val known = dirOf.get(m.name)
        if (known != null) {
            if (known == canonical) return null  // already loaded
            return "error: two different modules are named '${m.name}': '$known' and '$canonical'"
        }
        stack.add(m.name)
        for (dep in m.deps) {
            val error = visit(dep.value, dep.name)
            if (error != null) return error
        }
        stack.pop()
        dirOf[m.name] = canonical
        byName[m.name] = m
        loaded.add(m)
        return null
    }

    // A bundle names its dependencies only; another module of the project must
    // provide each.
    fun checkBundleDependencies(): String? {
        for (m in loaded) {
            for (dep in m.bundleDeps) {
                if (!byName.containsKey(dep.name))
                    return "error: bundle '${m.dir}' needs module '${dep.name}' (version ${dep.value}), which is not " +
                        "part of this project; add it to [dependencies]"
            }
        }
        return null
    }

    // Fills `ordered`: dependencies first. Only now can bundles close a cycle.
    fun order(m: Manifest): String? {
        if (done.contains(m.name)) return null
        if (stack.contains(m.name)) return cycleError(stack, m.name)
        stack.add(m.name)
        for (name in dependencyNames(m)) {
            val error = order(byName.get(name)!!)
            if (error != null) return error
        }
        stack.pop()
        done.add(m.name)
        ordered.add(m)
        return null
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
): String? {
    val entries = listDirectory(dir) ?: return "error: cannot list '$dir'"
    for (i in 0 until entries.size()) {
        val e = entries.get(i)
        val path = joinPath(dir, e.name)
        if (e.isDirectory) {
            val error = collectSources(path, "$prefix${e.name}/", module, inBundle, out)
            if (error != null) return error
        } else if (e.isFile && hasExtension(e.name, ".k")) {
            val source = readFileBytes(path) ?: return "error: cannot read '$path'"
            val bundleName: String? = if (inBundle) "src/$prefix${e.name}" else null
            out.add(SourceFile(path, source, module, bundleName))
        }
    }
    return null
}

// The sources of one module that is not a bundle.
private fun moduleSources(m: Manifest, isRoot: Boolean, withTests: Boolean, out: ArrayList<SourceFile>): String? {
    for (sourceDir in m.sources) {
        val dir = joinPath(m.dir, sourceDir)
        if (!isDirectory(dir)) return "error: module '${m.name}': source directory '$dir' does not exist"
        val error = collectSources(dir, "", m.name, isRoot, out)
        if (error != null) return error
    }
    if (!withTests) return null
    for (testDir in m.tests) {
        val dir = joinPath(m.dir, testDir)
        if (!isDirectory(dir)) continue  // a module without tests
        val error = collectSources(dir, "", m.name, false, out)
        if (error != null) return error
    }
    return null
}

// Loads the project at `path` and every module it depends on (transitively).
// `testLibrary`: given for a test build, which compiles the root module's test
// directories into it, with these files as the module `testModule`.
fun loadProject(path: String, testLibrary: ArrayList<SourceFile>?): Outcome<Project> {
    var rootDir = if (fileName(path) == "kit.toml") parentPath(path) else path
    if (rootDir.isEmpty()) rootDir = "."

    val loader = Loader()
    var error = loader.visit(rootDir, null)
    if (error == null) error = loader.checkBundleDependencies()
    if (error == null) error = loader.order(loader.loaded.last())
    if (error != null) return Fail<Project>(error)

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
        val failed = moduleSources(m, isRoot, testLibrary != null && isRoot, files)
        if (failed != null) return Fail<Project>(failed)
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
        return Ok<Project>(Project(root, modules, specs, withLibrary))
    }
    return Ok<Project>(Project(root, modules, specs, files))
}
