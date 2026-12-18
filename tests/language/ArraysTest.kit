// Ported from tests/compiler/arrays.cpp: array runtime behaviour.

package language.arrays

import kit.core.*
import kit.test.*

private fun errorOf(body: () -> Unit): String = assertThrows(body).message

class Item(val k: Int)

@Test
fun primitiveAndRefArrays() {
    val ints = Array<Int>(4)
    for (i in ints.indices) ints[i] = i * 10
    ints[2] += 5
    val post = ints[2]++
    val pre = ++ints[3]

    val longs = arrayOf<Long>(100L, 200L)
    val dbls = arrayOf<Double>(1.5, 2.5)
    val bools = arrayOf<Boolean>(true, false, true)
    val bytes = arrayOf<Byte>(-128, -1, 0, 127)
    val bsum = bytes[0].toInt() + bytes[1].toInt() + bytes[2].toInt() + bytes[3].toInt()

    val items = arrayOfNulls<Item>(3)
    items[0] = Item(11)
    items[2] = Item(22)
    var isum = 0
    for (it in items) isum += it?.k ?: 1

    val strs = arrayOf("a", "bc", "def")
    var slen = 0
    for (s in strs) slen += s.length

    val nested: Array<Array<Int>> = arrayOf(arrayOf<Int>(1, 2), arrayOf<Int>(3, 4))
    var nsum = 0
    for (row in nested) {
        for (v in row) nsum += v
    }

    var bcount = 0
    for (b in bools) if (b) bcount++

    val empty = arrayOf<Int>()
    val result = ints.size * 100000 + ints.lastIndex * 10000 + post * 100 + pre +
           (longs[0] + longs[1]).toInt() + (dbls[0] + dbls[1]).toInt() +
           bsum + isum + slen + nsum + bcount + empty.lastIndex
    // ints.size=4, ints.lastIndex=3, post=25, pre=31, longs=300, dbls=4, bsum=-2,
    // isum=34, slen=6, nsum=10, bcount=2, empty.lastIndex=-1
    assertThat(result).isEqualTo(4 * 100000 + 3 * 10000 + 25 * 100 + 31 + 300 + 4 - 2 + 34 + 6 + 10 + 2 - 1)
    assertThat(errorOf {
        val a = Array<Int>(2)
        assertThat(a[2]).isEqualTo(0)
    }).contains("out of bounds")
    assertThat(errorOf {
        val a = Array<Int>(-1)
        assertThat(a.size).isEqualTo(0)
    }).contains("negative")
}

private fun first(a: Array<Int>): Int = a[0]

@Test
fun primitiveArraySpellings() {
    // Primitive elements: annotations, constructors, literals and `is`.
    val a: Array<Int> = Array<Int>(2) { it + 5 }
    val b = arrayOf(1, 2)
    val c = Array(3) { it.toLong() }
    val d = Array<Char>(1) { 'a' }
    val x: Any = c
    val same = if (x is Array<Long> && x !is Array<Int>) 1000 else 0
    val e = arrayOf<Double>(1, 2)
    val z = Array<Long>(3)
    val result = same + first(a) + first(b) * 100 + c[2].toInt() * 10 + d[0].code + e[1].toInt() + z.size
    assertThat(result).isEqualTo(1000 + 5 + 100 + 20 + 97 + 2 + 3)
}

class Box(var x: Int)

private fun assignIndex(a: Array<Int>): Int {
    a[return 11] = 99
    return 0
}

private fun assignField(): Int {
    (return 22).x = 99
}

private fun incIndex(a: Array<Int>): Int {
    a[return 33]++
    return 0
}

private fun nullIf(c: Boolean): Box? = if (c) null else null

@Test
fun nothingTargetsAndNullEdgeCases() {
    // Nothing-typed assignment/incdec targets and null branches must lower to valid IR.
    val a = Array<Int>(1)
    val n = nullIf(true)
    val extra = if (n == null) 1 else 0
    assertThat(assignIndex(a) + assignField() + incIndex(a) + extra).isEqualTo(11 + 22 + 33 + 1)
}

private fun arrayViewSum(a: ReadOnlyArray<Int>): Int {
    var s = 0
    for (x in a) s += x
    return s
}

private fun <T> keepView(a: ReadOnlyArray<T>): ImmutableArray<T> = a.toImmutableArray()

private fun viewKind(x: Any): String = when (x) {
    is ImmutableArray<Int> -> "immutable"
    is Array<Int> -> "mutable"
    else -> "other"
}

private fun viewOver(a: ReadOnlyArray<Int>) = "view"
private fun viewOver(a: ImmutableArray<Int>) = "immutable"

@Test
fun arrayViews() {
    assertThat(captureOutput {
        val m = arrayOf(1, 2, 3)
        val i = ImmutableArray<Int>(3) { it * 10 }
        println(arrayViewSum(m) + arrayViewSum(i))
        println(viewKind(m))
        println(viewKind(i))
        println(viewOver(m))
        println(viewOver(i))
        val a: Any = i
        println(a is ReadOnlyArray<Int>)
        println(a is ReadOnlyArray<Long>)
        println((a as? Array<Int>) == null)

        val copy = m.toImmutableArray()
        val view: ReadOnlyArray<Int> = m
        m[0] = 100
        println(copy[0])
        println(view[0])
        println(keepView(i) === i)
        println(keepView(view) === view)
        val back = i.toArray()
        back[1] = 7
        println(back[1] + i[1])

        val raw = Array<Byte>(2)
        raw[0] = (-1).toByte()
        val frozen = raw.unsafeFreeze()
        val same: Any = raw
        println(frozen[0].toInt())
        println(same === frozen)
        println(keepView(arrayOf<String?>("x", null))[1])
        val none: Array<Int>? = null
        println(none?.toImmutableArray() == null)
        println(ImmutableArray<Long>(2)[1])
    }).isEqualTo(
        "36\nmutable\nimmutable\nview\nimmutable\ntrue\nfalse\ntrue\n1\n100\n" +
        "true\nfalse\n17\n-1\ntrue\nnull\ntrue\n0\n"
    )
}

@Test
fun arrayViewReading() {
    assertThat(captureOutput {
        val bytes = "ok".toByteArray()
        val frozen = bytes.toImmutableArray()
        val view: ReadOnlyArray<UByte> = bytes
        println(try! stringFromBytes(frozen, frozen.size))
        println(try! stringFromBytes(view, view.size))
        println(isValidUtf8(frozen, 0, frozen.size))
    }).isEqualTo("ok\nok\ntrue\n")
}
