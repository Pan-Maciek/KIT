// Bundled std, std-test, and std.kimg loader backed by the executable's Resources section.

import driver.*

private var gResourcesLoaded: Boolean = false
private val gStdFiles: ArrayList<SourceFile> = ArrayList<SourceFile>()
private val gStdTestFiles: ArrayList<SourceFile> = ArrayList<SourceFile>()
private var gStdImage: ImgImage? = null

private fun ensureBundledResources() {
    if (gResourcesLoaded) return
    gResourcesLoaded = true
    val entries = readSelfResources() ?: return
    for (r in entries) {
        if (r.name.startsWith("std/")) {
            gStdFiles.add(SourceFile(r.name, r.data, "std", null))
        } else if (r.name.startsWith("std-test/")) {
            gStdTestFiles.add(SourceFile(r.name, r.data, testModule, null))
        } else if (r.name == "std.kimg") {
            val res = readImage(r.data)
            if (res.image != null) gStdImage = res.image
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
