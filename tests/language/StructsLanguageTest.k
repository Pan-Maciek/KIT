// Runtime behaviour of structs and byrefs, ported from tests/integration/structs.cpp.

package language.structs_language

import kit.collection.*
import kit.core.*
import kit.test.*

struct Point(var x: Int, var y: Int) {
    fun sum(): Int = x + y
    fun bump() {
        x++
        this.y += 10
    }
    fun moved(dx: Int): Point = Point(x + dx, y)
}

// ---- reference fields ------------------------------------------------------

class RefNode(val v: Int) { override fun hashCode(): ULong = v.toULong() }
struct RefNamed(var name: String, var n: Int, var node: RefNode?)
struct RefOuter(var a: RefNamed, var tag: Int)
class RefHolder(var item: RefNamed, var maybe: RefNamed?)
fun refLabel(i: Int): String = "s" + i.toString()

@Test
fun referenceFields() {
    var x = RefNamed(refLabel(1), 3, RefNode(7))
    var o = RefOuter(x, 1)
    val arr = Array<RefNamed>(3) { RefNamed(refLabel(it), it, null) }
    val list = ArrayList<RefNamed>()
    for (i in 0 until 300) list.add(RefNamed(refLabel(i), i, RefNode(i)))
    val set = HashSet<RefNamed>()
    set.add(RefNamed(refLabel(5), 5, null))
    val any: Any = x
    val f = { x.name.length + o.a.n }
    val h = RefHolder(RefNamed(refLabel(9), 9, null), null)
    var bits = 0L
    if (x == RefNamed(refLabel(1), 3, x.node)) bits += 1L          // String content, Node identity
    if (x != RefNamed(refLabel(1), 3, RefNode(7))) bits += 2L
    if (x.hashCode() == RefNamed(refLabel(1), 3, x.node).hashCode()) bits += 4L
    if (set.contains(RefNamed(refLabel(5), 5, null))) bits += 8L
    if ((any as RefNamed).name == "s1" && any is RefNamed) bits += 16L
    if (arr[2].name == "s2" && arr[1].node == null) bits += 32L
    if (h.maybe == null && h.item.name == "s9") bits += 64L
    h.maybe = x
    arr[0].name = refLabel(40)                                     // through a byref into the array
    ref var r = h.item
    r.node = RefNode(11)                                           // through a byref into the object
    var sum = 0L
    for (n in list) sum += (n.node!!.v + n.name.length).toLong()
    val result: Long = bits * 1000000L + sum * 10L +
        (f() + arr[0].name.length + h.item.node!!.v + h.maybe!!.n).toLong()
    assertThat(result).isEqualTo(127459422L)
}

// Young strings stored into structs that live in old objects and arrays: the
// stores (whole structs, and single fields through byrefs) mark cards, so the
// young collections that follow keep the strings.
struct AgeEntry(var key: String, var value: String?)
class AgeTable(var first: AgeEntry, var count: Int)

@Test
fun referenceFieldsOldToYoung() {
    val entries = Array<AgeEntry>(64) { AgeEntry("k" + it.toString(), null) }
    val table = AgeTable(AgeEntry("first", null), 0)
    var junk = 0
    for (round in 0 until 4) {
        for (i in 0 until 2000) junk += ("garbage" + i.toString()).length  // ages the array and the table
        for (i in 0 until 64) {
            if (i % 2 == 0) entries[i] = AgeEntry("e" + i.toString(), "v" + round.toString())
            else entries[i].value = "w" + round.toString()
        }
        table.first = AgeEntry("t" + round.toString(), "x")
        ref var f = table.first
        f.value = "y" + round.toString()
    }
    for (i in 0 until 4000) junk += ("more" + i.toString()).length
    var total = 0L
    for (e in entries) total += (e.key.length + e.value!!.length).toLong()
    val result: Long = total * 100L +
        (table.first.key.length + table.first.value!!.length).toLong() + (junk - junk).toLong()
    assertThat(result).isEqualTo(31004L)
}

// Only in-place field writes through byrefs (`ref.store.ref`), so no whole-struct
// store marks the card for them.
struct IpEntry(var key: String, var value: String?)

@Test
fun referenceFieldsInPlaceOldToYoung() {
    val entries = Array<IpEntry>(64) { IpEntry("k" + it.toString(), null) }
    var junk = 0
    for (round in 0 until 4) {
        for (i in 0 until 2000) junk += ("garbage" + i.toString()).length  // ages the array
        for (i in 0 until 64) entries[i].value = "w" + round.toString()
        ref var e = entries[63]
        e.key = "z" + round.toString()
    }
    for (i in 0 until 4000) junk += ("more" + i.toString()).length
    var total = 0L
    for (e in entries) total += (e.key.length + e.value!!.length).toLong()
    val result: Long = total + (junk - junk).toLong()
    assertThat(result).isEqualTo(309L)
}

// ---- generic structs -------------------------------------------------------

struct GsPair<A, B>(var first: A, var second: B) {
    fun swapped(): GsPair<B, A> = GsPair(second, first)
    fun setFirst(a: A) { first = a }
}
struct GsPoint(var x: Int, var y: Int)
struct GsLine(val from: GsPair<Int, Int>, val to: GsPair<Byte, Long>)
class GsHolder<T>(var p: GsPair<T, Int>)
fun <T> gsDup(x: T): GsPair<T, T> = GsPair(x, x)
fun <T> gsFirstOf(p: GsPair<T, T>): T = p.first

@Test
fun genericStructs() {
    var total = 0L
    // arrays of generic structs, with references inside
    val arr = Array<GsPair<String, Int>>(50) { GsPair("s" + it.toString(), it) }
    for (round in 0 until 3) {
        for (i in 0 until 2000) total += ("g" + i.toString()).length.toLong() - ("g" + i.toString()).length.toLong()
        for (i in 0 until 50) arr[i].first = "r" + round.toString() + "x" + i.toString()
    }
    for (p in arr) total += (p.first.length + p.second).toLong()                    // (10*4 + 40*5) + 1225 = 1465
    // a non-generic struct holding instantiations
    val l = GsLine(GsPair(1, 2), GsPair(3.toByte(), 4000000000L))
    total += (l.from.first + l.from.second + l.to.first.toInt()).toLong() + l.to.second  // 6 + 4e9
    // class fields and generic functions
    val h = GsHolder<String>(GsPair("abc", 7))
    h.p.second += 1
    total += (h.p.first.length + h.p.second).toLong()                               // 11
    val d = gsDup(GsPoint(5, 6))
    total += (gsFirstOf(d).x + d.second.y).toLong()                                 // 11
    // equality, hashing and boxing
    val a = GsPair("k", 1)
    val b = GsPair("k" + "", 1)
    if (a == b) total += 100L
    if (a.hashCode() == b.hashCode()) total += 200L
    val any: Any = a
    val anyB: Any = b
    if (any == anyB) total += 2000L
    if (any is GsPair<String, Int>) total += 1000L
    val back = any as GsPair<String, Int>
    total += back.second.toLong()                                                   // 1
    // methods that mutate, captures, optionals
    var m = GsPair(1, "x")
    m.setFirst(41)
    val f = { m.first + 1 }
    total += f().toLong()                                                           // 42
    val o: GsPair<Int, Int>? = if (total > 0L) GsPair(9, 10) else null
    total += (o?.second ?: 0).toLong()                                              // 10
    assertThat(total).isEqualTo(4000004846L)
}

struct GnPair<A, B>(var first: A, var second: B)
struct GnTwice<T>(var both: GnPair<T, T>, var count: Int, var extra: T?)

@Test
fun genericStructNesting() {
    var total = 0L
    val ts = Array<GnTwice<String>>(20) {
        GnTwice(GnPair("a" + it.toString(), "b"), it, if (it % 2 == 0) null else "e")
    }
    for (round in 0 until 3) {
        for (i in 0 until 3000) total += ("junk" + i.toString()).length.toLong() * 0L
        for (i in 0 until 20) {
            ts[i].both.second = "bb" + round.toString()
            ts[i].extra = if (i % 2 == 0) "x" + round.toString() else null
        }
    }
    for (t in ts) total += (t.both.first.length + t.both.second.length + t.count + (t.extra?.length ?: 100)).toLong()
    // 10*2+10*3 + 20*3 + 190 + 10*2 + 10*100 = 50+60+190+20+1000 = 1320
    val ti = GnTwice(GnPair(1, 2), 3, 4)
    val tn = GnTwice(GnPair(1, 2), 3, null)
    total += (ti.both.first + ti.both.second + ti.count + (ti.extra ?: 0) + (tn.extra ?: 50)).toLong()   // 60
    val nested = GnPair(GnPair(1.toByte(), 2L), GnPair(3, 4))
    total += nested.first.second + nested.second.first.toLong()                                        // 5
    if (ti == GnTwice(GnPair(1, 2), 3, 4)) total += 1000L
    if (ti != tn) total += 2000L
    assertThat(total).isEqualTo(4385L)
}

// `call.t` on an instantiation calls the struct's generic equality functions with its arguments.
struct GcPair<A, B>(val first: A, val second: B)

@Test
fun genericStructsInCollections() {
    val m = HashMap<GcPair<String, Int>, Long>()
    for (i in 0 until 200) m[GcPair("k" + (i % 50).toString(), i % 3)] = i.toLong()
    var total = m.size().toLong() * 1000000L
    val probe = m[GcPair("k7", 1)] ?: -1L
    total += probe
    val xs = ArrayList<GcPair<Int, Double>>()
    for (i in 0 until 100) xs.add(GcPair(i, i.toDouble() * 0.5))
    var s = 0.0
    for (p in xs) s += p.second
    total += s.toLong() * 10L
    if (xs.contains(GcPair(3, 1.5))) total += 7L
    assertThat(total).isEqualTo(150024914L)
}

// ---- copies, places and layout views --------------------------------------

fun vcBumped(p: Point): Int {
    var q = p
    q.bump()
    return q.sum() * 100 + p.sum()
}

@Test
fun valuesAreCopied() {
    var a = Point(1, 2)
    var b = a
    b.x = 100
    val c = Point(3, 4)
    c.bump()                    // on a copy: `c` is a val
    val d = c.moved(5)
    a.bump()
    val result: Long = a.sum().toLong() * 100000000L + b.sum().toLong() * 100000L +
        (vcBumped(c) + c.sum() * 10000 + d.sum()).toLong()
    assertThat(result).isEqualTo(1410271819L)
}

class PlacesShape(var pos: Point, val origin: Point) {
    fun nudge() {
        pos.x += 1
        pos.bump()
        origin.bump()           // a copy
    }
}

@Test
fun places() {
    val pts = Array<Point>(3)
    var n = 0
    pts[n++].x = 5
    pts[n].bump()
    ref var r = pts[2]
    r.y = 7
    r = Point(r.y, 9)
    var total = 0L
    for (p in pts) total += p.sum().toLong()
    val s = PlacesShape(Point(1, 1), Point(5, 5))
    s.nudge()
    ref var p = s.pos
    p.x *= 10
    val result: Long = total * 1000000L + n.toLong() * 100000L +
        (s.pos.x * 100 + s.pos.y).toLong() * 10L + s.origin.sum().toLong()
    assertThat(result).isEqualTo(32130120L)
}

struct NestedVec(var x: Int, var y: Int) {
    fun bump() { x++; y++ }
}
struct NestedBody(var pos: NestedVec, val origin: NestedVec, var id: Byte)
struct NestedSeg(var a: NestedBody, var len: Long)
class NestedC(var s: NestedSeg)

@Test
fun nested() {
    var o = NestedBody(NestedVec(2, 3), NestedVec(4, 5), 6)
    var p = o.pos
    p.x = 50
    o.pos.y = 30
    o.pos.bump()
    o.origin.bump()              // a copy: `origin` is a val
    val c = NestedC(NestedSeg(o, 7))
    c.s.a.pos.x += 10
    ref var q = c.s.a.pos
    q.y *= 2
    val segs = Array<NestedSeg>(2)
    segs[1].a.pos.bump()
    segs[0] = c.s
    val result: Long = (o.pos.x * 100 + o.pos.y).toLong() * 1000000L +
        (o.origin.x * 10 + p.x).toLong() * 10000L +
        (segs[0].a.pos.x * 100 + segs[0].a.pos.y + segs[1].a.pos.x).toLong()
    assertThat(result).isEqualTo(331901363L)
}

@StructLayout(LayoutKind.Explicit)
struct BvHeader(
    @FieldOffset(0) val tag: UByte,
    @FieldOffset(2) var length: UShort,
    @FieldOffset(4) var id: UInt,
    @FieldOffset(0) val word: Int,
)

@Test
fun byteViews() {
    val bytes = Array<UByte>(16)
    bytes[4] = 7u
    bytes[6] = 3u
    bytes[7] = 1u
    ref var h = bytes.asRef<BvHeader>(4)
    val before = h.length.toLong()
    h.length = 513u
    bytes.asRef<BvHeader>(4).id = 16909060u
    val copy = bytes.asRef<BvHeader>(4)
    h.id = 1u
    val result: Long = before * 100000000000L + bytes[6].toLong() * 10000000000L +
        bytes[7].toLong() * 1000000000L + copy.id.toLong() * 10L + h.id.toLong()
    assertThat(result).isEqualTo(25912169090601L)
}

// ---- argument snapshots and `when` equality --------------------------------

// S1: a by-value argument is the value when it was evaluated, even if a later
// argument calls a method that writes the same struct in place.
struct SnapP(var x: Int) {
    fun bump(): Int { x++; return x }
    fun bumped(): SnapP { x++; return this }
}
struct SnapO(var p: SnapP)
fun snapFirst(a: SnapP, ignored: Int): Int = a.x

@Test
fun argumentsSnapshotBeforeWrites() {
    var p = SnapP(1)
    val direct = snapFirst(p, p.bump())          // 1, then p.x = 2
    ref var q = p
    val alias = snapFirst(p, q.bump())           // 2, then p.x = 3
    var o = SnapO(SnapP(5))
    val nested = snapFirst(o.p, o.p.bump())      // 5, then o.p.x = 6
    var s = SnapP(3)
    val same = if (s == s.bumped()) 1 else 0     // 3 vs 4, then s.x = 4
    val sum = s.x + s.bump()                     // 4 + 5
    val result: Int = direct * 1000000 + alias * 100000 + p.x * 10000 + nested * 1000 + o.p.x * 100 +
        same * 10 + (sum - s.x)
    assertThat(result).isEqualTo(1235604)
}

// S3: a `when` value condition picks the same equality as `==`.
struct WeqP(val x: Int)
struct WeqN(val p: WeqP, val k: Int)
struct WeqKey(var x: Int, var tag: Int) {  // equal by x only
    operator fun equals(other: WeqKey): Boolean = x == other.x
    override fun hashCode(): ULong = x.toULong()
}
class WeqBox(val v: Int)
var whenEqCalls = 0
fun <T> whenEqSame(a: T, b: T): Boolean = when (a) {
    b -> true
    else -> false
}
fun <T> whenEqCounted(a: T): T { whenEqCalls++; return a }
fun <T> whenEqOnce(a: T, b: T, c: T): Int = when (whenEqCounted(a)) {
    b -> 1
    c -> 2
    else -> 3
}

@Test
fun whenUsesGenericEquality() {
    val box = WeqBox(1)
    var bits = 0
    if (whenEqSame(1, 1)) bits += 1
    if (!whenEqSame(1, 2)) bits += 2
    if (whenEqSame(box, box) && !whenEqSame(box, WeqBox(1))) bits += 4
    if (whenEqSame(WeqP(1), WeqP(1)) && !whenEqSame(WeqP(1), WeqP(2))) bits += 8
    if (whenEqSame(WeqN(WeqP(1), 2), WeqN(WeqP(1), 2)) && !whenEqSame(WeqN(WeqP(1), 2), WeqN(WeqP(3), 2))) bits += 16
    if (whenEqSame(WeqKey(1, 5), WeqKey(1, 7)) && !whenEqSame(WeqKey(1, 5), WeqKey(2, 5))) bits += 32
    if (whenEqSame("a" + "b", "ab")) bits += 64
    val k = WeqKey(4, 0)
    val r = when (k) { WeqKey(4, 9) -> 1; else -> 0 }
    val result: Int = bits * 1000 + whenEqOnce(WeqP(2), WeqP(1), WeqP(2)) * 100 +
        whenEqCalls * 10 + r
    assertThat(result).isEqualTo(127211)
}

// ---- generics, closures and hot paths --------------------------------------

struct GenBig(var a: Long, var p: Point, var f: Double, var flag: Boolean, var b: Byte)
class GenBox<T>(var v: T) { fun get(): T = v }
trait GenMaker<T> { fun make(t: T): T }
class GenTwice : GenMaker<Point> { override fun make(t: Point): Point = Point(t.x * 2, t.y * 2) }
fun <T> genMake(m: GenMaker<T>, v: T): T = m.make(v)
fun <T> genFill(a: Array<T>, v: T) { for (i in 0 until a.size) a[i] = v }
fun <T> genSame(a: T, b: T): Boolean = a == b
fun <T> genHash(a: T): ULong = hashOf(a)
fun <T> genCount(l: ArrayList<T>, v: T): Long { var n = 0L; for (e in l) if (e == v) n += 1L; return n }

@Test
fun generics() {
    val l = ArrayList<Point>()
    for (i in 0 until 10) l.add(Point(i, i * 2))
    var copy = l[3]
    copy.x = 100
    var r = (l[3].x + copy.x).toLong()             // 103: get returns a copy
    r = r * 100L + l.indexOf(Point(5, 10)).toLong()  // 5
    val box = GenBox(Point(1, 2))
    val got = box.get()
    box.v.y = 7
    r = r * 100L + (box.v.y * 10 + got.y).toLong()   // 72
    r = r * 100L + genMake(GenTwice(), Point(3, 4)).y.toLong()  // 8
    val a = Array<Point>(3)
    genFill(a, Point(7, 8))
    a[2].x = 1
    r = r * 1000L + (a[0].x * 100 + a[2].x * 10 + a[1].y).toLong()  // 718
    // Field by field: NaN equals NaN here, as for a Double type argument.
    val big = GenBig(1L, Point(2, 3), 0.0 / 0.0, true, (-1).toByte())
    val bigs = ArrayList<GenBig>()
    bigs.add(big)
    bigs.add(big)
    var other = big
    other.p.y = 100
    r = r * 10L + genCount(bigs, big)                   // 2
    r = r * 10L + genCount(bigs, other)                 // 0
    r = r * 10L + (if (genSame(big, big) && !genSame(big, other) && genHash(big) == genHash(bigs[1])) 1L else 0L)
    val set = HashSet<Point>()
    set.add(Point(1, 1))
    set.add(Point(1, 1))
    set.add(Point(2, 2))
    r = r * 10L + set.size().toLong()                // 2
    val (first, n) = (Point(4, 5), 6)
    val result: Long = r * 100L + (first.x * 10 + n).toLong()    // 46
    assertThat(result).isEqualTo(103057208718201246L)
}

fun <T> cloHolder(v: T): () -> T = { v }
fun <T> cloReplace(v: T, w: T): T { var x = v; val set = { x = w }; set(); return x }
fun cloApply(p: Point, f: (Point) -> Point): Point = f(p)

@Test
fun closures() {
    val k = Point(10, 20)
    val f = cloApply(Point(1, 1)) { a -> Point(a.x + k.x, a.y + k.y) }
    var r = (f.x * 100 + f.y).toLong()               // 1121
    var v = Point(1, 1)
    val bump = { v.x += 10 }
    bump()
    bump()
    v.y = 3
    val see = { v.x * 10 + v.y }
    r = r * 1000L + see().toLong()                   // 213
    v = Point(4, 5)
    r = r * 100L + see().toLong()                    // 45: a captured var is shared
    var c = Point(1, 2)
    val h = cloHolder(c)
    c.x = 9
    r = r * 10L + h().x.toLong()                     // 1: the closure has a copy
    r = r * 10L + cloReplace(Point(1, 2), Point(3, 4)).y.toLong()  // 4
    val l = ArrayList<Point>()
    l.add(Point(1, 2))
    l.add(Point(3, 4))
    var sx = 0
    l.forEach { p -> sx += p.x }
    r = r * 10L + sx.toLong()                        // 4
    val result: Long = r * 100L + l.map { p -> Point(p.y, p.x) }[1].x.toLong()  // 4
    assertThat(result).isEqualTo(11212134514404L)
}

struct HotWide(var a: Long, var p: Point, var c: Long)
fun <T> hotHolder(v: T): () -> T = { v }

@Test
fun genericsHot() {
    val l = ArrayList<HotWide>()
    var sum = 0L
    for (i in 0 until 20000) {
        var w = HotWide(i.toLong(), Point(i, -i), 7L)
        val get = { w.a + w.c + w.p.x.toLong() }
        w.p.x += 1
        sum += get()
        l.add(w)
        if (l.size() > 50) l.clear()
        sum += hotHolder(w)().a
    }
    assertThat(sum).isEqualTo(600130000L)
}

// ---- equality, hashing and boxing methods ----------------------------------

struct VtKey(var x: Int, var tag: Int) {  // equal by x only
    operator fun equals(other: VtKey): Boolean = x == other.x
    override fun hashCode(): ULong = x.toULong()
}
struct VtOuter(var k: VtKey, var n: Int)
struct VtNamed(var v: Int) {
    override fun toString(): String = "N$v"
}
fun <T> vtSame(a: T, b: T): Boolean = a == b
fun <T> vtHash(a: T): ULong = hashOf(a)
fun vtFlag(b: Boolean, bit: Long): Long = if (b) bit else 0L

@Test
fun valueTypeMethods() {
    val p = Point(1, 2)
    val a = VtKey(1, 10)
    val b = VtKey(1, 20)
    // Field by field: inherited.
    var r = vtFlag(p == Point(1, 2), 1L) + vtFlag(p != Point(2, 1), 2L) +
        vtFlag(p.equals(Point(1, 2)), 4L) +
        vtFlag(p.hashCode() == 994uL && hashOf(p) == vtHash(p), 8L) +
        vtFlag("$p".endsWith("Point"), 16L)
    // Declared: in direct, generic and nested comparisons.
    r += vtFlag(a == b && a.equals(b) && vtSame(a, b), 32L) +
        vtFlag(hashOf(a) == 1uL && vtHash(b) == 1uL, 64L) +
        vtFlag(VtOuter(a, 1) == VtOuter(b, 1) && !vtSame(VtOuter(a, 1), VtOuter(b, 2)), 128L) +
        vtFlag(VtOuter(a, 1).hashCode() == 993uL && vtHash(VtOuter(b, 1)) == 993uL, 256L) +
        vtFlag("${VtNamed(3)}" == "N3" && VtNamed(3).toString() == "N3", 512L)
    when (b) {
        a -> r += 1024L
        else -> {}
    }
    val set = HashSet<VtOuter>()
    set.add(VtOuter(a, 1))
    set.add(VtOuter(b, 1))
    set.add(VtOuter(b, 2))
    var n = 0
    for (i in 0 until 20000) {
        val o = VtOuter(VtKey(i % 7, i), 0)
        if (o == VtOuter(VtKey(3, 0), 0)) n += 1
        if (vtSame(o, VtOuter(VtKey(3, 0), 0))) n += 1
    }
    val result: Long = r * 100000L + set.size().toLong() * 10000L + n.toLong()
    assertThat(result).isEqualTo(204725714L)
}

struct BxKey(var x: Int, var tag: Int) {
    operator fun equals(other: BxKey): Boolean = x == other.x
    override fun hashCode(): ULong = x.toULong()
    override fun toString(): String = "Key($x)"
}
class BxHolder(var item: Any, var v: ValueType?)
fun bxPick(a: Any): Long = 1L
fun bxPick(a: Point): Long = 2L
fun bxOnly(a: Any): Long = 3L
fun bxOnly(a: Int): Long = 4L
fun bxRet(p: Point): Any = p
fun bxKind(a: Any?): Long = when (a) {
    is Point -> (a.x * 10 + a.y).toLong()
    is BxKey -> 100L + a.tag.toLong()
    else -> 0L
}
fun bxFlag(b: Boolean, bit: Long): Long = if (b) bit else 0L

@Test
fun boxing() {
    val p = Point(1, 2)
    var a: Any = p
    var r = bxFlag("$a".endsWith("Point") && a.hashCode() == p.hashCode(), 1L) +
        bxFlag(a.equals(p) && !a.equals(Point(2, 1)) && !a.equals("x") && !a.equals(BxKey(1, 2)), 2L) +
        bxFlag(a is Point && a !is BxKey && a is ValueType && a is Any, 4L)
    var q = a as Point                     // unboxing copies
    q.x = 50
    r += bxFlag((a as Point).x == 1 && q.x == 50, 8L)
    if (a is Point) r += bxFlag(a.x + a.y == 3, 16L)
    a = BxKey(7, 8)
    r += bxFlag("$a" == "Key(7)" && a.equals(BxKey(7, 100)) && a.hashCode() == 7uL, 32L) +
        bxFlag(bxPick(p) == 2L && bxOnly(p) == 3L, 64L) +
        bxFlag(bxKind(bxRet(p)) == 12L && bxKind(a) == 108L && bxKind(null) == 0L, 128L)
    val h = BxHolder(p, null)
    h.item = BxKey(2, 3)
    h.v = p
    r += bxFlag(bxKind(h.item) == 103L && bxKind(h.v) == 12L, 256L)
    val c = a.hashCode() == 7uL
    val chosen: Any = if (c) Point(3, 4) else "s"
    val other: Any = when { c -> "s"; else -> Point(1, 2) }
    val missing: Any? = null
    val supplier: () -> Any = { Point(5, 6) }
    r += bxFlag(bxKind(chosen) == 34L && bxKind(other) == 0L && bxKind(missing ?: Point(2, 2)) == 22L &&
        bxKind(supplier()) == 56L, 512L)
    val l = ArrayList<Any>()
    l.add(p)
    l.add(BxKey(1, 1))
    l.add("s")
    r += bxFlag(l.contains(Point(1, 2)) && l.indexOf(BxKey(1, 9)) == 1, 1024L)
    val set = HashSet<Any>()
    set.add(p)
    set.add(Point(1, 2))
    set.add(BxKey(1, 2))
    set.add(BxKey(1, 3))
    var n = 0
    for (i in 0 until 20000) {
        val o: Any = Point(i, 1)
        if (o is Point) n += o.y
    }
    val result: Long = r * 100000L + set.size().toLong() * 100000000L + n.toLong()
    assertThat(result).isEqualTo(404720000L)
}

// ---- optional structs ------------------------------------------------------

// `P?` keeps the struct at the start of the value and a presence byte in padding (`Padded`, `Tail`, `Nest`)
// or after it (`Point`).
struct OptPadded(val a: Byte, val b: Int)
struct OptTail(val a: Long, val b: Boolean)
struct OptNest(val p: OptPadded, val c: Short)
struct OptSeg(var p: OptPadded)
struct OptMod(val v: Int) {
    operator fun equals(other: OptMod): Boolean = v % 10 == other.v % 10
    override fun hashCode(): ULong = (v % 10).toULong()
}
class OptHolder(var p: Point?, var q: OptPadded?)
class OptNode(var seg: OptNest?)
fun optFind(i: Int): Point? = if (i % 3 == 0) null else Point(i, i * 2)
fun optPad(i: Int): OptPadded? = if (i % 3 == 0) null else OptPadded(i.toByte(), i)
fun <T> optFirst(xs: ArrayList<T>, i: Int): T? = if (i < xs.size()) xs[i] else null
fun <T> optSame(a: T?, b: T?): Boolean = a == b
fun optShow(p: Point?): String = if (p == null) "-" else "${p.x}:${p.y}"

fun optLocals(): Boolean {
    var p: Point? = null
    if (p != null || p?.x != null || optShow(p) != "-" || "$p" != "null") return false
    p = Point(1, 2)
    p?.bump()
    if (optShow(p) != "2:12" || !"$p".endsWith("Point")) return false
    if (p == null) return false
    var copy = p
    copy.x = 9
    return optShow(p) == "2:12" && p!!.sum() == 14 && p?.sum() == 14
}

// The struct inside a `P?` is written through wherever the `P?` is stored writably.
fun optWrites(): Boolean {
    var p: Point? = Point(1, 2)
    if (p != null) {
        p.x = 20
        p.x += 1
        p.x++
        p.bump()
    }
    p!!.y += 1
    if (optShow(p) != "23:13") return false
    val h = OptHolder(optFind(1), OptPadded(1.toByte(), 2))
    h.p?.bump()
    h.p!!.x += 100
    val hn: OptHolder? = h
    hn?.p?.bump()
    if (optShow(h.p) != "103:22") return false
    h.p = null
    h.p?.bump()
    val a = Array<Point?>(2)
    a[0] = optFind(1)
    a[0]?.bump()
    a[0]!!.x += 5
    a[1]?.bump()
    var c: Point? = optFind(1)
    val get = { optShow(c) }
    c?.bump()
    c!!.x += 3
    val v: Point? = optFind(1)
    v?.bump()  // a `val` keeps its value
    val n: OptSeg? = OptSeg(OptPadded(1.toByte(), 2))
    var m = n
    if (m != null) m.p = OptPadded(4.toByte(), 5)
    return optShow(h.p) == "-" && optShow(a[0]) == "7:12" && a[1] == null && get() == "5:12" &&
        optShow(v) == "1:2" && n!!.p.b == 2 && m!!.p.b == 5
}

fun optEquality(): Boolean {
    val a: Point? = optFind(1)
    val m: OptMod? = OptMod(3)
    val none: OptMod? = null
    return a == optFind(1) && a == Point(1, 2) && Point(1, 2) == a && a != optFind(2) &&
        optFind(3) == optFind(6) && a != null && optFind(3) == null &&
        optSame(optPad(5), optPad(5)) && !optSame(optPad(5), optPad(3)) &&
        m == OptMod(13) && m != none && none == none && optSame(m, OptMod(23)) && !optSame(m, none) &&
        optSame<OptMod>(null, null) && hashOf(m) == hashOf(OptMod(13)) && hashOf(none) == 0uL &&
        hashOf(optFind(3)) == 0uL && hashOf(a) == hashOf(Point(1, 2))
}

fun optLayouts(): Boolean {
    val t: OptTail? = OptTail(7L, true)
    val n: OptNest? = OptNest(OptPadded(1.toByte(), 2), 3.toShort())
    val node: OptNode? = OptNode(n)
    if (t!!.a != 7L || !t!!.b || n!!.c.toInt() != 3) return false
    if (node?.seg?.p?.b != 2 || node?.seg?.c?.toInt() != 3) return false
    node!!.seg = null
    return node?.seg?.p?.b == null && optPad(5)!!.a.toInt() == 5 && optPad(5)!!.b == 5
}

fun optContainers(): Boolean {
    val a = Array<Point?>(5)
    for (i in 0 until 4) a[i] = optFind(i)
    var s = ""
    for (p in a) s = s + optShow(p) + ","
    val z = arrayOfNulls<OptPadded>(2)
    z[1] = optPad(4)
    val l = ArrayList<Point?>()
    for (i in 0 until 4) l.add(optFind(i))
    val pts = ArrayList<Point>()
    pts.add(Point(5, 6))
    val map = HashMap<String, Point>()
    map["a"] = Point(7, 8)
    return s == "-,1:2,2:4,-,-," && z[0] == null && z[1]!!.b == 4 && l.contains(optFind(2)) &&
        l.contains(null) && !l.contains(Point(3, 6)) && optShow(l[1]) == "1:2" &&
        optShow(optFirst(pts, 0)) == "5:6" && optShow(optFirst(pts, 1)) == "-" &&
        optShow(map["a"]) == "7:8" && optShow(map["b"]) == "-"
}

fun optCasts(): Boolean {
    val a: Any = Point(3, 4)
    val s: Any? = "s"
    val none: Any? = null
    return optShow(a as? Point) == "3:4" && (s as? Point) == null && (none as? Point) == null
}

fun optCaptures(): Boolean {
    var c: Point? = optFind(1)
    val get = { optShow(c) }
    c = optFind(2)
    val h = OptHolder(null, optPad(1))
    val before = "${optShow(h.p)}/${h.q?.b}"
    h.p = optFind(2)
    h.q = null
    return get() == "2:4" && before == "-/1" && optShow(h.p) == "2:4" && h.q == null
}

fun optHot(): Long {
    var sum = 0L
    val keep = ArrayList<OptHolder>()
    for (i in 0 until 20000) {
        val h = OptHolder(optFind(i), optPad(i))
        val f = { h.p?.y ?: 1 }
        sum += (f() + (h.q?.b ?: 0)).toLong()
        if (i % 1000 == 0) keep.add(h)
    }
    return if (optShow(keep[1].p) == "1000:2000") sum else 0L
}

@Test
fun optional() {
    assertTrue(optLocals(), "locals")
    assertTrue(optEquality(), "equality")
    assertTrue(optLayouts(), "layouts")
    assertTrue(optContainers(), "containers")
    assertTrue(optCaptures(), "captures")
    assertTrue(optCasts(), "casts")
    assertTrue(optWrites(), "writes")
    var want = 0L
    for (i in 0 until 20000) want += if (i % 3 == 0) 1L else 3L * i.toLong()
    assertThat(optHot()).isEqualTo(want)
}

// ---- optional fields and globals -------------------------------------------

struct OfgPad(val a: Byte, val b: Int)
struct OfgQ(var i: Int?, var d: Double?, var p: Point?, var pad: OfgPad?, val tail: Byte)
struct OfgDeep(var q: OfgQ?, var n: Long)
struct OfgMod(val v: Int) {
    operator fun equals(other: OfgMod): Boolean = v % 10 == other.v % 10
    override fun hashCode(): ULong = (v % 10).toULong()
}
struct OfgW(var m: OfgMod?)
class OfgH(var q: OfgQ)
var ofgGi: Int? = null
var ofgGp: Point? = Point(1, 2)
var ofgGs: Point = Point(3, 4)
val ofgGv: Point = Point(5, 6)
var ofgGd: OfgDeep = OfgDeep(null, 9L)

fun ofgS(p: Point?): String = if (p == null) "-" else "${p.x},${p.y}"
fun ofgSq(q: OfgQ): String = "${q.i} ${q.d} ${ofgS(q.p)} ${q.pad?.b} ${q.tail.toInt()}"
fun ofgEmpty(): OfgQ = OfgQ(null, null, null, null, 7.toByte())
fun ofgFull(): OfgQ = OfgQ(1, 2.5, Point(8, 9), OfgPad(1.toByte(), 2), 7.toByte())

fun ofgFields(): Boolean {
    if (ofgSq(ofgEmpty()) != "null null - null 7" || ofgSq(ofgFull()) != "1 2.5 8,9 2 7") return false
    if (ofgEmpty() != ofgEmpty() || ofgFull() != ofgFull() || ofgFull() == ofgEmpty() ||
        hashOf(ofgFull()) != hashOf(ofgFull())) return false
    val h = OfgH(ofgEmpty())
    h.q.i = 3
    h.q.p = Point(1, 1)
    h.q.p?.bump()
    h.q.p!!.x += 10
    if (ofgSq(h.q) != "3 null 12,11 null 7") return false
    val a = Array<OfgQ>(2)
    a[1] = ofgFull()
    a[1].p?.bump()
    return ofgSq(a[0]) == "null null - null 0" && ofgSq(a[1]) == "1 2.5 9,19 2 7" &&
        OfgW(OfgMod(3)) == OfgW(OfgMod(13)) && OfgW(OfgMod(3)) != OfgW(null) && OfgW(null) == OfgW(null) &&
        hashOf(OfgW(OfgMod(3))) == hashOf(OfgW(OfgMod(23)))
}

fun ofgGlobals(): Boolean {
    if (ofgGi != null || ofgS(ofgGp) != "1,2" || ofgS(ofgGs) != "3,4" || ofgGv.sum() != 11 ||
        ofgGd.q != null || ofgGd.n != 9L) return false
    ofgGi = 5
    ofgGp!!.x = 10
    ofgGs.x = 30
    ofgGs.bump()
    ofgGv.bump()  // a `val` keeps its value
    if (ofgGi != 5 || ofgS(ofgGp) != "10,2" || ofgS(ofgGs) != "31,14" || ofgS(ofgGv) != "5,6") return false
    ofgGp = null
    ofgGp?.bump()
    ofgGd.q = ofgFull()
    ofgGd.q!!.i = 42
    ofgGd.q!!.p!!.y = 43
    ofgGd.n++
    if (ofgGp != null || ofgSq(ofgGd.q!!) != "42 2.5 8,43 2 7" || ofgGd.n != 10L) return false
    ofgGp = Point(0, 0)
    ofgGp?.bump()
    ref var r = ofgGs
    r.x = 77
    var t = 0L
    for (i in 0 until 20000) {
        ofgGs = Point(i, i)
        ofgGp = if (i % 2 == 0) Point(i, 0) else null
        t += (ofgGs.x + (ofgGp?.x ?: 0)).toLong()
    }
    return t == 299980000L
}

@Test
fun optionalFieldsAndGlobals() {
    assertTrue(ofgFields(), "fields")
    assertTrue(ofgGlobals(), "globals")
}

struct LayoutSeq(val a: Byte, val b: Long, val c: Short)
struct LayoutInner(val flag: Byte, val n: Int)
struct LayoutOuter(val inner: LayoutInner, val tail: Byte)
@StructLayout(LayoutKind.Explicit)
struct LayoutExplicit(@FieldOffset(0) val lo: Int, @FieldOffset(4) val hi: Int)
struct LayoutOne(val v: UByte)

@Test
fun sizeOfAndAlignOfFollowCLayout() {
    assertThat(sizeOf<LayoutSeq>()).isEqualTo(24L)
    assertThat(alignOf<LayoutSeq>()).isEqualTo(8L)
    assertThat(sizeOf<LayoutInner>()).isEqualTo(8L)
    assertThat(alignOf<LayoutInner>()).isEqualTo(4L)
    assertThat(sizeOf<LayoutOuter>()).isEqualTo(12L)
    assertThat(sizeOf<LayoutExplicit>()).isEqualTo(8L)
    assertThat(alignOf<LayoutExplicit>()).isEqualTo(4L)
    assertThat(sizeOf<LayoutOne>()).isEqualTo(1L)
    assertThat(alignOf<LayoutOne>()).isEqualTo(1L)
}

@Test
fun sizeOfDrivesNativeBufferViews() {
    val bytes = Array<UByte>(sizeOf<LayoutSeq>().toInt() * 2)
    val off = sizeOf<LayoutSeq>().toInt()
    val view = bytes.asRef<LayoutSeq>(off)
    assertThat(view.c).isEqualTo(0.toShort())
}

@StructLayout(LayoutKind.Explicit)
struct ByteView(@FieldOffset(0) val tag: UByte, @FieldOffset(2) val length: UShort)

@Test
fun byteViewsAtOffsetsAndBounds() {
    val bytes = Array<UByte>(16)
    bytes[4] = 7.toUByte()
    bytes[6] = 200.toUByte()
    assertThat(bytes.asRef<ByteView>(4).tag).isEqualTo(7.toUByte())
    assertThat(bytes.asRef<ByteView>(4).length).isEqualTo(200.toUShort())
    val e = assertThrows { bytes.asRef<ByteView>(13) }.message
    assertThat(e.contains("out of bounds for length 16")).isTrue()
}

@Test
fun hotStructLoopIsCorrect() {
    var sum = 0L
    var i = 0
    while (i < 100000) {
        val p = ByteView(1.toUByte(), 2.toUShort())
        sum += p.tag.toLong() + p.length.toLong()
        i++
    }
    assertThat(sum).isEqualTo(300000L)
}

// ---- ported from the KIR cases in tests/integration/structs.cpp ------------

struct KsPoint(var x: Int, var y: Int) {
    fun sum(): Int = x + y
    fun bump() { x += 1 }
}

private fun ksMutateCopy(p: KsPoint): Int {
    var r = p
    r.bump()
    return r.sum()
}

private fun ksCopies(): Int {
    var a = KsPoint(3, 4)
    var b = a
    b.bump()
    val s = ksMutateCopy(a)
    return s * 10000 + a.sum() * 100 + b.sum()
}

@Test
fun structCopySemantics() {
    assertThat(ksCopies()).isEqualTo(8 * 10000 + 7 * 100 + 8)
    assertThat(Array<KsPoint>(1)[0].sum()).isEqualTo(0)
}

// Flat array of structs: in-place writes, copies out, whole stores.
private fun ksArrays(): Int {
    val pts = Array<KsPoint>(100)
    for (i in 0 until 100) {
        pts[i].x = i
        pts[i].y = i * 2
    }
    var p = pts[5]
    p.bump()
    pts[0] = p
    var acc = 0
    for (i in 0 until 100) acc += pts[i].sum()
    return acc
}

// A `ref var` into an array keeps the array alive (and follows it when it moves).
private fun ksInterior(): Int {
    var pts = Array<KsPoint>(3)
    ref var r = pts[2]
    pts = Array<KsPoint>(0)
    for (i in 0 until 50) {
        val junk = Array<Int>(1000) { 0 }
    }
    r.y = 77
    return r.y + pts.size
}

@Test
fun structArraysAndRefs() {
    assertThat(ksArrays()).isEqualTo(3 * 4950 + 16)
    assertThat(ksInterior()).isEqualTo(77)
}

class KsShape(var pos: KsPoint)

trait KsTaker { fun take(p: KsPoint): KsPoint }
class KsBox : KsTaker {
    override fun take(p: KsPoint): KsPoint {
        var q = p
        q.bump()
        return q
    }
}

private fun ksClassField(): Int {
    val s = KsShape(KsPoint(0, 0))
    s.pos = KsPoint(10, 20)
    s.pos.bump()
    var q = s.pos
    s.pos.bump()
    return q.sum() * 100 + s.pos.sum()
}

private fun ksVirtualCall(): Int {
    val t: KsTaker = KsBox()
    val p = KsPoint(5, 6)
    val q = t.take(p)
    return p.sum() * 100 + q.sum()
}

private fun ksClosureCall(): Int {
    val k = 100
    val f: (KsPoint) -> KsPoint = { p ->
        var r = p
        r.x += k
        r
    }
    val p = KsPoint(5, 6)
    val q = f(p)
    return p.sum() * k + q.sum()
}

@Test
fun structInClassAndVirtualCalls() {
    assertThat(ksClassField()).isEqualTo(31 * 100 + 32)
    assertThat(ksVirtualCall()).isEqualTo(11 * 100 + 12)
    assertThat(ksClosureCall()).isEqualTo(11 * 100 + 111)
}

struct KsAlwaysEqual(var x: Int, var y: Int) {
    operator fun equals(other: KsAlwaysEqual): Boolean = true
    override fun hashCode(): ULong = 0uL
}

private fun <T> ksGenericEq(a: T, b: T): Boolean = a == b

@Test
fun structEqualityFunctionIsUsed() {
    val a = KsAlwaysEqual(0, 0)
    var b = KsAlwaysEqual(0, 0)
    b.x = 1
    assertThat(ksGenericEq(a, b)).isTrue()
}

struct KsOne(var x: Int)

@Test
fun structAndPrimitiveBoxesUnbox() {
    val a: Any = KsOne(4)
    val b: Any = 5
    assertThat((a as KsOne).x.toLong() + (b as Int).toLong()).isEqualTo(9L)
    val c: Any = Point(1, 2)
    assertThat((c as Point).y.toLong()).isEqualTo(2L)
}

// S2: a local smart-cast from a box holds a reference; the struct read from it is a copy.
private fun ksSmartCastCopy(): Int {
    var a: Any = KsOne(1)
    var p = a as KsOne
    p.x = 9
    var n = 0
    if (a is KsOne) n = a.x
    return p.x * 100 + (a as KsOne).x * 10 + n
}

@Test
fun smartCastCopiesAreValues() {
    assertThat(ksSmartCastCopy()).isEqualTo(911)
}

// S4: `is` in a `when` branch follows the rules of `is`.
struct KsWhenP(val x: Int)
struct KsWhenQ(val y: Int)
var ksWhenEvals = 0
fun ksWhenPick(a: Any?): Any? { ksWhenEvals++; return a }
fun ksWhenT(a: Any?): Int {
    if (a is KsWhenP) {
        return when (a) {      // tests the box `a` already holds
            is KsWhenP -> a.x
            else -> 0
        }
    }
    return when (ksWhenPick(a)) {
        null -> -2
        !is KsWhenP -> when (a) {
            is KsWhenQ -> a.y
            else -> -1
        }
        else -> 5
    }
}

@Test
fun whenTypeTestsOnStructs() {
    val result = ksWhenT(KsWhenP(7)) * 10000 + ksWhenT(KsWhenQ(3)) * 1000 + (ksWhenT("s") + 2) * 100 +
        (ksWhenT(null) + 3) * 10 + ksWhenEvals
    assertThat(result).isEqualTo(73113)
}

// ---- primitive boxing ------------------------------------------------------

class PbHolder(var a: Any?)
var pbGlobal: Any = 0
fun pbId(a: Any): Any = a
fun pbShow(a: Any?): String = "$a"
fun pbPick(x: Int): String = "int"
fun pbPick(x: Any): String = "any"
fun pbKind(a: Any?): String = when (a) {
    null -> "null"
    is Int -> "Int ${a + 1}"
    is Long -> "Long ${a * 2L}"
    is Double -> "Double ${a + 0.5}"
    is Boolean -> "Boolean ${!a}"
    is Char -> "Char $a"
    is Byte -> "Byte $a"
    is UByte -> "UByte $a"
    is Short -> "Short $a"
    is UShort -> "UShort $a"
    is UInt -> "UInt $a"
    is ULong -> "ULong $a"
    is String -> "String $a"
    is Point -> "Point ${a.x}"
    else -> "other"
}

fun pbKinds(): Boolean {
    var s = ""
    for (x in arrayOf<Any?>(null, 1, 2L, 1.5, true, 'c', (-3).toByte(), 200.toUByte(), (-4).toShort(),
        500.toUShort(), 7u, 8uL, "s", Point(9, 0), PbHolder(null))) s = s + pbKind(x) + ";"
    return s == "null;Int 2;Long 4;Double 2.0;Boolean false;Char c;Byte -3;UByte 200;Short -4;UShort 500;" +
        "UInt 7;ULong 8;String s;Point 9;other;"
}
fun pbConversions(): Boolean {
    val a: Any = 1
    if (!(a is Int && a !is Long && a.equals(1) && !a.equals(2) && !(a as Any).equals(1L) && a.hashCode() == hashOf(1))) return false
    if (pbPick(1) != "int" || pbPick(a as Any) != "any" || "${pbId(5)}${pbShow(null)}${pbShow(3)}" != "5null3") return false
    if (1.toString() + 'c'.toString() + 2.5.toString() != "1c2.5" || !5.equals(5) || 5.equals(6) ||
        5.hashCode() != hashOf(5)) return false
    var k: Int? = null
    if (k?.toString() != null) return false
    k = 3
    if (k?.toString() != "3" || k.toString() != "3") return false
    var i: Int? = null
    val none: Any? = i
    if (pbShow(i) != "null") return false
    i = 4
    val some: Any? = i
    val elvis: Any? = i ?: "none"
    var p: Point? = null
    if (pbKind(p) != "null") return false
    p = Point(2, 0)
    val boxed: Any? = p
    pbGlobal = 10
    val h = PbHolder(1.5)
    h.a = 'z'
    val pickIf: Any = if (pbGlobal is Int) 2 else "no"
    val f: () -> Any = { 7 }
    return none == null && "$some $elvis" == "4 4" && pbKind(boxed) == "Point 2" && pbGlobal as Int == 10 &&
        (pbGlobal as? Long) == null && (pbGlobal as? Int) == 10 && pbKind(h.a) == "Char z" && "$pickIf ${f()}" == "2 7"
}
fun pbCollections(): Boolean {
    val l = ArrayList<Any>()
    l.add(1)
    l.add("two")
    val s = HashSet<Any>()
    s.add(1)
    s.add(1)
    s.add(1L)
    s.add(0.0 / 0.0)
    s.add(0.0 / 0.0)
    val m = HashMap<Any, Int>()
    m[1] = 2
    var sum = 0L
    val keep = ArrayList<Any>()
    for (n in 0 until 20000) {
        val v: Any = n
        if (v is Int) sum += v.toLong()
        if (n % 1000 == 0) keep.add(v)
    }
    return l.contains(1) && !l.contains(3) && s.size() == 3 && s.contains(1) && m[1] == 2 && m[2] == null &&
        sum == 199990000L && keep[3].equals(3000)
}

@Test
fun primitiveBoxing() {
    assertTrue(pbKinds(), "kinds")
    assertTrue(pbConversions(), "conversions")
    assertTrue(pbCollections(), "collections")
}
