package driver

import kit.core.*
import kit.test.*

private fun documentOf(src: String): TomlDocument = try parseToml(src, "kit.toml") catch { else -> panic(ex.message) }

private fun tomlError(src: String): String {
    try parseToml(src, "kit.toml") catch { else -> return ex.message }
    panic("the document was accepted")
}

@Test
fun tomlSubset() {
    val doc = documentOf("""
        # comment
        [module]
        name = "a-b" # trailing
        version = "1.0"
        sources = ["src", "gen"]
        n = 42
        flag = true

        [dependencies]
        core = { path = "../core" }
        "quoted key" = "x\ty"
        escaped = "a\"b\\c\nd"

        """)
    val module = doc["module"]!!
    assertThat((module["name"] as TomlString).text).isEqualTo("a-b")
    val sources = (module["sources"] as TomlArray).items
    assertThat(joinToString(sources, ",")).isEqualTo("src,gen")
    assertThat((module["n"] as TomlInteger).text).isEqualTo("42")
    assertThat((module["flag"] as TomlBoolean).value).isTrue()
    val deps = doc["dependencies"]!!
    assertThat((deps["core"] as TomlInlineTable).fields["path"]).isEqualTo("../core")
    assertThat((deps["quoted key"] as TomlString).text).isEqualTo("x\ty")
    assertThat((deps["escaped"] as TomlString).text).isEqualTo("a\"b\\c\nd")
    assertThat(joinToString(module.keys, " ")).isEqualTo("flag n name sources version")
}

@Test
fun tomlErrors() {
    assertThat(tomlError("[module]\nname = \"x\"\nname = \"y\"\n"))
        .isEqualTo("kit.toml:3: error: key 'name' is defined twice")
    assertThat(tomlError("[module\n")).contains("expected ']'")
    assertThat(tomlError("a = \"unterminated\n")).contains("unterminated string")
    assertThat(tomlError("a = 1.5\n")).contains("unsupported value '1.5'")
    assertThat(tomlError("a = \"x\" b\n")).contains("unexpected text after the value")
    assertThat(tomlError("a = [1]\n")).contains("arrays may only contain strings")
    assertThat(tomlError("a = \"\\q\"\n")).contains("unsupported escape '\\q'")
}
