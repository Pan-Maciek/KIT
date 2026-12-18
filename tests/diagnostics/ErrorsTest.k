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

private fun rejects(rest: String, message: String) = assertRejects(errorDecls() + rest, message)

@Test
fun errorsMissingTryIsAnError() {
    rejects("fun main() { val x = read(1) }", "'read' can fail; handle the error with 'try'")
    rejects("fun main() { println(\"\${read(1)}\") }", "'read' can fail")
    rejects("val g = read(1)\nfun main() {}", "'read' can fail")
    rejects(
        "fun main() { val f: (Int) -> FsError!Int = { k -> k }\n val x = f(1) }",
        "this function value can fail"
    )
    rejects("class C { var p: Int = 0 }\nfun main() { C().p = read(1) }", "'read' can fail")
}

@Test
fun errorsTryNeedsAFallibleContextAndCall() {
    rejects("fun main() { val x = try read(1) }", "'try' cannot propagate an error out of 'main'")
    rejects(
        "fun main() { val f: (Int) -> Int = { k -> try read(k) } }",
        "'try' cannot propagate an error out of this lambda"
    )
    rejects("class C { val x = try read(1) }\nfun main() {}", "'try' cannot propagate")
    rejects("fun main() { val y = 1\n val x = try? y }", "'try' must be applied to a call")
    rejects("fun g(): Int = 1\nfun main() { val x = try? g() }", "'try' needs a call that can fail")
    rejects("fun main() { try { } }", "needs at least one 'catch (e: SomeException)' clause")
}

@Test
fun errorsCatchAndWhenAreExhaustive() {
    rejects("fun main() { val x = try read(1) catch { is Missing -> 1 } }", "'catch' does not handle Denied")
    rejects("fun main() { val x = try net(1) catch { is FsError -> 1 } }", "'catch' does not handle Timeout")
    rejects("fun f(e: FsError): Int = when (e) { is Missing -> 1 }\nfun main() {}", "must be exhaustive")
    rejects(
        "fun main() { val x = try read(1) catch { is Int -> 1\n else -> 2 } }",
        "'catch' branches test error types, not Int"
    )
    rejects(
        "fun main() { val x = try read(1) catch { is Timeout -> 1\n else -> 2 } }",
        "Timeout is not in the error set of this call"
    )
    rejects("fun main() { val x: Int = try read(1) catch { else -> \"a\" } }", "type mismatch")
}

@Test
fun errorsDeclarationsAreChecked() {
    rejects("class X : Error()\nfun main() {}", "cannot inherit from error type 'kit.core.Error'")
    rejects("class X : Missing\nfun main() {}", "cannot inherit from error type 'Missing'")
    rejects("error class X(val a: Int) : Error\nfun main() {}", "errors cannot implement traits")
    rejects("error object X : Error\nfun main() {}", "errors cannot implement traits")
    rejects("open error class X(val a: Int)\nfun main() {}", "'open' is not supported")
    rejects(
        "error set A = { B }\n" +
            "error set B = { A, Missing }\n" +
            "fun main() {}",
        "error set 'A' refers to itself"
    )
    rejects("error set A = { Int }\nfun main() {}", "'Int' is not an error type")
    rejects("error set A = { }\nfun main() {}", "at least one member")
    rejects("fun main() { val x = Missing() }", "'Missing' is an error object")
    rejects("fun main() { val a: Any = 1\n val x = a as? FsError }", "cannot cast to an error set")
    rejects("operator fun Int.plus(o: Int): !Int = 1\nfun main() {}", "expected")
    rejects(
        "@Test\n" +
            "fun t(): !Unit {}\n" +
            "fun main() {}",
        "a '@Test' function cannot be fallible"
    )
}

@Test
fun errorsSetsOfReturnsAndOverridesAreChecked() {
    rejects("fun f(): Missing!Int = Denied\nfun main() {}", "cannot return Denied")
    rejects("fun f(): Missing!Int = try read(1)\nfun main() {}", "'try' can propagate Denied")
    rejects(
        "fun g(k: Int): !Int = try read(k)\n" +
            "fun f(): Missing!Int = try g(1)\n" +
            "fun main() {}",
        "can propagate Denied"
    )
    rejects(
        "trait S { fun f(): Missing!Int }\n" +
            "class C : S { override fun f(): FsError!Int = 1 }\n" +
            "fun main() {}",
        "can fail with Denied"
    )
    rejects(
        "trait S { fun f(): Missing!Int }\n" +
            "class C : S { override fun f(): !Int = Denied }\n" +
            "fun main() {}",
        "can fail with Denied"
    )
    rejects(
        "trait S { fun f(): Int }\n" +
            "class C : S { override fun f(): FsError!Int = 1 }\n" +
            "fun main() {}",
        "which cannot fail"
    )
    rejects(
        "trait B { fun f(): FsError!Int = 1 }\n" +
            "class D : B { override fun f(): Int = 7 }\n" +
            "fun main() {}",
        "it must be fallible too"
    )
    rejects(
        "trait B { fun f(): Int = 7 }\n" +
            "trait I { fun f(): FsError!Int }\n" +
            "class D : B, I\n" +
            "fun main() {}",
        "it must be fallible too"
    )
    rejects("trait S { fun f(): !Int }\nfun main() {}", "cannot infer its errors")
    rejects("fun run(f: () -> !Int) {}\nfun main() {}", "needs a declared error set")
    rejects(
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
