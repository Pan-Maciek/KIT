// kit:ignore-diagnostics
// Ported from tests/compiler/globals_multifile.cpp (compile-diagnostic cases).

import kit.core.*
import kit.test.*

@Test
fun topLevelGlobalsDiagnostics() {
    // Errors: val reassignment, forward use in initializer, return in initializer.
    assertRejects("val x = 1\nfun main() { x = 2 }", "'x' is a val and cannot be reassigned")
    assertRejects("val a = b\nval b = 1", "must be initialized before it is used")
    assertRejects("val a = return 1", "'return' is not allowed in a top-level initializer")
}

@Test
fun externalFunAndNativeDiagnostics() {
    assertRejects("external fun f() {}", "'external' functions cannot have a body")
    assertRejects("@Native(\"x\") fun f() {}", "'@Native' is only allowed on 'external fun'")
    assertRejects("@Native(\"bad name\") external fun f()", "invalid @Native symbol name")
}

@Test
fun privateVisibilityDiagnostics() {
    assertRejects(
        "class S(private val x: Int)\nfun main(s: S) = s.x",
        "cannot access 'x': it is private in 'S'"
    )
    assertRejects(
        "class S { private fun m() = 1 }\nfun main(s: S) = s.m()",
        "cannot access 'm': it is private in 'S'"
    )
    assertRejects(
        "class S { private var x = 1 }\nfun main(s: S) { s.x = 2 }",
        "cannot access 'x': it is private in 'S'"
    )
}

@Test
fun charTypeAndRangesDiagnostics() {
    assertRejects("fun f() = ''", "empty character literal")
    assertRejects("fun f() = 'ab'", "too many characters in a character literal")
    assertRejects("fun f() = '\\q'", "invalid escape")
    assertRejects("fun f() = '\\uD800'", "unpaired surrogate")
}

@Test
fun cInteropDiagnostics() {
    assertRejects("@C(\"\") external fun f()", "empty @C")
    assertRejects("@Native(\"x\") @C(\"y\") external fun f()", "conflicting")
    assertRejects("@C(\"x\") fun f() {}", "only allowed on 'external fun'")
    assertRejects("@C(\"x\") external fun f(x: String)", "unsupported @C parameter")
    assertRejects("@C(\"x\") external fun f(x: Int?)", "unsupported @C parameter")
    assertRejects(
        "import kit.native.*\n    @C(\"x\") external fun f(): NativePtr<Int>",
        "unsupported @C result"
    )
    assertRejects(
        "import kit.native.*\n" +
            "    @C(\"x\") external fun f(p: NativePtr<Int>)\n" +
            "    fun bad(p: NativePtr<Long>) = f(p)",
        "type mismatch"
    )
    assertRejects("@C(\"x\") external fun f(): Boolean", "unsupported @C result")
    assertRejects("@C(\"x\") external fun f(): Nothing", "unsupported @C result")
    assertRejects(
        "@C(\"x\") external fun f(): Int\n" +
            "                               @C(\"x\") external fun g(): Long",
        "conflicting signatures"
    )
    assertRejects("@Intrinsic(\"unknown\") external fun f()", "unknown intrinsic")
    assertRejects("@Intrinsic(\"exit\") external fun f(code: Int)", "requires (Int): Nothing")
    assertRejects("@Intrinsic(\"exit\") external fun f(code: Long): Nothing", "requires (Int): Nothing")
}
