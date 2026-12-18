// kit:ignore-diagnostics
// Single compile-diagnostic cases ported from tests/compiler/packages.cpp, run_programs.cpp and
// exact_nullability.cpp.

import kit.core.*
import kit.test.*

@Test
fun internalModifierDiagnostics() {
    assertRejects("private internal fun f() {}", "'private' and 'internal' cannot be combined")
}

@Test
fun runMiscSyntaxDiagnostics() {
    assertRejects("fun f(): Nothing { return }", "must return a value of type Nothing")
}

@Test
fun exactNullabilityDiagnostics() {
    assertRejects(
        "fun <T> id(x: T): T = x\nfun main(): String = id<String>(null)\n",
        "null cannot be a value of the non-null type String"
    )
}
