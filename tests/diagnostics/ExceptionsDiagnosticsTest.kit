// kit:ignore-diagnostics
// Ported from tests/compiler/exceptions.cpp (compile-diagnostic cases).

import kit.core.*
import kit.test.*

// Declarations the cases below are compiled after (kDecls in exceptions.cpp).
private fun declarations(): String =
    "import kit.collection.*; import kit.core.*;\n" +
        "trait AppException : Exception\n" +
        "class AppError(val message: String) : AppException\n" +
        "class Missing(val message: String, val key: Int) : AppException\n" +
        "\n" +
        "fun raise(k: Int): Int {\n" +
        "  if (k == 1) throw Missing(\"missing\", 41)\n" +
        "  if (k == 2) throw AppError(\"app\")\n" +
        "  if (k == 3) throw IllegalStateException(\"state\")\n" +
        "  return k * 10\n" +
        "}\n" +
        "\n" +
        "fun through(k: Int): Int = raise(k) + 1\n"

private fun exceptionsRejects(rest: String, message: String) = assertRejects(declarations() + rest, message)

@Test
fun exceptionsParseErrors() {
    assertRejects("fun main() { try { } }", "needs at least one 'catch (e: SomeException)' clause")
    assertRejects("fun main() { try { } catch { else -> {} } }", "expected '(' after 'catch'")
    assertRejects(
        "fun main() { try? { } catch (e: Exception) { } }",
        "'try?' and 'try!' apply to a call, not to a block"
    )
    assertRejects(
        "fun main() { try { } catch (e: Exception) { } finally { } }",
        "'finally' is not supported yet"
    )
}

@Test
fun exceptionsTypeErrors() {
    exceptionsRejects("fun main() { throw \"no\" }", "'throw' needs an Exception, not String")
    exceptionsRejects("fun main() { val e: Exception? = null; throw e }", "'throw' needs a non-null Exception")
    exceptionsRejects("error object Bad\nfun main() { throw Bad }", "not the error value")
    exceptionsRejects(
        "fun main() { try { } catch (e: String) { } }",
        "'catch' needs a subclass of Exception or a trait, not String"
    )
    exceptionsRejects("fun main() { try { } catch (e: Exception?) { } }", "'catch' needs a subclass of Exception")
    exceptionsRejects("error object Bad\nfun main() { try { } catch (e: Bad) { } }", "not the error type Bad")
    exceptionsRejects(
        "class G<T> : Exception { val message: String = \"g\" }\n" +
            "fun main() { try { } catch (e: G<Int>) { } }",
        "a generic class cannot be caught"
    )
    exceptionsRejects(
        "fun main() { try { } catch (e: AppException) { } catch (e: Missing) { } }",
        "this 'catch' is unreachable: the clause for 'AppException' takes every Missing"
    )
    exceptionsRejects("fun main() { try { } catch (e: Missing) { } catch (e: Missing) { } }", "unreachable")
    exceptionsRejects("fun main() { val x: Int = try { 1 } catch (e: Exception) { \"no\" } }", "String")
    exceptionsRejects("fun main() { val x = try { 1 } catch (e: Exception) { println(\"\") } }", "Unit")
    exceptionsRejects("fun main() { try { } catch (e: Exception) { e = IllegalStateException(\"\") } }", "'e'")
    exceptionsRejects("fun main() { try { } catch (e: Exception) { }\nprintln(e) }", "e")
    // What the body assigns is not known in a handler.
    exceptionsRejects(
        "\n" +
            "fun main() {\n" +
            "  var s: String? = \"a\"\n" +
            "  if (s != null) {\n" +
            "    try { s = null; raise(1) } catch (e: Exception) { println(s.length) }\n" +
            "  }\n" +
            "}\n",
        "nullable receiver of type String?"
    )
}
