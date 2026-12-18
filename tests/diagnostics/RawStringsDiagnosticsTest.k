// kit:ignore-diagnostics
// Ported from tests/compiler/raw_strings.cpp (compile-diagnostic cases). The invalid-UTF-8 case stays in
// C++: a Kit String is always valid UTF-8.

import kit.core.*
import kit.test.*

private fun rawErr(body: String): String = compileErr("fun f() = " + body)

@Test
fun rawStringErrors() {
    val indent = "must start with the same whitespace"
    var text = rawErr("\"\"\"\n    ok\n  left\n    \"\"\"")
    assertThat(text).contains("t.k:3:1: error")
    assertThat(text).contains(indent)
    // Tabs and spaces do not match, and a line that starts with a hole counts.
    assertThat(rawErr("\"\"\"\n\ta\n  \"\"\"")).contains(indent)
    assertThat(rawErr("\"\"\"\n\t\n  \"\"\"")).contains(indent)
    assertThat(rawErr("\$\"\"\"\n\${1}\n  \"\"\"")).contains(indent)
    text = rawErr("\$\"\"\"\n  \${1} a\n b\n  \"\"\"")
    assertThat(text).contains("t.k:3:1: error")

    assertThat(rawErr("\"\"\"text")).contains("unterminated raw string")
    assertThat(rawErr("\"\"\"text\n\"\"\"")).contains("unterminated raw string")
    assertThat(rawErr("\"\"\"\ntext\n")).contains("unterminated raw string")
    assertThat(rawErr("\"\"\"\n  text\"\"\"")).contains("must be on their own line")
    assertThat(rawErr("\"\"\"\n  a \"\"\" b\n  \"\"\"")).contains("must be on their own line")
    assertThat(rawErr("\"\"\"a\"\"\"\"")).contains("too many quotes")
    assertThat(rawErr("\"\"\"\n  a\n  \"\"\"\"")).contains("too many quotes")
    assertThat(rawErr("\$\"hi\"")).contains("needs three or more quotes")
    assertThat(rawErr("\$x")).contains("unexpected character '\$'")
    assertThat(rawErr("\$\"\"\"\$x\"\"\"")).contains("unresolved reference 'x'")
    assertThat(rawErr("\$\"\"\"\${1\n")).contains("unterminated")
}
