package driver

private fun documentOf(src: String): TomlDocument {
    val r = parseToml(src, "kit.toml")
    return when (r) {
        is Ok<TomlDocument> -> r.value
        is Fail<TomlDocument> -> panic(r.message)
    }
}

private fun tomlError(src: String): String {
    val r = parseToml(src, "kit.toml")
    return when (r) {
        is Ok<TomlDocument> -> panic("the document was accepted")
        is Fail<TomlDocument> -> r.message
    }
}

@Test
fun tomlSubset() {
    val doc = documentOf(
        "# comment\n[module]\nname = \"a-b\" # trailing\nversion = \"1.0\"\nsources = [\"src\", \"gen\"]\n" +
            "n = 42\nflag = true\n\n[dependencies]\ncore = { path = \"../core\" }\n\"quoted key\" = \"x\\ty\"\n")
    val module = doc.get("module")!!
    assertThat((module.get("name") as TomlString).text).isEqualTo("a-b")
    val sources = (module.get("sources") as TomlArray).items
    assertThat(joinToString(sources, ",")).isEqualTo("src,gen")
    assertThat((module.get("n") as TomlInteger).text).isEqualTo("42")
    assertThat((module.get("flag") as TomlBoolean).value).isTrue()
    val deps = doc.get("dependencies")!!
    assertThat((deps.get("core") as TomlInlineTable).fields.get("path")).isEqualTo("../core")
    assertThat((deps.get("quoted key") as TomlString).text).isEqualTo("x\ty")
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
