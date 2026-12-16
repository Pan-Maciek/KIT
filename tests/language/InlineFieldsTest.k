// Ported from tests/compiler/inline_fields.cpp: inline primitive array runtime,
// bounds checks and GC behaviour.

package language.inline_fields

import kit.core.*
import kit.test.*

private fun errorOf(body: () -> Unit): String = assertThrows(body).message

class InlineBoundsA(n: Int) {
    private inline val a = Array<Int>(n)
    fun at(i: Int): Int = a[i]
}

@Test
fun inlineArrayBounds() {
    assertThat(errorOf { InlineBoundsA(3).at(3) }).contains("out of bounds")
    assertThat(errorOf { InlineBoundsA(3).at(-1) }).contains("out of bounds")
    assertThat(errorOf { InlineBoundsA(-1).at(0) }).contains("negative")
}

class InlineGcCell(id: Int, n: Int) {
    val tag: Int = id
    private inline val v = Array<Int>(n) { i -> id * 100 + i }
    fun check(): Int {
        var s = 0
        for (i in v.indices) {
            if (v[i] != tag * 100 + i) return -1
            s += 1
        }
        return s
    }
}

@Test
fun inlineArrayGc() {
    val keep = Array<InlineGcCell?>(64) { null }
    val last = Array<Int>(64) { -1 }
    var total = 0
    var expected = 0
    for (round in 0 until 3000) {
        keep[round % 64] = InlineGcCell(round % 64, round % 17)
        last[round % 64] = round
        if (round % 50 == 0) {
            for (j in 0 until 64) {
                val x = keep[j]
                if (x != null) {
                    val r = x.check()
                    if (r < 0) return
                    total += r
                    expected += last[j] % 17
                }
            }
        }
    }
    val result = if (total == expected && total > 0) 1 else 0
    assertThat(result).isEqualTo(1)
}

class InlineBytes(val tag: Int, n: Int) {
    val extra: Long = 7L
    private inline val data = Array<UByte>(n) { i -> (i * 3).toUByte() }
    fun count(): Int = data.size
    fun last(): Int = data.lastIndex
    fun put(i: Int, v: Int) { data[i] = v.toUByte() }
    fun sum(): Int {
        var s = 0
        for (b in data) s += b.toInt()
        return s
    }
    fun indexSum(): Int {
        var s = 0
        for (i in data.indices) s += i
        return s
    }
    fun extraPlusTag(): Long = extra + tag.toLong()
}

class InlineInts(n: Int) {
    private inline val a = Array<Int>(n)
    fun fill() { for (i in 0 until a.size) a[i] = i * i; a[0] += 5; a[1]++ }
    fun at(i: Int): Int = a[i]
}

class InlineDoubles(val label: Int, n: Int) {
    private inline val d = Array<Double>(n) { i -> i.toDouble() / 2.0 }
    fun sum(): Double { var s = 0.0; for (x in d) s += x; return s }
}

class InlineFrozen(n: Int) {
    val k: Int = n
    private inline val a: ImmutableArray<UByte> = ImmutableArray<UByte>(n) { i -> (i + 1).toUByte() }
    fun total(): Int { var s = 0; for (x in a) s += x.toInt(); return s + a.size * 1000 + a.lastIndex }
}

@Test
fun inlineArrayRuntime() {
    assertThat(captureOutput {
        val b = InlineBytes(1, 10)
        b.put(2, 100)
        println(b.count())
        println(b.last())
        println(b.sum())
        println(b.indexSum())
        println(b.extraPlusTag())
        val c = InlineInts(5)
        c.fill()
        println(c.at(0) + c.at(1) + c.at(4))
        println(InlineDoubles(3, 5).sum())
        println(InlineFrozen(4).total())
        println(InlineBytes(0, 0).count())
    }).isEqualTo("10\n9\n229\n45\n8\n23\n5.0\n4013\n0\n")
}
