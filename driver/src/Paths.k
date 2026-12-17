package driver

import kit.core.*

// '/'-separated paths, as text: nothing here touches the file system.

// `path` relative to `dir`, unless it is absolute.
fun joinPath(dir: String, path: String): String {
    if (path.startsWith("/") || dir.isEmpty()) return path
    return if (dir.endsWith("/")) dir + path else "$dir/$path"
}

private fun lastSlash(path: String): Int {
    var i = path.length - 1
    while (i >= 0 && path.byteAt(i).toInt() != '/'.code) i--
    return i
}

// What follows the last '/'.
fun fileName(path: String): String = path.substring(lastSlash(path) + 1)

// What precedes the last '/' ("" if there is none).
fun parentPath(path: String): String {
    val slash = lastSlash(path)
    if (slash < 0) return ""
    return if (slash == 0) "/" else path.substring(0, slash)
}

// Whether a directory walk for source files skips the directory `name`: hidden directories,
// build outputs and package caches.
fun skipsSourceDirectory(name: String): Boolean =
    name == "stage" || name == "target" || name == "node_modules" ||
        name.startsWith(".") || name.startsWith("build")

// Whether the file name ends in `extension` (".k") after at least one byte.
fun hasExtension(path: String, extension: String): Boolean {
    val name = fileName(path)
    return name.length > extension.length && name.endsWith(extension)
}
