// kit:ignore-diagnostics
// Ported from tests/compiler/lexer.cpp (compile-diagnostic cases).

import kit.core.*
import kit.test.*

@Test
fun lexCommentsAndNewlinesDiagnostics() {
    assertThat(compileErr("/* multi\nline */ fun main(): Int = \"bad\"")).contains("t.k:2:")
}

@Test
fun lexErrors() {
    val text = compileErr("fun main() {\n  val s = ''\n  val x = 1 # 2\n/* open")
    assertThat(text).contains("t.k:2:11: error: empty character literal")
    assertThat(text).contains("t.k:3:13: error: unexpected character '#'")
    assertThat(text).contains("t.k:4:1: error: unterminated block comment")
}

@Test
fun lexBadNumbers() {
    assertRejects("fun main() = 99999999999999999999", "integer literal is too large")
    assertRejects("fun main() = 1_", "malformed number literal")
    assertRejects("fun main() = 1.5f", "invalid number literal '1.5f'")
    assertRejects("fun main() = 12abc", "t.k:1:14: error: invalid number literal '12abc'")
}
