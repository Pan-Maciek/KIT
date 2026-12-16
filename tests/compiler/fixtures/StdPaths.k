// Test VMs have no bundled resources. Walk the same package tree as the build.
import kit.collection.*
import kit.core.*
import kit.io.*

fun testStdPaths(dir: String): List<String> {
    val paths = ArrayList<String>()
    val entries = try listDirectory(dir) catch { else -> panic("cannot list $dir") }
    for (entry in entries) {
        val path = "$dir/${entry.name}"
        if (entry.isDirectory) paths.addAll(testStdPaths(path))
        else if (entry.isFile && entry.name.endsWith(".k")) paths.add(path)
    }
    return paths
}
