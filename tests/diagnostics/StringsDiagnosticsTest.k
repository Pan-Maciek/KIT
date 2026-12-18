// kit:ignore-diagnostics
// Ported from tests/compiler/strings.cpp (compile-diagnostic cases). The invalid-UTF-8 source
// case stays in C++: a Kit String is always valid UTF-8.

import kit.core.*
import kit.test.*

@Test
fun stringErrors() {
    assertRejects("fun f() = \"unterminated\n", "unterminated string literal")
    assertRejects("fun f() = \"\"\"raw", "unterminated raw string literal")
    assertRejects("fun f() = \"hi \$x\"", "unresolved reference 'x'")
    assertRejects("fun f() = \"hi \${}\"", "expected an expression")
    assertRejects("fun f() = \"hi \${1 2}\"", "to close the string template")
    assertRejects("fun f() = \"hi \${1\n", "unterminated")
    assertRejects("fun <T> f(x: T) = \"\$x\"", "has no 'toString()' method")
    assertRejects("class C { fun toString(): String = \"\" }", "needs 'override'")
    assertRejects("fun f() = \"\\q\"", "invalid escape")
    assertRejects("fun f() = \"\\u12\"", "expected 4 hex digits")
    assertRejects("fun f() = \"\\uD800\"", "unpaired surrogate")
    assertRejects("fun f() = \"\\uDC00\"", "unpaired surrogate")
    assertRejects("fun f() = \"\\uD800\\u0041\"", "unpaired surrogate")
    assertRejects("fun f(s: String) = s[0]", "indexing a String is not supported yet")
    assertRejects("fun f(s: String) { for (c in s) {} }", "iterating over a String is not supported yet")
    assertRejects("import kit.core.*; fun f(b: Array<UByte>) = String(b)", "has no 'new' constructor")
}

@Test
fun lateinitDiagnostics() {
    assertRejects("class C { lateinit val s: String }", "only allowed on 'var' properties")
    assertRejects("lateinit var s: String", "only allowed on 'var' properties")
    assertRejects("class C { lateinit fun f() {} }", "only allowed on 'var' properties")
    assertRejects("class C { lateinit var x: Int }", "non-null reference type, not Int")
    assertRejects("class C { lateinit var x: String? }", "non-null reference type, not String?")
    assertRejects("class C<T> { lateinit var x: T }", "non-null reference type, not T")
    assertRejects("class C { lateinit var x: String = \"\" }", "cannot have an initializer")
    assertRejects("class C { lateinit var x }", "needs a type")
    assertRejects("class C { lateinit var x: String }\nfun f(c: C) { c.x = null }", "null cannot be")
}

@Test
fun printlnTypesDiagnostics() {
    assertRejects("fun <T> f(x: T) { println(x) }", "a value of type T cannot be printed")
    assertRejects("fun main() { println(1, 2) }", "'println' expects 1 argument, got 2")
}
