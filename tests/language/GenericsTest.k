// Ported from tests/compiler/generics_collections.cpp: generics and collection
// runtime behaviour.

package language.generics

import kit.collection.*
import kit.core.*
import kit.test.*

private fun errorOf(body: () -> Unit): String = assertThrows(body).message

// --- generics classes, interfaces and functions ---

trait GBGetter<T> {
    fun getValue(): T
}

class GBHolder<T>(var value: T) : GBGetter<T> {
    override fun getValue(): T = value
    fun <U> pairWith(other: U): (first: T, second: U) = (value, other)
}

class GBLabeledHolder<T>(var value: T, val label: String) : GBGetter<T> {
    override fun getValue(): T = value
    fun <U> pairWith(other: U): (first: T, second: U) = (value, other)
}

class GBNode<T>(val item: T, var next: GBNode<T>?)

fun <T> gbIdentity(x: T): T = x

fun <A, B> gbSwap(p: (first: A, second: B)): (first: B, second: A) = (p.second, p.first)

fun <T : GBGetter<Int>> gbDoubleVal(g: T): Int = g.getValue() * 2

fun gbSumNodes(head: GBNode<Int>?): Int {
    var cur = head
    var total = 0
    while (cur != null) {
        total += cur.item
        cur = cur.next
    }
    return total
}

private fun genericsBasicsScore(): Int {
    val a = gbIdentity(10)
    val b = gbIdentity<String>("hi").length
    val h = GBLabeledHolder(21, "ans")
    val g: GBGetter<Int> = h
    val p = h.pairWith("kit")
    val sp = gbSwap(p)
    val d = gbDoubleVal(h)
    val list = GBNode(3, GBNode(4, GBNode(5, null)))
    return a * 10000 + b * 1000 + g.getValue() * 10 + sp.first.length + sp.second + d + gbSumNodes(list)
}

@Test
fun genericsClassesInterfacesFunctions() {
    assertThat(genericsBasicsScore()).isEqualTo(10 * 10000 + 2 * 1000 + 21 * 10 + 3 + 21 + 42 + 12)
}

// --- hashCode() is not implemented ---

class Item
enum class Color { Red, Green }
enum class Own {
    A;
    override fun hashCode(): ULong = 5uL
}

fun <T> hcGeneric(x: T): ULong = hashOf(x)

private fun hashCodeScore(): Int {
    val none: Item? = null
    val set = HashSet<Color>()
    set.add(Color.Red)
    set.add(Color.Green)
    var r = 0
    if (hashOf(none) == 0uL && hcGeneric(none) == 0uL) r += 1
    if (hashOf(Color.Green) == 1uL && hcGeneric(Color.Green) == 1uL && Color.Green.hashCode() == 1uL) r += 10
    if (set.contains(Color.Green) && set.size() == 2 && hashOf(Own.A) == 5uL && hcGeneric(Own.A) == 5uL) r += 100
    if (Item().toString() == "language.generics.Item") r += 1000
    return r
}

@Test
fun hashCodeNotImplemented() {
    assertThat(hashCodeScore()).isEqualTo(1111)
    val item = "hashCode() is not implemented for language.generics.Item"
    assertThat(errorOf { hashOf(Item()) }).contains(item)
    assertThat(errorOf { hcGeneric(Item()) }).contains(item)
    assertThat(errorOf { Item().hashCode() }).contains(item)
    assertThat(errorOf { HashSet<Item>().add(Item()) }).contains(item)
    assertThat(errorOf { hashOf(Array<Int>(1)) }).contains("hashCode() is not implemented for Array")
}

// --- Any.equals / Any.hashCode ---

trait AShape
class ACircle(val r: Int) : AShape {
    operator fun equals(other: ACircle): Boolean = r == other.r
    override fun hashCode(): ULong = r.toULong()
}

trait ABase
class ABaseImpl : ABase
class ANamed(val name: String) : ABase {
    operator fun equals(other: ANamed): Boolean = name == other.name
    override fun hashCode(): ULong = name.hashCode()
}
class APlain

private fun anyEqualsScore(): Int {
    var r = 0
    val a: AShape = ACircle(2)
    val b: AShape = ACircle(2)
    if (a == b && a != ACircle(3) && a.equals(b) && a.hashCode() == 2uL) r += 1
    val c: ABase = ANamed("n")
    if (c == ANamed("n") && ABaseImpl() != c) r += 2
    val s: Any = "te" + "xt"
    if (s == "text" && "text" == s && s.hashCode() == "text".hashCode()) r += 4
    if (ANamed("n") != "n" && "n" != ANamed("n")) r += 8
    val xs: Any = Array<Int>(1)
    if (xs == xs && xs != Array<Int>(1)) r += 16
    val p = APlain()
    val pa: Any = p
    if (p === pa && p.equals(pa) && !p.equals(APlain())) r += 32
    when (a) {
        ACircle(2) -> r += 64
        else -> {}
    }
    return r
}

@Test
fun anyEqualsAndHashCode() {
    assertThat(anyEqualsScore()).isEqualTo(127)
}

// --- NaN equality ---

fun <T> nanSame(a: T, b: T): Boolean = a == b

private fun nanEqualityScore(): Int {
    val nan = 0.0 / 0.0
    val xs = ArrayList<Double>()
    xs.add(nan)
    val set = HashSet<Double>()
    set.add(nan)
    set.add(nan)
    set.add(0.0)
    var r = 0
    if (nan != nan) r += 1
    if (nanSame(nan, nan) && !nanSame(nan, 1.0) && nanSame(0.0, -0.0)) r += 2
    if (xs.contains(nan)) r += 4
    if (set.size() == 2 && set.contains(nan) && set.contains(-0.0)) r += 8
    return r
}

@Test
fun nanEquality() {
    assertThat(nanEqualityScore()).isEqualTo(15)
}

// --- content equality of tuples and std collections ---

fun contentList(a: String, b: String): ArrayList<String> {
    val l = ArrayList<String>()
    l.add(a)
    l.add(b)
    return l
}

private fun stdContentEqualityScore(): Int {
    var r = 0
    if (("a", 1) == ("a", 1) && ("a", 1) != ("a", 2)) r += 1
    val a = contentList("x", "y")
    val b: List<String> = contentList("x", "y")
    if (a == b && b == a && a != contentList("y", "x") && a !== b && a.hashCode() == b.hashCode()) r += 2
    val s = HashSet<Int>()
    val t = HashSet<Int>()
    for (i in 0 until 20) s.add(i)
    for (i in 0 until 20) t.add(19 - i)
    if (s == t && s.hashCode() == t.hashCode()) r += 4
    t.remove(3)
    if (s != t) r += 8
    val m = HashMap<String, String>()
    val n = HashMap<String, String>()
    m["k"] = "v"
    n["k"] = "v"
    val view: Map<String, String> = n
    if (m == view && m.hashCode() == view.hashCode()) r += 16
    n["k"] = "w"
    if (m != n) r += 32
    val keys = HashMap<(a: Int, b: Int), String>()
    keys[(1, 2)] = "found"
    val nested = HashSet<List<String>>()
    nested.add(a)
    if (keys.containsKey((1, 2)) && nested.contains(b)) r += 64
    val any: Any = a
    if (any == b && a != s) r += 128
    return r
}

@Test
fun stdContentEquality() {
    assertThat(stdContentEqualityScore()).isEqualTo(255)
}

// --- ArrayList ---

fun sumList(xs: List<Int>): Int {
    var s = 0
    for (x in xs) s += x
    return s
}

private fun arrayListScore(): Int {
    val ints: MutableList<Int> = ArrayList()
    for (i in 1..20) ints.add(i)
    ints[0] = 100
    ints[1] += 50
    ints[2]++
    val removed = ints.removeAt(19)
    val has100 = if (ints.contains(100)) 1 else 0
    val idx52 = ints.indexOf(52)

    val strs = arrayListOf<String>()
    strs.add("alpha")
    strs.add("beta")
    strs.addAt(1, "mid")
    val popped = strs.pop()
    var strLen = 0
    for (s in strs) strLen += s.length

    val nested = ArrayList<ArrayList<Int>>()
    val inner = ArrayList<Int>()
    inner.add(7)
    inner.add(8)
    nested.add(inner)
    val nestedSum = nested[0][0] + nested[0][1]

    val total = sumList(ints)
    ints.clear()
    val cleared = if (ints.isEmpty() && strs.size() == 2 && popped == "beta") 1 else 0
    return total * 10000 + removed * 100 + strLen + nestedSum + has100 + idx52 + cleared
}

@Test
fun collectionsArrayListCapacity() {
    val items = ArrayList<String>.withCapacity(2)
    assertThat(items.size()).isEqualTo(0)
    items.add("a")
    items.add("c")
    items.addAt(1, "b")
    assertThat(items.size()).isEqualTo(3)
    assertThat(items[1]).isEqualTo("b")
    assertThat(items[2]).isEqualTo("c")

    val empty = ArrayList<Int>.withCapacity(0)
    empty.addAt(0, 7)
    empty.add(9)
    assertThat(empty[0]).isEqualTo(7)
    assertThat(empty[1]).isEqualTo(9)
    val error = assertThrows { ArrayList<Int>.withCapacity(-1) }
    assertThat(error is IllegalArgumentException).isEqualTo(true)
}

@Test
fun collectionsArrayList() {
    assertThat(arrayListScore()).isEqualTo(340 * 10000 + 20 * 100 + 8 + 15 + 1 + 1 + 1)
}

// --- HashMap ---

enum class PaletteColor { Red, Green, Blue }

class IntBox(var value: Int)

class MapKey(val id: Int) {
    override fun hashCode(): ULong = (id * 31).toULong()
}

fun mapLookup(m: Map<String, String>, k: String): String = m.getOrDefault(k, "none")

private fun hashMapScore(): Int {
    val m: MutableMap<String, String> = HashMap()
    for (i in 0 until 40) {
        val k = "k" + stringOf(i)
        val v = "v" + stringOf(i * 10)
        m[k] = v
    }
    val old = m.put("k5", "five")
    for (i in 0 until 20) {
        m.remove("k" + stringOf(i * 2))
    }
    m["k0"] = "zero"
    m["k2"] = "two"

    var ok = 0
    if (old == "v50") ok += 1
    if (m["k5"] == "five") ok += 2
    if (m["k0"] == "zero") ok += 4
    if (m["k4"] == null) ok += 8
    if (mapLookup(m, "k39") == "v390") ok += 16
    if (mapLookup(m, "missing") == "none") ok += 32
    if (m.size() == 22 && m.keys().size() == 22 && m.values().size() == 22) ok += 64

    val im = hashMapOf<Int, IntBox>()
    for (i in 0 until 30) im[i] = IntBox(i * i)
    val sq = im[12]?.value ?: -1

    val em = HashMap<PaletteColor, String>()
    em[PaletteColor.Red] = "r"
    em[PaletteColor.Blue] = "b"
    if (em[PaletteColor.Red] == "r" && em[PaletteColor.Green] == null) ok += 128

    val k1 = MapKey(7)
    val km = HashMap<MapKey, String>()
    km[k1] = "seven"
    if (km[k1] == "seven") ok += 256

    m.clear()
    if (m.isEmpty()) ok += 512

    return ok * 1000 + sq
}

@Test
fun collectionsHashMap() {
    assertThat(hashMapScore()).isEqualTo((1 + 2 + 4 + 8 + 16 + 32 + 64 + 128 + 256 + 512) * 1000 + 144)
}

// --- generic virtual methods ---

trait GVSource<T> {
    fun get(): T
    fun <R> map(f: (T) -> R): R = f(get())
    fun <R> twice(r: R): ArrayList<R>
}

trait GVNamed<T> : GVSource<T>

class GVInts(val n: Int) : GVNamed<Int> {
    override fun get(): Int = n
    override fun <A> twice(r: A): ArrayList<A> {
        val out = ArrayList<A>()
        out.add(r)
        out.add(r)
        return out
    }
}

class GVLoud : GVNamed<Int> {
    override fun get(): Int = 2
    override fun <R> map(f: (Int) -> R): R = f(100)
    override fun <B> twice(r: B): ArrayList<B> {
        val out = ArrayList<B>()
        out.add(r)
        out.add(r)
        out.add(r)
        return out
    }
}

class GVText<T>(val value: T) : GVNamed<T> {
    override fun get(): T = value
    override fun <R> twice(r: R): ArrayList<R> = ArrayList<R>()
}

trait GVShape {
    fun <U> pick(a: U, b: U): U
    fun <U> tag(a: U): Int = 1
    fun <U> callTag(a: U): Int = tag(a)
}

class GVFirst : GVShape {
    override fun <V> pick(a: V, b: V): V = a
}

class GVSecond : GVShape {
    override fun <W> pick(a: W, b: W): W = b
    override fun <W> tag(a: W): Int = 11
}

fun gvUse(s: GVSource<Int>): Int =
    s.map { it * 3 } + s.map { "x$it" }.length + s.twice(1).size() + s.twice("a").size()

fun gvShape(s: GVShape): Int =
    s.pick(3, 4) * 1000 + s.pick("a", "bb").length * 100 + s.tag(0) + s.callTag("z")

private fun genericVirtualMethodsScore(): Int {
    var sum = 0
    val sources = ArrayList<GVSource<Int>>()
    sources.add(GVInts(7))
    sources.add(GVLoud())
    sources.add(GVText<Int>(1))
    for (i in 0 until 3000) sum += gvUse(sources[i % 3])
    val t = GVText<String>("abc")
    sum += t.map { it.length }
    return if (gvShape(GVFirst()) == 3102 && gvShape(GVSecond()) == 4222) sum else -1
}

@Test
fun genericVirtualMethods() {
    val ints = 21 + 2 + 2 + 2
    val loud = 300 + 4 + 3 + 3
    val text = 3 + 2 + 0 + 0
    assertThat(genericVirtualMethodsScore()).isEqualTo(1000 * (ints + loud + text) + 3)
}

// --- generic virtual List defaults ---

class GVThree : List<Int> {
    override fun size(): Int = 3
    override fun get(index: Int): Int = index + 1
    override fun isEmpty(): Boolean = false
    override fun contains(element: Int): Boolean = indexOf(element) >= 0
    override fun indexOf(element: Int): Int = indexOfFirst({ it == element })
    override fun hashCode(): ULong = 3UL
    override fun <R, error E = {}> map(transform: (Int) -> E!R): E!List<R> {
        val out = ArrayList<R>()
        out.add(try transform(100))
        return out
    }
}

fun gvTotal(l: List<Int>): Int = l.fold(0) { a, b -> a + b }

private fun genericVirtualListScore(): Int {
    val l: List<Int> = GVThree()
    val mapped = l.map { it * 2 }.map { "v$it" }
    var sum = gvTotal(l) * 1000 + mapped.get(0).length * 100 + mapped.size() * 10
    if (l.contains(2) && l.all { it > 0 } && l.none { it > 3 }) sum += l.filter { it > 1 }.size()
    return sum
}

@Test
fun genericVirtualListDefaults() {
    assertThat(genericVirtualListScore()).isEqualTo(6000 + 400 + 10 + 2)
}

// Ported from integration/generics.cpp (generics_containers): sums over generic containers.
@Test
fun genericsContainerSums() {
    val ints = ArrayList<Int>()
    for (i in 0 until 100) ints.add(i)
    var sum = 0
    for (x in ints) sum += x
    assertThat(sum).isEqualTo(4950)
    val bools = ArrayList<Boolean>()
    for (i in 0 until 11) bools.add(i % 2 == 0)
    var count = 0
    for (b in bools) if (b) count++
    assertThat(count).isEqualTo(6)
}

// Ported from integration/generics.cpp (generics_default_and_nullable_params): defaults and nullable parameters.
@Test
fun genericsDefaultsAndNullableParams() {
    val nothing: Int? = null
    assertThat(nothing ?: 0).isEqualTo(0)
    val some: Int? = 3
    assertThat(some ?: 0).isEqualTo(3)
    assertThat(gbIdentity<Int?>(7) ?: 0).isEqualTo(7)
}
