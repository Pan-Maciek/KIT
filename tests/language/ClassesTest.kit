// Ported from tests/compiler/classes.cpp: class runtime behaviour.

package language.classes

import kit.core.*
import kit.test.*

class Vec2(val x: Int, var y: Int) {
    val sum = x + y
    var scaled: Int = sum * 2
    init {
        scaled += 1
    }
    fun dot(other: Vec2): Int = x * other.x + this.y * other.y
    fun shift(dx: Int, dy: Int) {
        y += dy
        scaled = (x + y) * 2
        bump(dx)
    }
    fun bump(d: Int) {
        this.scaled += d
    }
    fun total() = dot(this) + scaled
}

@Test
fun basicAndMethods() {
    val a = Vec2(3, 4)
    val b = Vec2(1, 2)
    val before = a.sum * 1000 + a.scaled  // 7*1000 + 15 = 7015
    a.shift(5, 2)                         // y=6, scaled=(3+6)*2+5=23
    val result = before * 10000 + a.dot(b) * 100 + a.total()  // dot=15, total=68
    assertThat(result).isEqualTo(7015 * 10000 + 15 * 100 + 68)
}

private fun makeA(v: Int): A = A(B(v))

class A(val b: B) {
    val doubled = b.n * 2
    fun read() = doubled + b.back(this)
}

class B(val n: Int) {
    fun back(a: A): Int = a.doubled + n
}

@Test
fun forwardAndMutualRefs() {
    assertThat(makeA(10).read()).isEqualTo(20 + 20 + 10)
}

class Counter(var n: Int) {
    fun step(): Int {
        n += 3
        val old = n++
        val nw = ++this.n
        return old * 100 + nw
    }
}

@Test
fun propertyIncdecAndCompound() {
    val c = Counter(1)
    val r = c.step()     // n: 1 -> 4, old=4 (n=5), nw=6 (n=6) -> 406
    c.n *= 2             // n = 12
    val p = c.n--        // p=12, n=11
    assertThat(r * 10000 + p * 100 + c.n).isEqualTo(406 * 10000 + 12 * 100 + 11)
}
