// kit:ignore-diagnostics
// Ported from tests/compiler/errors.cpp (compile-diagnostic cases).

import kit.core.*
import kit.test.*

// Declarations shared by the cases below (as `kDecls` was in errors.cpp).
private fun errorDecls(): String =
    "import kit.collection.*; import kit.core.*\n" +
        "error object Missing\n" +
        "error object Denied\n" +
        "error class Timeout(val ms: Int)\n" +
        "error set FsError = { Missing, Denied }\n" +
        "error set NetError = { FsError, Timeout }\n" +
        "\n" +
        "fun read(k: Int): FsError!Int {\n" +
        "  if (k == 1) return Missing\n" +
        "  if (k == 2) return Denied\n" +
        "  return k * 10\n" +
        "}\n" +
        "\n" +
        "fun net(k: Int): NetError!Int {\n" +
        "  if (k == 3) return Timeout(250)\n" +
        "  return try read(k)\n" +
        "}\n" +
        "\n" +
        "fun name(e: NetError): String = when (e) {\n" +
        "  is Timeout -> \"timeout \${e.ms}\"\n" +
        "  is Missing -> \"notfound\"\n" +
        "  is Denied -> \"denied\"\n" +
        "}\n"

private fun errorsRejects(rest: String, message: String) = assertRejects(errorDecls() + rest, message)

@Test
fun errorsMissingTryIsAnError() {
    errorsRejects("fun main() { val x = read(1) }", "'read' can fail; handle the error with 'try'")
    errorsRejects("fun main() { println(\"\${read(1)}\") }", "'read' can fail")
    errorsRejects("val g = read(1)\nfun main() {}", "'read' can fail")
    errorsRejects(
        "fun main() { val f: (Int) -> FsError!Int = { k -> k }\n val x = f(1) }",
        "this function value can fail"
    )
    errorsRejects("class C { var p: Int = 0 }\nfun main() { C().p = read(1) }", "'read' can fail")
}

@Test
fun errorsTryNeedsAFallibleContextAndCall() {
    errorsRejects("fun main() { val x = try read(1) }", "'try' cannot propagate an error out of 'main'")
    errorsRejects(
        "fun main() { val f: (Int) -> Int = { k -> try read(k) } }",
        "'try' cannot propagate an error out of this lambda"
    )
    errorsRejects("class C { val x = try read(1) }\nfun main() {}", "'try' cannot propagate")
    errorsRejects("fun main() { val y = 1\n val x = try? y }", "'try' must be applied to a call")
    errorsRejects("fun g(): Int = 1\nfun main() { val x = try? g() }", "'try' needs a call that can fail")
    errorsRejects("fun main() { try { } }", "needs at least one 'catch (e: SomeException)' clause")
}

@Test
fun errorsCatchAndWhenAreExhaustive() {
    errorsRejects("fun main() { val x = try read(1) catch { is Missing -> 1 } }", "'catch' does not handle Denied")
    errorsRejects("fun main() { val x = try net(1) catch { is FsError -> 1 } }", "'catch' does not handle Timeout")
    errorsRejects("fun f(e: FsError): Int = when (e) { is Missing -> 1 }\nfun main() {}", "must be exhaustive")
    errorsRejects(
        "fun main() { val x = try read(1) catch { is Int -> 1\n else -> 2 } }",
        "'catch' branches test error types, not Int"
    )
    errorsRejects(
        "fun main() { val x = try read(1) catch { is Timeout -> 1\n else -> 2 } }",
        "Timeout is not in the error set of this call"
    )
    errorsRejects("fun main() { val x: Int = try read(1) catch { else -> \"a\" } }", "type mismatch")
}

@Test
fun errorsDeclarationsAreChecked() {
    errorsRejects("class X : Error()\nfun main() {}", "cannot inherit from error type 'kit.core.Error'")
    errorsRejects("class X : Missing\nfun main() {}", "cannot inherit from error type 'Missing'")
    errorsRejects("error class X(val a: Int) : Error\nfun main() {}", "errors cannot implement traits")
    errorsRejects("error object X : Error\nfun main() {}", "errors cannot implement traits")
    errorsRejects("open error class X(val a: Int)\nfun main() {}", "'open' is not supported")
    errorsRejects(
        "error set A = { B }\n" +
            "error set B = { A, Missing }\n" +
            "fun main() {}",
        "error set 'A' refers to itself"
    )
    errorsRejects("error set A = { Int }\nfun main() {}", "'Int' is not an error type")
    errorsRejects("error set A = { }\nfun main() {}", "at least one member")
    errorsRejects("fun main() { val x = Missing() }", "'Missing' is an error object")
    errorsRejects("fun main() { val a: Any = 1\n val x = a as? FsError }", "cannot cast to an error set")
    errorsRejects("operator fun Int.plus(o: Int): !Int = 1\nfun main() {}", "expected")
    errorsRejects(
        "@Test\n" +
            "fun t(): !Unit {}\n" +
            "fun main() {}",
        "a '@Test' function cannot be fallible"
    )
}

@Test
fun errorsSetsOfReturnsAndOverridesAreChecked() {
    errorsRejects("fun f(): Missing!Int = Denied\nfun main() {}", "cannot return Denied")
    errorsRejects("fun f(): Missing!Int = try read(1)\nfun main() {}", "'try' can propagate Denied")
    errorsRejects(
        "fun g(k: Int): !Int = try read(k)\n" +
            "fun f(): Missing!Int = try g(1)\n" +
            "fun main() {}",
        "can propagate Denied"
    )
    errorsRejects(
        "trait S { fun f(): Missing!Int }\n" +
            "class C : S { override fun f(): FsError!Int = 1 }\n" +
            "fun main() {}",
        "can fail with Denied"
    )
    errorsRejects(
        "trait S { fun f(): Missing!Int }\n" +
            "class C : S { override fun f(): !Int = Denied }\n" +
            "fun main() {}",
        "can fail with Denied"
    )
    errorsRejects(
        "trait S { fun f(): Int }\n" +
            "class C : S { override fun f(): FsError!Int = 1 }\n" +
            "fun main() {}",
        "which cannot fail"
    )
    errorsRejects(
        "trait B { fun f(): FsError!Int = 1 }\n" +
            "class D : B { override fun f(): Int = 7 }\n" +
            "fun main() {}",
        "it must be fallible too"
    )
    errorsRejects(
        "trait B { fun f(): Int = 7 }\n" +
            "trait I { fun f(): FsError!Int }\n" +
            "class D : B, I\n" +
            "fun main() {}",
        "it must be fallible too"
    )
    errorsRejects("trait S { fun f(): !Int }\nfun main() {}", "cannot infer its errors")
    errorsRejects("fun run(f: () -> !Int) {}\nfun main() {}", "needs a declared error set")
    errorsRejects(
        "fun a(k: Int): !Int { val x = try a(k) catch { else -> 1 }\n" +
            " return x }\n" +
            "fun main() {}",
        "inside the recursion that infers them"
    )
}

// What `catch` cannot tell the errors of gets one diagnostic.
@Test
fun errorsCatchOnAnInfallibleCall() {
    val err = compileErr(
        "import kit.core.*; fun f(): !Int = 1\n" +
            "fun main() { val x = try f() catch { is Error -> 2 } }"
    )
    assertThat(err).contains("'catch' needs a call that can fail, and 'f' cannot")
    assertThat(countOf(err, "error:")).isEqualTo(1)
}
