// Bundled std, std/test, and std.kimg loader backed by the executable's Resources section.

import driver.*

import kit.collection.*

import kit.core.*

private var gResourcesLoaded: Boolean = false
private val gStdFiles: ArrayList<SourceFile> = ArrayList<SourceFile>()
private val gStdTestFiles: ArrayList<SourceFile> = ArrayList<SourceFile>()
private var gStdImage: ImgImage? = null
private val gTemplates: HashMap<String, ReadOnlyArray<UByte>> = HashMap<String, ReadOnlyArray<UByte>>()

private fun ensureBundledResources() {
    if (gResourcesLoaded) return
    gResourcesLoaded = true
    val entries = readSelfResources() ?: return
    for (r in entries) {
        // Check std/test before std/: both share the std/ prefix.
        if (r.name.startsWith("std/test/")) {
            gStdTestFiles.add(SourceFile(r.name, r.data, testModule, null))
        } else if (r.name.startsWith("std/")) {
            gStdFiles.add(SourceFile(r.name, r.data, "std", null))
        } else if (r.name.startsWith("templates/")) {
            gTemplates[r.name] = r.data
        } else if (r.name == "std.kimg") {
            val image = try? readImage(r.data)
            if (image != null) gStdImage = image
        }
    }
}

fun bundledStdFiles(): ArrayList<SourceFile> {
    ensureBundledResources()
    return gStdFiles
}

fun bundledStdTestFiles(): ArrayList<SourceFile> {
    ensureBundledResources()
    return gStdTestFiles
}

fun bundledStdImage(): ImgImage? {
    ensureBundledResources()
    return gStdImage
}

// The zipped project template of `kit new KIND`.
fun bundledTemplate(kind: String): ReadOnlyArray<UByte>? {
    ensureBundledResources()
    return gTemplates["templates/$kind.zip"]
}
