// kit:ignore-diagnostics
// Ported from tests/compiler/inheritance.cpp (compile-diagnostic cases).

import kit.core.*
import kit.test.*

private fun withOutcomeDecls(body: String): String =
    "import kit.core.*;\n" +
        "sealed trait Outcome<T>\n" +
        "class Ok<T>(val value: T) : Outcome<T>\n" +
        "class Fail<T>(val message: String) : Outcome<T>\n" +
        "class Other\n" +
        body

// Where the subject's type does not determine every type argument, or
// there is no subject at all, the test is an error: nothing is guessed.
@Test
fun typeTestInferenceErrors() {
    // A supertype argument the subject does not fix.
    assertRejects(
        withOutcomeDecls(
            "class Ext<A, B> : Outcome<B>\n" +
                "fun f(o: Outcome<String>): Int = if (o is Ext) 1 else 0\n"
        ),
        "cannot infer type argument 'A' of 'Ext' from 'Outcome<String>'"
    )
    // A parameter the subject fixes two ways (Clash<T> : Two<T, T>).
    assertRejects(
        withOutcomeDecls(
            "trait Two<X, Y> { val x: X; val y: Y }\n" +
                "class Clash<T>(val x: T, val y: T) : Two<T, T>\n" +
                "fun f(o: Two<Int, String>): Int = if (o is Clash) 1 else 0\n"
        ),
        "the type arguments of 'Clash' do not fit 'Two<Int, String>'"
    )
    // A fixed supertype argument that the subject contradicts.
    assertRejects(
        withOutcomeDecls(
            "trait Two<X, Y> { val x: X; val y: Y }\n" +
                "class IntFirst<T>(val y: T) : Two<Int, T> { override val x: Int = 1 }\n" +
                "fun f(o: Two<String, String>): Int = if (o is IntFirst) 1 else 0\n"
        ),
        "the type arguments of 'IntFirst' do not fit 'Two<String, String>'"
    )
    // Unrelated classes, and `Any`, which every class is a subtype of.
    assertRejects(
        withOutcomeDecls("fun f(o: Other): Int = if (o is Ok) 1 else 0\n"),
        "'Ok' is not related to 'Other'"
    )
    assertRejects(
        withOutcomeDecls("fun f(o: Any): Int = if (o is Ok) 1 else 0\n"),
        "cannot infer the type arguments of 'Ok' from 'Any'"
    )
    // A primitive subject, and a subject-less `when`.
    assertRejects(
        withOutcomeDecls("fun f(o: Int): Int = if (o is Ok) 1 else 0\n"),
        "cannot infer the type arguments of 'Ok' from 'Int'"
    )
    assertRejects(
        withOutcomeDecls("fun f(): Int = when { is Ok -> 1; else -> 0 }\n"),
        "there is no subject to take them from"
    )
    // `as` follows the same rule.
    assertRejects(
        withOutcomeDecls("fun f(o: Any): Int = if ((o as Fail).message.length > 0) 1 else 0\n"),
        "cannot infer the type arguments of 'Fail' from 'Any'"
    )
    // Nothing about the inference changes a sealed `when` that misses a branch.
    assertRejects(
        withOutcomeDecls("fun f(o: Outcome<Int>): Int = when (o) { is Ok -> 1 }\n"),
        "'when' expression must be exhaustive"
    )
    // An explicit list still has to be the right length.
    assertRejects(
        withOutcomeDecls("fun f(o: Outcome<Int>): Boolean = o is Ok<Int, Int>\n"),
        "expects 1 type argument, got 2"
    )
}

@Test
fun typeTestGenericSealedExhaustiveDiagnostics() {
    assertRejects(
        "\n" +
            "    sealed trait S<T>\n" +
            "    class G<A, B> : S<B>\n" +
            "    class H : S<Int>\n" +
            "    fun f(s: S<Int>): Int = when (s) { is H -> 1 }\n" +
            "  ",
        "'when' expression must be exhaustive"
    )
}

@Test
fun inheritanceAndCastErrors() {
    // Only traits may appear in supertype lists; classes are final.
    assertRejects("class A\nclass B : A", "cannot inherit from class 'A'; classes are final, use a 'trait'")
    // Old inheritance syntax and `super` are rejected with clear diagnostics.
    assertRejects("open class A", "'open' is not supported")
    assertRejects("class A { open fun f() = 1 }", "'open' is not supported")
    assertRejects("abstract class A", "'abstract' is not supported")
    assertRejects("class A { abstract fun f(): Int }", "'abstract' is not supported")
    assertRejects("sealed class A", "sealed classes are not supported: use 'sealed trait'")
    assertRejects("interface I", "use 'trait' instead of 'interface'")
    assertRejects("class A { fun f() = super.missing() }", "'super' is not supported")
    assertRejects(
        "trait A { fun f() = 1 }\nclass B : A { override fun f() = super.f() }",
        "'super' is not supported"
    )
    // Trait methods need `override` to replace a default.
    assertRejects(
        "trait A { fun f() = 1 }\nclass B : A { fun f() = 2 }",
        "implements trait method and needs 'override'"
    )
    // Override nothing.
    assertRejects("class A { override fun f() = 1 }", "'f' overrides nothing")
    // Return type mismatch on override (including inferred).
    assertRejects(
        "trait A { fun f() = 1 }\nclass B : A { override fun f() = \"no\" }",
        "return type of 'f' is String, expected Int"
    )
    // Concrete class missing a trait implementation.
    assertRejects("trait A { fun f(): Int }\nclass B : A", "does not implement 'A.f'")
    assertRejects("trait I { fun f(): Int }\nclass B : I", "does not implement 'I.f'")
    // Direct instantiation of a trait.
    assertRejects("trait I\nfun f() = I()", "trait 'I' cannot be instantiated")
    assertRejects("sealed trait A\nfun f() = A()", "trait 'A' cannot be instantiated")
    // Non-exhaustive when on sealed trait (and nullable sealed trait missing null).
    assertRejects(
        "sealed trait E\n" +
            "class A : E\n" +
            "class B : E\n" +
            "fun f(e: E): Int = when (e) { is A -> 1 }",
        "must be exhaustive"
    )
    assertRejects(
        "sealed trait E\n" +
            "class A : E\n" +
            "fun f(e: E?): Int = when (e) { is A -> 1 }",
        "must be exhaustive"
    )
    // Cycles between traits.
    assertRejects("trait A : B\ntrait B : A", "inheritance cycle")
    // Trait property conflicts and mismatched types.
    assertRejects(
        "trait A { val x: Int }\nclass B(val x: String) : A",
        "property 'x' has type String, but 'A' needs Int"
    )
    // `is`/`as` on primitives.
    assertRejects("class A\nfun f(x: Int) = x is A", "requires a reference operand")
    assertRejects("class A\nfun f(x: A) = x as Int", "A is never Int")
}
