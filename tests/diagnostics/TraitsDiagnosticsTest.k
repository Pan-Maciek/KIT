// kit:ignore-diagnostics
// Ported from tests/compiler/traits.cpp (compile-diagnostic cases).

import kit.core.*
import kit.test.*

@Test
fun traitsErrors() {
    assertRejects(
        "trait T { final fun f(): Int = 1 }\nclass C : T { override fun f(): Int = 2 }\nfun main(): Int = 0\n",
        "cannot override final method 'T.f'"
    )
    assertRejects("trait T { final fun f(): Int }\nfun main(): Int = 0\n", "'final' method 'f' needs a body")
    assertRejects(
        "trait T { protected fun hook(): Int\n fun go(): Int = hook() }\n" +
            "class C : T { override fun hook(): Int = 3 }\n" +
            "fun main(): Int { val t: T = C()\n return t.hook() }\n",
        "cannot access 'hook': it is protected in 'T'"
    )
    assertRejects(
        "trait T { protected fun hook(): Int = 1 }\nclass C : T\n" +
            "fun main(): Int { val t = C()\n return t.hook() }\n",
        "cannot access 'hook': it is protected in 'T'"
    )
    assertRejects(
        "trait T { private var x: Int = 1 }\nclass C : T\n" +
            "fun main(): Int { val t: T = C()\n return t.x }\n",
        "cannot access 'x': it is private in 'T'"
    )
    assertRejects(
        "trait T { protected var x: Int = 1 }\nclass C : T\n" +
            "fun main(): Int { val c = C()\n return c.x }\n",
        "cannot access 'x': it is protected in 'T'"
    )
    assertRejects(
        "trait R(p: Int) { val q: Int = p }\ntrait M : R(1)\nfun main(): Int = 0\n",
        "trait 'M' cannot pass arguments to trait 'R'"
    )
    assertRejects(
        "trait R(p: Int) { val q: Int = p }\nclass C : R\nfun main(): Int = 0\n",
        "class 'C' must pass the parameters of trait 'R'"
    )
    assertRejects(
        "trait R(p: Int) { val q: Int = p }\ntrait M : R\nclass C : M\nfun main(): Int = 0\n",
        "class 'C' must pass the parameters of trait 'R'"
    )
    assertRejects(
        "trait R(p: Int) { val q: Int = p + this.z()\n fun z(): Int = 1 }\nclass C : R(1)\nfun main(): Int = 0\n",
        "cannot use 'this'"
    )
    assertRejects(
        "trait R(p: Int) { val q: Int = p }\nclass C : R(1, 2)\nfun main(): Int = 0\n",
        "too many arguments for 'R'"
    )
    assertRejects(
        "trait A { var x: Int = 1 }\ntrait B { var x: Int = 2 }\nclass C : A, B\nfun main(): Int = 0\n",
        "inherits more than one property 'x'"
    )
    assertRejects(
        "trait T { var x: Int = 1 }\nstruct P(val a: Int) : T\nfun main(): Int = 0\n",
        "struct 'P' cannot implement trait 'T'"
    )
    assertRejects(
        "trait G<T> { var x: Int = 1 }\nfun main(): Int = 0\n",
        "a generic trait cannot declare stored fields"
    )
    assertRejects(
        "trait T { var x: Int }\nclass C(val x: Int) : T\nfun main(): Int = 0\n",
        "does not implement property 'T.x'"
    )
    assertRejects(
        "trait T { val x: Int }\nclass C(val x: Long) : T\nfun main(): Int = 0\n",
        "property 'x' has type Long, but 'T' needs Int"
    )
    assertRejects("trait T { fun f(): Int }\nclass C : T { fun f(): Int = 1 }\nfun main(): Int = 0\n", "override")
}
