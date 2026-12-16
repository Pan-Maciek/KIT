// Ported from tests/compiler/error-polymorphism programs: error sets through
// generic functions, lambdas, traits, unions, and list/result APIs.

package language.error_poly

import kit.collection.*
import kit.core.*
import kit.io.*
import kit.test.*
import kit.text.*

error object Missing
error object Denied
error class Timeout(val ms: Int)
error set FsError = { Missing, Denied }

fun read(k: Int): FsError!Int {
    if (k == 1) return Missing
    if (k == 2) return Denied
    return k * 10
}

fun list(a: Int, b: Int): ArrayList<Int> {
    val xs = ArrayList<Int>()
    xs.add(a)
    xs.add(b)
    return xs
}

fun show(xs: List<Int>): String {
    var s = ""
    for (i in 0 until xs.size()) s = s + " " + xs.get(i).toString()
    return s
}

fun show(xs: List<String>): String {
    var s = ""
    for (i in 0 until xs.size()) s = s + " " + xs.get(i)
    return s
}

fun name(e: FsError): String = when (e) {
    is Missing -> "notfound"
    is Denied -> "denied"
}

fun <T, R, error E = {}> map(xs: ArrayList<T>, f: (T) -> E!R): E!List<R> {
    val out = ArrayList<R>()
    for (i in 0 until xs.size()) out.add(try f(xs.get(i)))
    return out
}

fun <T, error E = {}> filter(xs: ArrayList<T>, f: (T) -> E!Boolean): E!List<T> {
    val out = ArrayList<T>()
    for (i in 0 until xs.size()) {
        val x = xs.get(i)
        if (try f(x)) out.add(x)
    }
    return out
}

fun <T, error E = {}> each(xs: ArrayList<T>, f: (T) -> E!Unit): E!Unit {
    for (i in 0 until xs.size()) try f(xs.get(i))
}

fun <T, R, error E = {}> fold(xs: ArrayList<T>, initial: R, f: (R, T) -> E!R): E!R {
    var acc = initial
    for (i in 0 until xs.size()) acc = try f(acc, xs.get(i))
    return acc
}

trait MyList<T> {
    fun size(): Int
    fun get(i: Int): T

    fun <R, error E = {}> map(f: (T) -> E!R): E!List<R> {
        val out = ArrayList<R>()
        for (i in 0 until size()) out.add(try f(get(i)))
        return out
    }
    fun <error E = {}> filter(f: (T) -> E!Boolean): E!List<T> {
        val out = ArrayList<T>()
        for (i in 0 until size()) {
            val x = get(i)
            if (try f(x)) out.add(x)
        }
        return out
    }
    fun <error E = {}> forEach(f: (T) -> E!Unit): E!Unit {
        for (i in 0 until size()) try f(get(i))
    }
    fun <R, error E = {}> fold(initial: R, f: (R, T) -> E!R): E!R {
        var acc = initial
        for (i in 0 until size()) acc = try f(acc, get(i))
        return acc
    }
}

class Two(val a: Int, val b: Int) : MyList<Int> {
    override fun size(): Int = 2
    override fun get(i: Int): Int = if (i == 0) a else b
}

class Doubled(val a: Int, val b: Int) : MyList<Int> {
    override fun size(): Int = 2
    override fun get(i: Int): Int = if (i == 0) a else b
    override fun <R, error E = {}> map(f: (Int) -> E!R): E!List<R> {
        val out = ArrayList<R>()
        out.add(try f(a * 2))
        out.add(try f(b * 2))
        return out
    }
}

class Plain(private val items: ArrayList<Int>) : List<Int> {
    override fun size(): Int = items.size()
    override fun isEmpty(): Boolean = items.isEmpty()
    override fun get(index: Int): Int = items[index]
    override fun contains(element: Int): Boolean = items.contains(element)
    override fun indexOf(element: Int): Int = items.indexOf(element)
    override fun hashCode(): ULong = items.hashCode()
}

class Logged(private val items: ArrayList<Int>) : List<Int> {
    override fun size(): Int = items.size()
    override fun isEmpty(): Boolean = items.isEmpty()
    override fun get(index: Int): Int = items[index]
    override fun contains(element: Int): Boolean = items.contains(element)
    override fun indexOf(element: Int): Int = items.indexOf(element)
    override fun hashCode(): ULong = items.hashCode()
    override fun <R, error E = {}> map(transform: (Int) -> E!R): E!List<R> {
        println("logged map")
        return try items.map(transform)
    }
    override fun <error E = {}> any(predicate: (Int) -> E!Boolean): E!Boolean {
        println("logged any")
        return try items.any(predicate)
    }
}

fun of(a: Int, b: Int, c: Int): ArrayList<Int> {
    val xs = ArrayList<Int>()
    xs.add(a)
    xs.add(b)
    xs.add(c)
    return xs
}

fun text(l: List<Int>): String {
    var s = ""
    for (i in 0 until l.size()) s = s + " " + l.get(i).toString()
    return s
}

// --- ErrorPolyNoTry ---
@Test
fun noTry() {
    assertThat(captureOutput {
        println(show(map(list(3, 4)) { it * 2 }))
        println(show(filter(list(3, 4)) { it > 3 }))
        each(list(3, 4)) { println(it) }
        println(fold(list(3, 4), 0) { a, x -> a + x })
        val twice: (Int) -> Int = { it * 2 }
        println(show(map(list(5, 6), twice)))
        val big: (Int) -> Boolean = { it > 5 }
        println(show(filter(list(5, 6), big)))
        val print: (Int) -> Unit = { println(it + 1) }
        each(list(5, 6), print)
        val add: (Int, Int) -> Int = { a, x -> a * 10 + x }
        println(fold(list(5, 6), 0, add))
    }).isEqualTo("""
         6 8
         4
        3
        4
        7
         10 12
         6
        6
        7
        56
        
        """)
}

// --- ErrorPolyFailLambda ---
private fun failLambdaDoubled(xs: ArrayList<Int>): FsError!List<Int> = try map(xs) { try read(it) }

private fun failLambdaReport(k: Int) {
    val xs = try failLambdaDoubled(list(3, k)) catch {
        is Missing -> return println("notfound")
        is Denied -> return println("denied")
    }
    println(show(xs))
}

@Test
fun failLambda() {
    assertThat(captureOutput {
        failLambdaReport(4)
        failLambdaReport(1)
        failLambdaReport(2)
        println(show(try filter(list(3, 4)) { try read(it) > 30 } catch { else -> return println(name(ex)) }))
        try filter(list(3, 2)) { try read(it) > 30 } catch { else -> println(name(ex)) }
        try each(list(3, 1)) { println(try read(it)) } catch { else -> println(name(ex)) }
        println(try fold(list(3, 4), 0L) { a, x -> a + (try read(x)).toLong() } catch { else -> -1L })
        println(try fold(list(3, 1), 0) { a, x -> a + (try read(x)) } catch { is Missing -> -1; is Denied -> -2 })
        // A stored function that can fail.
        val rd: (Int) -> FsError!Int = { try read(it) }
        println(show(try map(list(3, 4), rd) catch { else -> return }))
        try map(list(2, 4), rd) catch { else -> println(name(ex)) }
        // `try?` and `try!`.
        println(try? map(list(1, 4), rd))
        println(show(try! map(list(5, 6), rd)))
        // A lambda that returns an error itself.
        val r = try map(list(1, 500)) { x -> if (x > 100) return Timeout(x); x } catch {
            is Timeout -> return println(ex.ms)
        }
        println(show(r))
    }).isEqualTo("""
         30 40
        notfound
        denied
         4
        denied
        30
        notfound
        70
        -1
         30 40
        denied
        null
         50 60
        500
        
        """)
}

// --- ErrorPolyInterface ---
private fun interfaceUse(l: MyList<Int>) {
    println(show(l.map { it + 1 }))
    println(show(l.filter { it > 3 }))
    l.forEach { println(it) }
    println(l.fold(0) { a, x -> a + x })

    val got = try l.map { try read(it) } catch { else -> return println(name(ex)) }
    println(show(got))
    println(show(try l.filter { try read(it) > 30 } catch { else -> return println(name(ex)) }))
    try l.forEach { println(try read(it)) } catch { else -> println(name(ex)) }
    println(try l.fold(0) { a, x -> a + (try read(x)) } catch { else -> -1 })

    val pure: (Int) -> Int = { it * 100 }
    println(show(l.map(pure)))
    val fails: (Int) -> FsError!Int = { try read(it) }
    println(show(try l.map(fails) catch { else -> return println(name(ex)) }))
}

@Test
fun interfacePoly() {
    assertThat(captureOutput {
        interfaceUse(Two(3, 4))
        interfaceUse(Two(3, 1))
        interfaceUse(Doubled(3, 4))
        val d = Doubled(2, 3)
        println(show(d.map { it }))
        println(show(try d.map { try read(it) } catch { else -> return }))
    }).isEqualTo("""
         4 5
         4
        3
        4
        7
         30 40
         4
        30
        40
        70
         300 400
         30 40
         4 2
        
        3
        1
        4
        notfound
         7 9
         4
        3
        4
        7
         60 80
         4
        30
        40
        70
         600 800
         60 80
         4 6
         40 60
        
        """)
}

// --- ErrorPolyUnion ---
private fun <A, B, C, error E1 = {}, error E2 = {}> unionPipe(
    x: A, f: (A) -> E1!B, g: (B) -> E2!C
): { E1, E2 }!C = try g(try f(x))

private fun <A, B, C, D, error E1 = {}, error E2 = {}, error E3 = {}> unionPipe3(
    x: A, f: (A) -> E1!B, g: (B) -> E2!C, h: (C) -> E3!D
): { E1, E2, E3 }!D = try unionPipe(try unionPipe(x, f, g), { it }, h)

private fun <error E = {}> unionTimed(f: () -> E!Int): { E, Timeout }!Int {
    val v = try f()
    if (v > 100) return Timeout(v)
    return v
}

// The rest of a set goes to the parameter.
private fun <error E = {}> unionRetried(f: () -> { E, Timeout }!Int): E!Int =
    try f() catch {
        is Timeout -> -ex.ms
        is Missing -> -7
        else -> 0
    }

private fun <error E = {}> unionBoth(a: () -> E!Int, b: () -> E!Int): E!Int = (try a()) + (try b())

private fun unionRun(k: Int): Int = try unionPipe(k, { try read(it) }, { if (it > 30) return Timeout(it); it }) catch {
    is Missing -> -1
    is Denied -> -2
    is Timeout -> -ex.ms
}

@Test
fun unionPoly() {
    assertThat(captureOutput {
        println(unionPipe(2, { it + 1 }, { it.toString() + "!" }))
        println(unionRun(1))
        println(unionRun(3))
        println(unionRun(4))
        println(unionPipe3(1, { it + 1 }, { it + 2 }, { it + 3 }))
        println(try unionPipe3(3, { try read(it) }, { it + 2 }, { x -> if (x > 0) return Timeout(x); x }) catch {
            is Timeout -> -ex.ms
            else -> 0
        })
        println(try unionTimed { 5 } catch { is Timeout -> -1 })
        println(try unionTimed { 500 } catch { is Timeout -> -ex.ms })
        println(try unionTimed { try read(2) } catch { is Timeout -> -1; is Missing -> -2; is Denied -> -3 })
        println(unionRetried { 3 })
        println(unionRetried { if (true) return Timeout(9); 1 })
        println(unionBoth({ 1 }, { 2 }))
        println(try unionBoth({ try read(1) }, { 2 }) catch { else -> -1 })
        println(try unionBoth({ 1 }, { try read(2) }) catch { is Missing -> -1; is Denied -> -2 })
    }).isEqualTo("""
        3!
        -1
        30
        -40
        7
        -32
        5
        -500
        -3
        3
        -9
        3
        -1
        -2
        
        """)
}

// --- ErrorPolyBodies ---
private fun <T, R, error E = {}> bodiesDirect(xs: ArrayList<T>, f: (T) -> E!R): E!List<R> = try map(xs, f)

private fun <T, R, error E = {}> bodiesWrapped(xs: ArrayList<T>, f: (T) -> E!R): E!List<R> =
    try map(xs) { try f(it) }

private fun <error E> bodiesOnError(f: () -> E!Unit, g: (E) -> Unit) {
    try f() catch { else -> g(ex) }
}

private fun <error E = {}> bodiesPass(f: () -> E!Int): E!Int {
    return try f() catch { else -> return ex }
}

private fun bodiesSlow(k: Int): Timeout!Int { if (k > 0) return Timeout(k); return 0 }

@Test
fun bodiesPoly() {
    assertThat(captureOutput {
        println(show(bodiesDirect(list(1, 2)) { it + 1 }))
        println(show(try bodiesDirect(list(3, 4)) { try read(it) } catch { else -> return }))
        println(show(bodiesWrapped(list(1, 2)) { it * 3 }))
        try bodiesWrapped(list(1, 4)) { try read(it) } catch { else -> println(name(ex)) }
        bodiesOnError({ try bodiesSlow(3) }) { println(it.ms) }
        println(bodiesPass { 4 })
        println(try bodiesPass { try bodiesSlow(5) } catch { else -> -ex.ms })
    }).isEqualTo("""
         2 3
         30 40
         3 6
        notfound
        3
        4
        -5
        
        """)
}

// --- ErrorPolyExplicitArgs ---
private fun <error E = {}> explicitF(g: () -> E!Int): E!Int = try g()

@Test
fun explicitArgs() {
    assertThat(captureOutput {
        println(show(map<Int, Int, {}>(list(1, 2)) { it }))
        println(show(map<Int, String>(list(1, 2)) { (it + 1).toString() }))
        println(show(try map<Int, String, FsError>(list(3, 4)) { (try read(it)).toString() } catch { else -> return }))
        try map<Int, Int>(list(1, 4)) { try read(it) } catch { else -> println(name(ex)) }
        println(explicitF<{}> { 6 })
        println(try explicitF<Missing> { 7 } catch { is Missing -> -1 })
        println(try explicitF<{ Missing, Timeout }> { try explicitF<Missing> { 8 } } catch { else -> -1 })
    }).isEqualTo("""
         1 2
         2 3
         30 40
        notfound
        6
        7
        8
        
        """)
}

// --- ErrorPolyFunctionValues ---
private fun functionValuesSmall(k: Int): Missing!String { if (k > 0) return Missing; return "ok" }

private fun functionValuesWide(f: (Int) -> FsError!String, k: Int): String =
    try f(k) catch { is Missing -> "nf"; is Denied -> "dn" }

private fun <error E = {}> functionValuesRun(f: () -> E!Int): E!Int = try f()

private fun <error E = {}> functionValuesKeep(f: () -> E!Int): () -> E!Int = f

private fun functionValuesSource(): () -> Int = { 9 }

@Test
fun functionValues() {
    assertThat(captureOutput {
        val s: (Int) -> Missing!String = { try functionValuesSmall(it) }
        println(functionValuesWide(s, 0))
        println(functionValuesWide(s, 1))
        val pure: (Int) -> String = { "pure" + it.toString() }
        println(functionValuesWide(pure, 1))
        val widened: (Int) -> FsError!String = pure
        println(try widened(2) catch { else -> "?" })
        var maybe: ((Int) -> String)? = pure
        val some: ((Int) -> FsError!String)? = maybe
        println(try some!!(3) catch { else -> "?" })
        maybe = null
        val none: ((Int) -> FsError!String)? = maybe
        println(none == null)
        val g: () -> Int = functionValuesKeep { 7 }
        println(g())
        println(functionValuesKeep { 6 }())
        println(try functionValuesKeep { try read(1) }() catch { else -> -1 })
        println(functionValuesRun(functionValuesSource()))
        println(functionValuesRun(functionValuesKeep(functionValuesSource())))
    }).isEqualTo("""
        ok
        nf
        pure1
        pure2
        pure3
        true
        7
        6
        -1
        9
        9
        
        """)
}

// --- ErrorPolyResultStruct ---
struct ResultPoint(val x: Int, val y: Int)

private fun resultStructText(k: Int): FsError!String = "s" + (try read(k)).toString()

@Test
fun resultStruct() {
    assertThat(captureOutput {
        val ok = resultOf { 42 }
        println(ok.unwrap())
        println(ok.isOk())
        val bad = resultOf { try read(1) }
        println(bad.isOk())
        println(try bad.unwrap() catch { is Missing -> -1; is Denied -> -2 })
        println(try resultOf { try resultStructText(3) }.unwrap() catch { else -> "no" })
        println(try resultOf { try resultStructText(2) }.unwrap() catch { else -> name(ex) })
        println(resultOf { 5L }.unwrap() + 1L)
        println((try resultOf { ResultPoint(1, try read(3)) }.unwrap() catch { else -> ResultPoint(0, -1) }).y)
        println(resultOf { ResultPoint(7, 8) }.unwrap().x)
        val written: Result<Int, FsError> = resultOk(3)
        println(try written.unwrap() catch { else -> 0 })
        val all = ArrayList<Result<Int, FsError>>()
        for (i in 0 until 4) all.add(resultOf { try read(i) })
        var sum = 0
        for (i in 0 until 4) sum = sum + (try all.get(i).unwrap() catch { else -> 1000 })
        println(sum)
    }).isEqualTo("""
        42
        true
        false
        -1
        s30
        denied
        6
        30
        7
        3
        2030
        
        """)
}

// --- ErrorPolyOneError ---
class OneErrorHolder<error E>(var e: E?) {
    fun get(): E? = e
    fun put(x: E) { e = x }
}

private fun <error E> oneErrorOr(e: E?, other: E): E = e ?: other

private fun oneErrorSlow(k: Int): Timeout!Int { if (k > 0) return Timeout(k); return 0 }

@Test
fun oneError() {
    assertThat(captureOutput {
        val r = resultOf { try oneErrorSlow(5) }
        println(r.errorOrNull()!!.ms)
        println(r.errorOrNull()?.ms)
        val t: Timeout? = r.errorOrNull()
        println(t!!.ms)
        println(resultOf { try oneErrorSlow(0) }.errorOrNull() == null)
        val h = OneErrorHolder<Timeout>(null)
        println(h.get() == null)
        h.put(Timeout(8))
        println(h.get()!!.ms)
        h.e = Timeout(9)
        val e = h.e
        if (e != null) println(e.ms)
        println(oneErrorOr(h.get(), Timeout(1)).ms)
    }).isEqualTo("""
        5
        5
        5
        true
        true
        8
        9
        9
        
        """)
}

// --- ErrorPolyNullableResult ---
sealed trait NullableRes<T, error E>
class NullableGood<T, error E>(val value: T) : NullableRes<T, E>
class NullableBad<T, error E>(val err: E) : NullableRes<T, E>

private fun <T, error E = {}> nullableWrap(f: () -> E!T): NullableRes<T, E> {
    val v = try f() catch { else -> return NullableBad<T, E>(ex) }
    return NullableGood<T, E>(v)
}

private fun <T, error E> nullableUnpack(r: NullableRes<T, E>): E!T {
    if (r is NullableGood) return r.value
    return (r as NullableBad<T, E>).err
}

private fun nullableGet(r: NullableRes<String?, FsError>): String? =
    try nullableUnpack(r) catch { is Missing -> "nf"; is Denied -> "dn" }

private fun nullableText(k: Int): FsError!String = "s" + (try read(k)).toString()

@Test
fun nullableResult() {
    assertThat(captureOutput {
        println(nullableGet(nullableWrap<String?, FsError> { if (false) try nullableText(1) else null }) ?: "null value")
        println(nullableGet(nullableWrap { try nullableText(2) }) ?: "null value")
        println(nullableGet(nullableWrap { try nullableText(3) }))
        val n = nullableWrap<String?, FsError> { try nullableText(1) }
        if (n is NullableBad<String?, FsError>) println(n.err == Missing)
        when (n) {
            is NullableGood -> println("good")
            is NullableBad -> println("bad")
        }
    }).isEqualTo("""
        null value
        dn
        s30
        true
        bad
        
        """)
}

// --- ErrorPolyErrorParams ---
trait Source<T, error E> { fun next(): E!T }

class Const<T>(val v: T) : Source<T, {}> { override fun next(): T = v }

class Read(val k: Int) : Source<Int, FsError> { override fun next(): FsError!Int = try read(k) }

class Wrap<T, error E>(val s: Source<T, E>) : Source<T, E> { override fun next(): E!T = try s.next() }

class Late<error E>(val s: Source<Int, E>) : Source<Int, { E, Timeout }> {
    override fun next(): { E, Timeout }!Int {
        val v = try s.next()
        if (v > 30) return Timeout(v)
        return v
    }
}

trait Base {
    fun <R, error E = {}> apply(f: (Int) -> E!R): { E, Timeout }!R = try f(1)
}

class PlainBase : Base

class Derived : Base {
    override fun <R, error E = {}> apply(f: (Int) -> E!R): { E, Timeout }!R = try f(4)
}

class Lazy<error E>(val f: () -> E!Int) {
    var other: (() -> E!Int)? = null
    fun force(): E!Int = try f()
    fun either(): E!Int {
        val o = other
        if (o != null) return try o()
        return try this.f()
    }
}

class Total {
    var sum: Int = 0
    fun <error E = {}> add(g: () -> E!Int): E!Unit { sum += try g() }
    fun <error E = {}> addTwice(g: () -> E!Int): E!Unit { try add(g); try add { try g() } }
}

private fun <T, error E> drain(s: Source<T, E>): E!T = try s.next()

private fun late(s: Late<FsError>): Int =
    try drain(s) catch { is Timeout -> -ex.ms; is Missing -> -1; is Denied -> -2 }

private fun errorParamsMain(): !Unit {
    println(drain(Const(3)))
    println(Const("s").next())
    println(drain(Wrap<Int, {}>(Const(4))))
    println(try drain(Wrap(Read(3))) catch { else -> -1 })
    println(try drain(Wrap<Int, FsError>(Read(1))) catch { is Missing -> -1; is Denied -> -2 })
    println(try drain(Late<{}>(Const(5))) catch { is Timeout -> -ex.ms })
    println(try drain(Late<{}>(Const(50))) catch { is Timeout -> -ex.ms })
    println(late(Late(Read(2))))
    println(late(Late(Read(4))))
    val c: Source<Int, {}> = Const(6)
    println(c.next())

    val b: Base = Derived()
    println(try b.apply { it * 2 } catch { is Timeout -> -1 })
    println(try b.apply { try read(it) } catch { is Timeout -> -1; else -> -2 })
    println(try PlainBase().apply { try read(it) } catch { is Timeout -> -1; else -> -2 })

    val a = Lazy { 3 }
    println(a.force() + a.either())
    val f = Lazy { try read(1) }
    println(try f.force() catch { else -> -1 })
    f.other = { try read(2) }
    println(try f.either() catch { is Missing -> -1; is Denied -> -2 })

    val t = Total()
    t.add { 1 }
    try t.add { try read(3) }
    t.addTwice { 100 }
    try t.addTwice { try read(1) } catch { else -> println(name(ex)) }
    println(t.sum)
}

@Test
fun errorParams() {
    assertThat(captureOutput { try! errorParamsMain() }).isEqualTo("""
        3
        s
        4
        30
        -1
        5
        -50
        -2
        -40
        6
        8
        40
        -2
        6
        -1
        -2
        notfound
        231
        
        """)
}

// --- ErrorPolyListNoFail ---
private fun listNoFailUse(l: List<Int>) {
    println(text(l.map { it * 2 }))
    println(text(l.filter { it > 3 }))
    var seen = ""
    l.forEach { seen = seen + it.toString() }
    println(seen)
    println("${l.any { it == 4 }} ${l.all { it > 3 }} ${l.none { it > 9 }}")
    println(l.fold(0L) { a, x -> a * 10L + x.toLong() })
    println(l.indexOfFirst { it > 3 })
    val twice: (Int) -> Int = { it * 2 }
    val odd: (Int) -> Boolean = { it % 2 == 1 }
    println("${text(l.map(twice))} |${text(l.filter(odd))} | ${l.any(odd)} ${l.all(odd)} ${l.indexOfFirst(odd)}")
}

@Test
fun listNoFail() {
    assertThat(captureOutput {
        val xs = of(3, 4, 5)
        println(text(xs.map { it + 1 }))
        println(text(xs.filter { it != 4 }))
        xs.forEach { println(it) }
        println("${xs.any { it == 4 }} ${xs.all { it > 2 }} ${xs.none { it > 4 }}")
        println(xs.fold("") { a, x -> a + x.toString() })
        println(xs.indexOfFirst { it == 5 })
        listNoFailUse(xs)
        listNoFailUse(Plain(xs))
        listNoFailUse(Logged(xs))
    }).isEqualTo("""
         4 5 6
         3 5
        3
        4
        5
        true true false
        345
        2
         6 8 10
         4 5
        345
        true false true
        345
        1
         6 8 10 | 3 5 | true false 0
         6 8 10
         4 5
        345
        true false true
        345
        1
         6 8 10 | 3 5 | true false 0
        logged map
         6 8 10
         4 5
        345
        logged any
        logged any
        true false true
        345
        1
        logged map
        logged any
         6 8 10 | 3 5 | true false 0
        
        """)
}

// --- ErrorPolyListStop ---
var seen: String = ""

private fun visit(x: Int): FsError!Int {
    seen = seen + x.toString()
    return try read(x)
}

private fun report(result: String) {
    println("$result after $seen")
    seen = ""
}

private fun count(r: Result<Int, FsError>): String =
    (try r.unwrap() catch { else -> return name(ex) }).toString()

private fun flag(r: Result<Boolean, FsError>): String =
    (try r.unwrap() catch { else -> return name(ex) }).toString()

private fun listStopUse(l: List<Int>) {
    report(count(resultOf { (try l.map { try visit(it) }).size() }))
    report(count(resultOf { (try l.filter { try visit(it) > 0 }).size() }))
    try l.forEach { try visit(it) } catch { else -> println("forEach " + name(ex)) }
    report("forEach")
    report(flag(resultOf { try l.any { try visit(it) == 30 } }))
    report(flag(resultOf { try l.all { try visit(it) < 40 } }))
    report(flag(resultOf { try l.none { try visit(it) == 30 } }))
    report(count(resultOf { try l.fold(0) { a, x -> a + (try visit(x)) } }))
    report(count(resultOf { try l.indexOfFirst { try visit(it) == 40 } }))
    val stored: (Int) -> FsError!Int = { try visit(it) }
    report((try? l.map(stored)) == null)
}

private fun report(failed: Boolean) = report(failed.toString())

private fun walk(l: List<Int>): FsError!List<Int> = try l.map { try visit(it) }

@Test
fun listStop() {
    assertThat(captureOutput {
        println("good")
        val good = of(3, 4, 5)
        listStopUse(good)
        listStopUse(Plain(good))
        println("bad")
        val bad = of(3, 1, 5)
        listStopUse(bad)
        listStopUse(Plain(bad))
        println("logged")
        println((try? Logged(bad).map { try visit(it) })?.size() ?: -1)
        println(try Logged(bad).any { try visit(it) == 0 } catch { else -> false })
        seen = ""
        println(text(try walk(good) catch { else -> return }))
        seen = ""
        try walk(of(2, 3, 4)) catch { else -> println("walk " + name(ex)) }
        println(seen)
    }).isEqualTo("""
        good
        3 after 345
        3 after 345
        forEach after 345
        true after 3
        false after 34
        false after 3
        120 after 345
        1 after 34
        false after 345
        3 after 345
        3 after 345
        forEach after 345
        true after 3
        false after 34
        false after 3
        120 after 345
        1 after 34
        false after 345
        bad
        notfound after 31
        notfound after 31
        forEach notfound
        forEach after 31
        true after 3
        notfound after 31
        false after 3
        notfound after 31
        notfound after 31
        true after 31
        notfound after 31
        notfound after 31
        forEach notfound
        forEach after 31
        true after 3
        notfound after 31
        false after 3
        notfound after 31
        notfound after 31
        true after 31
        logged
        logged map
        -1
        logged any
        false
         30 40 50
        walk denied
        2
        
        """)
}

// --- ErrorPolyStdResult ---
private fun stdLoad(k: Int): FsError!String? {
    val v = try read(k)
    if (v == 30) return null
    return "s$v"
}

struct StdPoint(val x: Int, val name: String)

private fun stdPoint(k: Int): FsError!StdPoint = StdPoint(try read(k), "p")

private fun stdSlow(k: Int): Timeout!Long { if (k > 0) return Timeout(k); return 7L }

private fun stdCode(r: Result<Int, FsError>): Int =
    try r.unwrap() catch { is Missing -> -1; is Denied -> -2 }

@Test
fun stdResult() {
    assertThat(captureOutput {
        val a = resultOf { try read(3) }
        val b = resultOf { try read(1) }
        println("${a.isOk()} ${a.isError()} ${b.isOk()} ${b.isError()}")
        println("${stdCode(a)} ${stdCode(b)} ${a.valueOrNull() ?: -5} ${b.valueOrNull() ?: -5}")
        println("${a.errorOrNull() == null} ${b.errorOrNull() == Missing}")
        println("${resultOf { 42 }.unwrap() + 1} ${resultOf { true }.unwrap()} ${resultOf { 2.5 }.unwrap()}")

        val x: Result<Int, FsError> = resultOk(3)
        val y: Result<Int, FsError> = resultErr(Denied)
        println("${stdCode(x)} ${stdCode(y)} ${resultOk<Int, FsError>(4).isOk()} ${resultErr<Int, FsError>(Missing).isOk()}")

        // A success holding null is not a failure.
        val none = resultOf { try stdLoad(3) }
        val failed = resultOf { try stdLoad(1) }
        println("${none.isOk()} ${failed.isOk()} ${none.valueOrNull() == null} ${failed.valueOrNull() == null}")
        println(try none.unwrap() catch { else -> "failed" })
        println(try failed.unwrap() catch { else -> "failed" })
        println("${none == failed} ${failed == resultOf { try stdLoad(1) }} ${failed == resultOf { try stdLoad(2) }}")
        println("${none == resultOf { try stdLoad(3) }} ${failed.hashCode() == resultOf { try stdLoad(1) }.hashCode()}")

        val p = resultOf { try stdPoint(4) }
        val q = resultOf { try stdPoint(1) }
        println("${(try p.unwrap() catch { else -> StdPoint(0, "") }).name} ${q.isError()} ${q.valueOrNull() == null}")
        println("${p == q} ${p == resultOf { try stdPoint(4) }} ${q == resultOf { try stdPoint(1) }}")
        val boxed: Any = q
        println("${boxed.equals(q)} ${boxed.hashCode() == q.hashCode()}")

        println(try resultOf { try stdSlow(0) }.unwrap() catch { is Timeout -> -1L })
        println(resultOf { try stdSlow(9) }.errorOrNull()!!.ms)

        val all = ArrayList<Result<String?, FsError>>()
        for (i in 0 until 500) all.add(resultOf { try stdLoad(i % 5) })
        var sum = 0
        all.forEach { sum += (try it.unwrap() catch { else -> "error" })?.length ?: 1 }
        println("${all.all { it.isOk() }} ${all.indexOfFirst { it.isError() }} $sum")
        println("${all.indexOf(resultErr<String?, FsError>(Denied))} ${all.contains(resultOk<String?, FsError>(null))}")
        val resultSet = HashSet<Result<Int, FsError>>()
        for (i in 0 until 40) resultSet.add(resultOf { try read(i % 6) })
        println(resultSet.size())
        val mapped = try all.map { try it.unwrap() } catch { else -> return println("map " + name(ex)) }
        println(mapped.size())
    }).isEqualTo("""
        true false false true
        30 -1 30 -5
        true true
        43 true 2.5
        3 -2 true false
        true false true true
        null
        failed
        false true false
        true true
        p true true
        false true true
        true true
        7
        9
        false 1 1600
        2 true
        6
        map notfound
        
        """)
}

// --- ErrorPolyStructOverload ---
fun <T> describe(x: T): String = "value"
fun <T, error E> describe(x: Result<T, E>): String = if (x.isOk()) "result ok" else "result failed"

@Test
fun structOverload() {
    assertThat(captureOutput {
        println(describe(7))
        println(describe(resultOf { 42 }))
        println(describe(resultOf { try read(1) }))
        println(describe(resultOk<String>("s")))
    }).isEqualTo("""
        value
        result ok
        result failed
        result ok
        
        """)
}
