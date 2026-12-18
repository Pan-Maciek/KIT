// kit:ignore-diagnostics
// Ported from tests/compiler/delegation.cpp (compile-diagnostic cases).

import kit.core.*
import kit.test.*

private fun withTrait(rest: String): String =
    "trait T { fun f(): Int }\nclass R : T { override fun f(): Int = 1 }\n" + rest + "\nfun main(): Int = 0\n"

// Property delegates used by the property cases (kLazy in delegation.cpp).
private fun lazyLibrary(): String =
    "\n" +
        "struct Lazy<T>(private var init: () -> T, private var value: T?, private var computed: Boolean) {\n" +
        "    fun getValue(): T {\n" +
        "        if (!computed) {\n" +
        "            value = init()\n" +
        "            computed = true\n" +
        "        }\n" +
        "        return value!!\n" +
        "    }\n" +
        "}\n" +
        "fun <T> lazy(init: () -> T): Lazy<T> = Lazy<T>(init, null, false)\n" +
        "\n" +
        "struct Clamped(var v: Int, val lo: Int, val hi: Int) {\n" +
        "    fun getValue(): Int = v\n" +
        "    fun setValue(n: Int) {\n" +
        "        v = if (n < lo) lo else if (n > hi) hi else n\n" +
        "    }\n" +
        "}\n" +
        "\n" +
        "class Signal<T>(var v: T) {\n" +
        "    fun getValue(): T = v\n" +
        "    fun setValue(n: T) { v = n }\n" +
        "}\n"

private fun withLazy(body: String): String = lazyLibrary() + body + "\nfun main(): Int = 0\n"

@Test
fun delegationTraitErrors() {
    assertRejects(withTrait("class C(val a: Int) : T by nope"), "'nope' is not a property of 'C'")
    assertRejects(withTrait("class C(a: R) : T by a"), "'a' is not a property of 'C'")
    assertRejects(withTrait("class C(var inner: R) : T by inner"), "'inner' is a 'var'")
    assertRejects(
        withTrait("class O\nclass C(val inner: O) : T by inner"),
        "'inner' has type O, which is not a 'T'"
    )
    assertRejects(withTrait("class C(val inner: R?) : T by inner"), "delegated to a non-null value")
    assertRejects(withTrait("class C(val x: Int) : T by x"), "'x' has type Int, which is not a 'T'")
    assertRejects(withTrait("class C : T by inner { val inner = R() }"), "'inner' needs a declared type")
    assertRejects(
        withTrait("class C : T by inner { val inner: R get() = R() }"),
        "'inner' is not a stored property"
    )
    assertRejects(
        withTrait("class B\nclass C(val b: B) : B by b"),
        "cannot inherit from class 'B'; classes are final, use a 'trait'"
    )
    assertRejects(
        withTrait("class C(val inner: R) : T(1) by inner"),
        "cannot both take arguments and be delegated"
    )
    assertRejects(withTrait("trait U : T by x"), "trait 'U' cannot delegate 'T'")
    assertRejects(withTrait("struct S(val inner: R) : T by inner"), "a struct cannot implement a trait")
    // Without a delegate for `f`, an unrelated trait with the same member needs an override.
    assertRejects(
        "trait A { fun f(): Int }\ntrait B { fun f(): Int }\n" +
            "class RA : A { override fun f(): Int = 1 }\nclass RB : B { override fun f(): Int = 2 }\n" +
            "class C(val a: A, val b: B) : A by a, B by b\nfun main(): Int = 0\n",
        "inherits 'f' from more than one delegated trait ('A' and 'B'); override it"
    )
    assertRejects(
        "trait A { fun f(): Int }\ntrait B { fun f(): Int = 2 }\n" +
            "class RA : A { override fun f(): Int = 1 }\n" +
            "class C(val a: A) : A by a, B\nfun main(): Int = 0\n",
        "inherits 'f' from delegated trait 'A' and from trait 'B'; override it"
    )
    // The same `Closeable.close` reached through two delegates.
    assertRejects(
        "trait Cl { fun close() }\ntrait Rd : Cl\ntrait Wr : Cl\n" +
            "class S : Rd, Wr { override fun close() {} }\n" +
            "class C(val r: Rd, val w: Wr) : Rd by r, Wr by w\nfun main(): Int = 0\n",
        "inherits 'close' of trait 'Cl' from more than one delegate ('r', 'w'); override it"
    )
    assertRejects(
        withTrait("class Z\nclass C(val inner: R) : T by inner, Z by inner"),
        "cannot inherit from class 'Z'; classes are final, use a 'trait'"
    )
    assertRejects(
        "trait G { fun <U> map(u: U): U }\nclass R : G { override fun <U> map(u: U): U = u }\n" +
            "class C(val inner: R) : G by inner\nfun main(): Int = 0\n",
        "cannot delegate 'map' of 'G' yet (it is generic)"
    )
}

@Test
fun delegationPropertyErrors() {
    assertRejects(
        withLazy("class C { val a: String by Clamped(1, 0, 2) }"),
        "type mismatch: expected String, found Int"
    )
    assertRejects(
        withLazy("class C { val a by Ticker(1) }\nstruct Ticker(val n: Int)"),
        "unresolved reference 'getValue'"
    )
    assertRejects(withLazy("class C { var a: Int by lazy { 1 } }"), "unresolved reference 'setValue'")
    assertRejects(
        withLazy("class C { val a: Int = 1 by lazy { 1 } }"),
        "'by' follows a property's name and type"
    )
    assertRejects(
        withLazy("class C { lateinit var a: String by lazy { \"\" } }"),
        "a 'lateinit' property cannot be delegated"
    )
    assertRejects(
        withLazy("class C { val a: Int by lazy { 1 }\n get() = 2 }"),
        "cannot have 'get()' or 'set(...)'"
    )
    assertRejects(withLazy("trait T { val a: Int by lazy { 1 } }"), "a trait property cannot be delegated")
    assertRejects(
        withLazy("struct S(val q: Int) { val a: Int by lazy { 1 } }"),
        "a struct cannot have a delegated property"
    )
    assertRejects(
        withLazy("class C { val a: Int by lazy { 1 } }\nfun f(c: C) { c.a = 3 }"),
        "'a' is a val and cannot be reassigned"
    )
}
