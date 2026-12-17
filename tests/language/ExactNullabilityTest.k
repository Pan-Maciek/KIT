// Ported from tests/compiler/exact_nullability.cpp: uninitialized non-null field reads.

package language.exact_nullability

import kit.core.*
import kit.test.*

class N(val v: Int)
class H {
    val early: Int = peek(this)
    val n: N = N(1)
}
fun peek(h: H): Int { val x = h.n; return 7 }

@Test
fun uninitializedFieldRead() {
    // A non-null field read before the constructor stored it (docs/language/nullability.md N4).
    val e = assertThrows { val x = H().early }
    assertThat(e.message).contains("uninitialized non-null value in 'field.load.ref'")
    assertThat(e.stackTrace).contains("language.exact_nullability.peek (")
    assertThat(e.stackTrace).contains("ExactNullabilityTest.k:13:")
}

trait Show { fun show() }
class Derived : Show {
    init { show() }
    val name: String = "x"
    override fun show() { val s: String = name; println(s) }
}

@Test
fun uninitializedFieldReadInBaseInitializer() {
    // Also when the value is never used, and through a virtual call from a base initializer.
    val e = assertThrows { val d = Derived() }
    assertThat(e.message).contains("uninitialized non-null value in 'field.load.ref'")
    assertThat(e.stackTrace).contains("language.exact_nullability.Derived::show")
}

class HotN(val v: Int)
class HotH(look: Boolean) {
    val early: Int = if (look) peek(this) else 0
    val n: HotN = HotN(1)
}
fun peek(h: HotH): Int = h.n.v

@Test
fun uninitializedFieldReadHot() {
    // The check holds in optimized code that only ever saw initialized objects.
    val e = assertThrows {
        val done = HotH(false)
        var sum = 0
        for (i in 0 until 200000) sum += peek(done)
        val result = sum + HotH(true).early
        assertThat(result).isEqualTo(0)
    }
    assertThat(e.message).contains("uninitialized non-null value in 'field.load.ref'")
    assertThat(e.stackTrace).contains("language.exact_nullability.peek (")
    assertThat(e.stackTrace).contains("ExactNullabilityTest.k:44:")
}
