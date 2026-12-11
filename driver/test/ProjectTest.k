package driver

// These read the projects in tests/data/projects, so they run from the
// repository root (as CTest does).

private val projects = "tests/data/projects"

private fun load(path: String, testLibrary: ArrayList<SourceFile>?): Project {
    val r = loadProject(path, testLibrary)
    return when (r) {
        is Ok<Project> -> r.value
        is Fail<Project> -> panic(r.message)
    }
}

private fun loadError(path: String): String {
    val r = loadProject(path, null)
    return when (r) {
        is Ok<Project> -> panic("the project was loaded")
        is Fail<Project> -> r.message
    }
}

private fun moduleNames(p: Project): String = joinToString(p.modules.map { it.name }, " ")

private fun fileNames(p: Project): String = joinToString(p.files.map { it.filename }, " ")

@Test
fun textPaths() {
    assertThat(joinPath("a", "b")).isEqualTo("a/b")
    assertThat(joinPath("a/", "b")).isEqualTo("a/b")
    assertThat(joinPath("", "b")).isEqualTo("b")
    assertThat(joinPath("a", "/b")).isEqualTo("/b")
    assertThat(fileName("a/b/kit.toml")).isEqualTo("kit.toml")
    assertThat(parentPath("a/b/kit.toml")).isEqualTo("a/b")
    assertThat(parentPath("kit.toml")).isEqualTo("")
    assertThat(parentPath("/kit.toml")).isEqualTo("/")
    assertThat(hasExtension("a/x.k", ".k")).isTrue()
    assertThat(hasExtension("a/.k", ".k")).isFalse()
}

@Test
fun projectPaths() {
    assertThat(isProjectPath("$projects/app")).isTrue()
    assertThat(isProjectPath("$projects/app/kit.toml")).isTrue()
    assertThat(isProjectPath(projects)).isFalse()
    assertThat(isProjectPath("$projects/none")).isFalse()
}

@Test
fun dependenciesComeFirst() {
    val p = load("$projects/app/kit.toml", null)
    assertThat(p.root.name).isEqualTo("demo-app")
    assertThat(moduleNames(p)).isEqualTo("metrics-core metrics-prometheus demo-app")
    assertThat(p.specs.size()).isEqualTo(3)
    assertThat(joinToString(p.specs[2].deps, " ")).isEqualTo("metrics-core metrics-prometheus")
    for (f in p.files) assertThat(f.filename).endsWith(".k")
    // Only the root's sources go into a bundle of it.
    for (f in p.files) assertThat(f.bundleName != null).isEqualTo(f.module == "demo-app")
}

@Test
fun testBuilds() {
    val library = ArrayList<SourceFile>()
    library.add(SourceFile("Assert.k", Array<UByte>(0), testModule, null))
    val p = load("$projects/metrics-core", library)
    assertThat(moduleNames(p)).isEqualTo("std-test metrics-core")
    assertThat(joinToString(p.specs[1].deps, " ")).isEqualTo("std-test")
    assertThat(p.files[0].filename).isEqualTo("Assert.k")
    assertThat(p.files.size()).isGreaterThan(load("$projects/metrics-core", null).files.size() + 1)
    assertThat(fileNames(p)).contains("metrics-core/test/")
}

@Test
fun projectErrors() {
    assertThat(loadError("$projects/bad-cycle-a")).isEqualTo("error: module dependency cycle: cycle-a -> cycle-b -> cycle-a")
    assertThat(loadError("$projects/bad-rename")).contains("dependencies cannot be renamed")
    assertThat(loadError("$projects/none")).isEqualTo("error: cannot read '$projects/none/kit.toml'")
}

@Test
fun bundleRoundTrip() {
    val p = load("$projects/metrics-prometheus", null)
    val image = "not really an image".toByteArray()
    val bytes = writeBundle(p, image)
    val r = parseBundle(bytes, "x.klib")
    val m = when (r) {
        is Ok<Manifest> -> r.value
        is Fail<Manifest> -> panic(r.message)
    }
    assertThat(m.name).isEqualTo("metrics-prometheus")
    assertThat(m.fromBundle).isTrue()
    assertThat(m.bundleDeps[0].name).isEqualTo("metrics-core")
    assertThat(m.prebuilt!!.size).isEqualTo(image.size)
    assertThat(m.bundleSources.size() > 0).isTrue()
    assertThat(m.bundleSources[0].filename).startsWith("x.klib!/src/")
}

@Test
fun brokenBundles() {
    val r = parseBundle("junk".toByteArray(), "x.klib")
    assertThat((r as Fail<Manifest>).message).startsWith("x.klib: error: not a valid zip archive")
    val empty = parseBundle(writeZip(ArrayList<ZipEntry>()), "x.klib")
    assertThat((empty as Fail<Manifest>).message).isEqualTo("x.klib: error: missing META/module.toml")
}
