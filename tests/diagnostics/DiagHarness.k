// kit:ignore-diagnostics
// Compile-diagnostic harness for tests/diagnostics: the Kit counterpart of `compile_err` in
// tests/compiler/support.h. Std is read from disk (the test runs from the repo root).

import kit.collection.*
import kit.core.*
import kit.io.*
import kit.test.*

// Parses and checks `text` as `t.k` of an `app` module on top of std. Returns the formatted
// diagnostics, or "" when it compiles.
fun compileDiagnostics(text: String): String {
    val diags = Diagnostics()
    val program = Program()
    program.externalModule = program.addModule("std", false)
    for (path in testStdPaths("std")) {
        val bytes = try readFileBytes(path) catch {
            else -> panic("cannot read $path")
        }
        addSource(bytes, path, 0, diags, program)
        program.numStdlibFiles++
    }
    val module = program.addModule("app", false)
    addSource(text.toByteArray(), "t.k", module, diags, program)
    val ok = !diags.hasErrors() && checkProgram(program, diags)
    return if (ok) "" else diags.formatAll()
}

// The diagnostics of `text`, which must not compile.
fun compileErr(text: String): String {
    val err = compileDiagnostics(text)
    if (err.isEmpty()) fail("expected a compile error, but this compiled:\n$text")
    return err
}

fun compiles(text: String): Boolean = compileDiagnostics(text).isEmpty()

// How many times `part` occurs in `text`.
fun countOf(text: String, part: String): Int {
    var n = 0
    var at = text.indexOf(part)
    while (at >= 0) {
        n++
        at = text.indexOf(part, at + 1)
    }
    return n
}

// `s` written `n` times, for generated deeply nested sources.
fun repeatString(s: String, n: Int): String {
    val sb = StringBuilder()
    for (i in 0..<n) sb.append(s)
    return sb.toString()
}

// `text` fails to compile and the diagnostics contain `message`.
fun assertRejects(text: String, message: String) {
    assertThat(compileErr(text)).contains(message)
}
