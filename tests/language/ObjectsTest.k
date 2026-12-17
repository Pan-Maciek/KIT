package language.objects

import kit.core.*
import kit.test.*

class Fields {
    var flag = false
    var byte: UByte = 0u
    var number = 0
    var wide = 0L
    var real = 0.0
    var link: Fields? = null
    var text = ""
}

@Test
fun mixedFieldStorage() {
    val f = Fields()
    assertThat(!f.flag && f.byte.toInt() == 0 && f.number == 0 && f.wide == 0L && f.real == 0.0 && f.link == null).isTrue()
    f.flag = true
    f.byte = 513.toUByte()
    f.number = -7
    f.wide = -9223372036854775807L - 1L
    f.real = 2.5
    f.link = f
    f.text = "hello"
    assertThat(f.flag).isTrue()
    assertThat(f.byte.toInt()).isEqualTo(1)
    assertThat(f.number).isEqualTo(-7)
    assertThat(f.wide).isEqualTo(-9223372036854775807L - 1L)
    assertThat(f.real).isEqualTo(2.5)
    assertThat(f.link === f).isTrue()
    assertThat(f.text.length).isEqualTo(5)
}

@Test
fun arrayElementWidths() {
    val ints = arrayOf<Int>(-2147483647 - 1)
    val longs = arrayOf<Long>(9223372036854775807L)
    assertThat(longs[0] + ints[0].toLong()).isEqualTo(9223372034707292159L)
    val doubles = arrayOf<Double>(-0.25)
    assertThat(doubles[0]).isEqualTo(-0.25)
    val flags = Array<Boolean>(2)
    flags[1] = true
    assertThat(!flags[0] && flags[1]).isTrue()
    val bytes = arrayOf<UByte>(255u, 128u)
    assertThat(bytes[0].toInt() + bytes[1].toInt()).isEqualTo(383)
    assertThat(Array<Int>(0).size).isEqualTo(0)
    val refs = arrayOfNulls<Fields>(2)
    refs[1] = Fields()
    refs[1]!!.number = 9
    assertThat(refs[0] == null && refs[1]!!.number == 9).isTrue()
}

trait Named { fun tag(): Int }
trait Described : Named { fun score(mul: Int): Int }
trait Kinded {
    fun kind(): Int
    fun bonus(): Int = 7
}

class Sub(val id: Int, val label: String, val extra: Int) : Kinded, Described {
    override fun kind(): Int = id + extra
    override fun tag(): Int = label.length
    override fun score(mul: Int): Int = kind() * mul
}

private fun dispatch(k: Kinded, n: Named, d: Described): Int =
    k.kind() + k.bonus() + n.tag() + d.score(4)

private fun castString(x: Any): String = x as String

@Test
fun interfaceDispatchAndCasts() {
    val s = Sub(7, "hello", 3)
    val k: Kinded = s
    val absent: Kinded? = null
    assertThat(dispatch(k, s, s)).isEqualTo(62)
    assertThat(k is Sub && k is Described && !(absent is Sub)).isTrue()
    assertThat((k as Sub) === s).isTrue()
    assertThrows { castString(k) }
}

private var root: Fields? = null
private var globalByte: UByte = 0u
private var enabled = false
private var wide = 0L
private var real = 0.0
private var total = 0

private fun initializeGlobals() {
    root = Fields()
    root!!.number = 77
    globalByte = 300.toUByte()
    enabled = true
}

@Test
fun globalsSurviveAllocation() {
    initializeGlobals()
    for (i in 0 until 50) Fields()
    wide = 5L
    real = 2.5
    total = root!!.number + globalByte.toInt()
    if (enabled) total += wide.toInt() + real.toInt()
    assertThat(total).isEqualTo(128)
}

trait Getter<T> { fun get(): T }
class Box<T>(val value: T) : Getter<T> {
    override fun get(): T = value
}
class IntBox(val value: Int, val extra: Int) : Getter<Int> {
    override fun get(): Int = value + extra
}
class PairBox<T, U>(val first: T, val second: U) : Getter<T> {
    override fun get(): T = first
}

private fun <G : Getter<Int>> bounded(g: G): Int = g.get()
private fun <T> read(g: Getter<T>): T = g.get()

@Test
fun genericInterfaceDispatch() {
    val a = Box(10)
    val b = IntBox(100, 1000)
    val c = PairBox(10000, 0.5)
    val sum = bounded(a) + bounded(b) + bounded(c) + read(b) + read(c)
    assertThat(sum + (read(Box(0.5)) * 2.0).toInt()).isEqualTo(22211)
}
