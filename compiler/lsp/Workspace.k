import driver.*

import kit.collection.*
import kit.io.*
import kit.json.*

import kit.core.*

class OpenDoc(
    val uri: String, val path: String, val canonicalOrKey: String, val version: Int,
    val text: String
)

fun findProjectRoot(filePath: String): String? {
    var dir = parentPath(try? canonicalPath(filePath) ?: filePath)
    while (!dir.isEmpty()) {
        if (isProjectPath(dir)) return dir
        val parent = parentPath(dir)
        if (parent == dir) break
        dir = parent
    }
    return null
}

class WorkspaceSnapshot(
    val program: Program, val diags: Diagnostics, val index: AnalysisIndex,
    val fileUris: ArrayList<String>, val uriToFileId: HashMap<String, Int>,
    val openUris: ArrayList<String>, val firstUserFile: Int
)

private class SnapshotBuilder {
    val program = Program()
    val diags = Diagnostics()
    val fileUris = ArrayList<String>()
    val uriToFileId = HashMap<String, Int>()
    val openUris = ArrayList<String>()

    // Like addSource, retaining the trivia used for documentation on hover.
    fun add(path: String, bytes: ReadOnlyArray<UByte>, module: Int, uri: String) {
        val fileId = addProgramSource(program, diags, path, bytes, module, true)
        fileUris.add(uri)
        if (!uri.isEmpty()) uriToFileId[uri] = fileId
    }

    fun bundled(files: ArrayList<SourceFile>, module: Int) {
        for (f in files) {
            val uri = if (isFile(f.filename)) filePathToUri(f.filename) else ""
            add(f.filename, f.source, module, uri)
        }
    }

    fun overlay(doc: OpenDoc, module: Int) {
        add(doc.path, doc.text.toByteArray(), module, doc.uri)
        openUris.add(doc.uri)
    }
}

internal fun lspRootPath(params: JsonObject): String? {
    val root = uriToFilePath(params.getString("rootUri") ?: "") ?: params.getString("rootPath")
    if (root != null && !root.isEmpty()) return root
    val folders = params.getArray("workspaceFolders") ?: return null
    if (folders.size() == 0) return null
    return uriToFilePath(folders[0].asObject()?.getString("uri") ?: "")
}

class LspWorkspace {
    var rootPath: String? = null
    private var scannedRoot = false
    val openDocs = HashMap<String, OpenDoc>()
    private val snapshots = HashMap<String, WorkspaceSnapshot>()

    // Returns false when the text is the one already analyzed (a save right after an edit), in
    // which case no snapshot is dropped.
    fun update(uri: String, version: Int, text: String): Boolean {
        val path = uriToFilePath(uri)
        val key = if (path == null) uri else try? canonicalPath(path) ?: path
        val previous = openDocs[uri]
        openDocs[uri] = OpenDoc(uri, path ?: uri, key, version, text)
        if (previous != null && previous.text == text) return false
        invalidateDocument(uri)
        return true
    }

    fun close(uri: String) {
        if (openDocs.remove(uri) == null) return
        invalidateDocument(uri)
    }

    // A file changed on disk. A manifest may change the dependencies of any project.
    fun fileChanged(uri: String) {
        if (uri.endsWith("/kit.toml")) invalidate() else invalidateDocument(uri)
    }

    fun invalidate() {
        snapshots.clear()
        scannedRoot = false
    }

    // A document only affects the snapshots that contain it, plus its own project, which may not
    // list a new file yet. Other projects keep their analysis.
    private fun invalidateDocument(uri: String) {
        scannedRoot = false
        snapshots.remove("")
        val path = uriToFilePath(uri)
        val root = if (path == null) null else findProjectRoot(path)
        if (root != null) snapshots.remove(root)
        snapshots.remove(uri)
        for (key in snapshots.keys()) {
            val s = snapshots[key] ?: continue
            if (uri in s.uriToFileId) snapshots.remove(key)
        }
    }

    internal fun symbolSnapshots(): List<WorkspaceSnapshot> {
        for (uri in openDocs.keys()) snapshot(uri)
        val root = rootPath
        if (!scannedRoot && root != null) {
            scannedRoot = true
            val loose = ArrayList<String>()
            discover(root, loose, HashSet<String>())
            if (!loose.isEmpty()) buildSnapshot("", null, loose)
        }
        return snapshots.values()
    }

    // Stop at manifests so the driver controls source directories and dependencies.
    private fun discover(dir: String, loose: ArrayList<String>, seen: HashSet<String>) {
        val path = try? canonicalPath(dir) ?: return
        if (!seen.add(path)) return
        if (isProjectPath(path)) {
            if (path in snapshots || buildSnapshot("", path, ArrayList<String>()) != null) return
            // A broken manifest can still contain searchable source files.
        }
        val entries = try? listDirectory(path) ?: return
        for (entry in entries) {
            val child = joinPath(path, entry.name)
            if (entry.isDirectory) {
                if (!skipsSourceDirectory(entry.name)) discover(child, loose, seen)
            } else if (entry.isFile && hasExtension(child, ".k") && filePathToUri(child) !in openDocs)
                loose.add(child)
        }
    }

    // One snapshot per project or scratch document. A dependency can also be
    // open in its own project, so every rebuild consults all open overlays.
    fun snapshot(uri: String): WorkspaceSnapshot? {
        val path = uriToFilePath(uri)
        val root = if (path == null) null else findProjectRoot(path)
        val key = root ?: uri
        val cached = snapshots[key] ?: snapshots[uri]
        if (cached != null && uri in cached.uriToFileId) return cached
        return buildSnapshot(uri, root, ArrayList<String>())
    }

    // An empty URI requests workspace analysis without a specific document.
    private fun buildSnapshot(
        uri: String, root: String?, loose: ArrayList<String>
    ): WorkspaceSnapshot? {
        val path = uriToFilePath(uri)
        val requestedPath = if (path == null) null else try? canonicalPath(path) ?: path
        val project = if (root == null) null else try? loadProject(root, bundledStdTestFiles())
        if (uri.isEmpty() && root != null && project == null) return null
        val b = SnapshotBuilder()
        b.program.externalModule = b.program.addModule("std", false)
        val std = bundledStdFiles()
        b.bundled(std, 0)
        b.program.numStdlibFiles = std.size()
        val testId = b.program.addModule(testModule, true)
        b.bundled(bundledStdTestFiles(), testId)
        val firstUser = b.fileUris.size()
        val docs = openDocs.values()
        var mainModule = -1
        if (project != null) {
            for (spec in project.specs) {
                if (spec.name == testModule) continue
                val id = b.program.addModule(spec.name, true)
                b.program.moduleDeps[id].addAll(spec.deps)
            }
            mainModule = b.program.moduleIndex(project.root.name)!!
            val byPath = HashMap<String, OpenDoc>()
            for (i in 0 until docs.size()) byPath[docs[i].canonicalOrKey] = docs[i]
            for (f in project.files) {
                if (f.module == testModule) continue
                val module = b.program.moduleIndex(f.module)!!
                val canonical = try? canonicalPath(f.filename) ?: f.filename
                val doc = byPath[canonical]
                if (doc != null) b.overlay(doc, module)
                else {
                    val target =
                        if (canonical == requestedPath) uri
                        else if (isFile(canonical)) filePathToUri(canonical)
                        else ""
                    b.add(f.filename, f.source, module, target)
                }
            }
            // New files may not yet exist in the driver's directory listing.
            for (i in 0 until docs.size()) {
                val doc = docs[i]
                if (doc.uri !in b.uriToFileId && doc.path.startsWith("/") &&
                    findProjectRoot(doc.path) == root) b.overlay(doc, mainModule)
            }
        } else {
            mainModule = b.program.addModule("app", false)
            for (file in loose) {
                val bytes = try? readFileBytes(file) ?: continue
                b.add(file, bytes, mainModule, filePathToUri(file))
            }
        }
        if (!uri.isEmpty() && uri !in b.uriToFileId) {
            val doc = openDocs[uri]
            if (doc != null) b.overlay(doc, mainModule)
            else {
                val disk = path ?: return null
                val bytes = try? readFileBytes(disk) ?: return null
                b.add(disk, bytes, mainModule, uri)
            }
        }
        val index = analyzeProgram(b.program, b.diags)
        val result = WorkspaceSnapshot(
            b.program, b.diags, index, b.fileUris, b.uriToFileId, b.openUris, firstUser
        )
        val key = if (project == null) uri else root ?: uri
        snapshots[key] = result
        return result
    }
}
