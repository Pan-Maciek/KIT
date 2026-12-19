package driver

import kit.core.*
import kit.test.*

private fun manifestOf(src: String, bundle: Boolean): Manifest =
    try parseManifest(src, "kit.toml", "proj", bundle) catch { else -> panic(ex.message) }

private fun manifestError(src: String, bundle: Boolean): String {
    try parseManifest(src, "kit.toml", "proj", bundle) catch { else -> return ex.message }
    panic("the manifest was accepted")
}

@Test
fun manifestDefaultsAndDependencies() {
    val src = """
        [module]
        name = "a"
        [dependencies]
        z = { path = "../z" }
        b = { path = "/b" }

        """
    val m = manifestOf(src, false)
    assertThat(m.name).isEqualTo("a")
    assertThat(m.version).isEqualTo("0.0.0")
    assertThat(m.kind).isEqualTo(ModuleKind.App)
    assertThat(joinToString(m.sources, ",")).isEqualTo("src")
    assertThat(joinToString(m.tests, ",")).isEqualTo("test")
    // Dependencies are in name order, with paths relative to the manifest.
    assertThat(m.deps.size()).isEqualTo(2)
    assertThat(m.deps[0].name).isEqualTo("b")
    assertThat(m.deps[0].value).isEqualTo("/b")
    assertThat(m.deps[1].value).isEqualTo("proj/../z")
}

@Test
fun manifestErrors() {
    assertThat(manifestError("name = \"a\"\n", false)).contains("keys must be inside a table")
    assertThat(manifestError("[other]\n", false)).contains("unknown table '[other]'")
    assertThat(manifestError("", false)).contains("missing table [module]")
    assertThat(manifestError("[module]\nauthor = \"a\"\n", false)).contains("unknown key 'author'")
    assertThat(manifestError("[module]\nname = 1\n", false)).contains("'name' must be a string")
    assertThat(manifestError("[module]\nsources = \"src\"\n", false)).contains("'sources' must be an array")
    assertThat(manifestError("[module]\n", false)).isEqualTo("kit.toml: error: [module] needs a 'name'")
    assertThat(manifestError("[module]\nname = \"std\"\n", false)).contains("invalid module name 'std'")
    assertThat(manifestError("[module]\nname = \"a\"\nkind = \"dll\"\n", false)).contains("not \"dll\"")
    assertThat(manifestError("[module]\nname = \"a\"\n[dependencies]\nb = \"1.0\"\n", false))
        .contains("""dependency 'b' must be { path = "..." }""")
}

@Test
fun bundleManifests() {
    val head = """
        [bundle]
        format = 2
        [module]
        name = "a"
        kind = "library"

        """
    val m = manifestOf(head + "[dependencies]\nb = { version = \"1.2\" }\n", true)
    assertThat(m.bundleDeps[0].name).isEqualTo("b")
    assertThat(m.bundleDeps[0].value).isEqualTo("1.2")
    assertThat(manifestError("[module]\nname = \"a\"\nkind = \"library\"\n", true)).contains("needs an integer 'format'")
    assertThat(manifestError("[bundle]\nformat = 1\n[module]\nname = \"a\"\nkind = \"library\"\n", true))
        .contains("bundle format 1 is not supported")
    assertThat(manifestError("[bundle]\nformat = 2\n[module]\nname = \"a\"\n", true)).contains("must hold a library")
    assertThat(manifestError(head + "sources = [\"src\"]\n", true)).contains("unknown key 'sources'")
}

@Test
fun manifestStaticLibraries() {
    val app = "[module]\nname = \"demo\"\n"
    val head = app + "[native]\nstatic_libs = "
    val libs = manifestOf(head + """["z.a", "../lib/a b.a", "z.a"]""", false).staticLibs
    assertThat(joinToString(libs, ",")).isEqualTo("proj/z.a,proj/../lib/a b.a,proj/z.a")
    assertThat(manifestOf(app, false).staticLibs.size()).isEqualTo(0)
    assertThat(manifestOf(head + "[]", false).staticLibs.size()).isEqualTo(0)
    assertThat(manifestError(head + "\"a.a\"", false)).contains("array of strings")
    assertThat(manifestError(head + "[\"a.so\"]", false)).contains("static archive")
    assertThat(manifestError(head + "[\"/a.a\"]", false)).contains("relative")
    assertThat(manifestError(app + "[native]\nlibs = []", false)).contains("unknown key 'libs'")
    assertThat(manifestError(app + "kind = \"library\"\n[native]\nstatic_libs = [\"a.a\"]", false))
        .contains("root app")
    assertThat(manifestError(head + "[]", true)).contains("unknown table '[native]'")
}
