// Ported from tests/compiler/errors.cpp: runtime error handling for try! and
// fallible main.

package language.error_values

import kit.collection.*
import kit.core.*
import kit.test.*

error object Missing
error object Denied
error class Timeout(val ms: Int)
error set FsError = { Missing, Denied }
error set NetError = { FsError, Timeout }

private fun read(k: Int): FsError!Int {
    if (k == 1) return Missing
    if (k == 2) return Denied
    return k * 10
}

fun net(k: Int): NetError!Int {
    if (k == 3) return Timeout(250)
    return try read(k)
}

fun name(e: NetError): String = when (e) {
    is Timeout -> "timeout ${e.ms}"
    is Missing -> "notfound"
    is Denied -> "denied"
}

private fun errorOf(body: () -> Unit): String = assertThrows(body).message

@Test
fun tryBangTraps() {
    assertThat(errorOf { println(try! read(1)) }).contains("unhandled error")
}

private fun fallibleErrorMain(): Error!Unit {
    println(try read(1))
}

private fun fallibleFsMain(): FsError!Unit {
    return Denied
}

@Test
fun fallibleMainUnhandledErrors() {
    assertThat(errorOf { try! fallibleErrorMain() }).contains("unhandled error")
    assertThat(errorOf { try! fallibleFsMain() }).contains("unhandled error")
}

// --- ErrorsObjects ---
private fun same(e: NetError): Boolean = e === Missing

@Test
fun errorsObjects() {
    assertThat(captureOutput {
        println(same(Missing))
        val a = try read(1) catch { else -> return println(ex === Missing) }
    }).isEqualTo("""
        true
        true
        
        """)
}

// --- ErrorsObjectsBad ---
error class Bad(val name: String, val code: Long)

private fun checkValue(): !Unit { return Bad("zero", 7L) }

@Test
fun errorsObjectsBad() {
    assertThat(captureOutput {
        println(Denied === Denied)
        println(Timeout(1) === Timeout(1))
        try checkValue() catch { is Bad -> println(ex.name + " " + ex.code.toString()) }
        println(Missing)
    }).isEqualTo("""
        true
        false
        zero 7
        language.error_values.Missing
        
        """)
}

// --- ErrorsCatchBranches ---
private fun describeNet(k: Int): String {
    val v = try net(k) catch {
        is Timeout -> return "t " + ex.ms.toString()
        is FsError -> return "io " + name(ex)
    }
    return "ok " + v.toString()
}

@Test
fun errorsCatchBranches() {
    assertThat(captureOutput {
        for (k in 0..<4) println(describeNet(k))
    }).isEqualTo("""
        ok 0
        io notfound
        io denied
        t 250
        
        """)
}

// --- ErrorsCatchControlFlow ---
@Test
fun errorsCatchControlFlow() {
    assertThat(captureOutput {
        var s = 0
        for (i in 0..<9) {
            val v = try net(if (i == 1) 1 else i) catch {
                is Missing -> continue
                is Timeout -> ex.ms
                is Error -> break
            }
            s += v
        }
        println(s)
        try read(1) catch { else -> println("caught") }
    }).isEqualTo("""
        0
        caught
        
        """)
}

// --- ErrorsOrdinaryValues ---
class Holder(var last: NetError?)

fun show(e: FsError): String = when (e) {
    Missing -> "nf"
    Denied -> "de"
}

@Test
fun errorsOrdinaryValues() {
    assertThat(captureOutput {
        val e: FsError = Missing
        val wide: NetError = e
        val root: Error = wide
        println(name(wide))
        println(show(e))
        println(e == Denied)
        val list = ArrayList<FsError>()
        list.add(Missing)
        list.add(Denied)
        for (x in list) println(name(x))
        val h = Holder(null)
        println(h.last == null)
        h.last = Timeout(4)
        val last = h.last
        if (last is Timeout) println(last.ms)
        println(root is FsError)
        println(root is Timeout)
        val any: Any = Timeout(1)
        println(any is NetError)
        println(any is FsError)
        println(any is Error)
    }).isEqualTo("""
        notfound
        nf
        false
        notfound
        denied
        true
        4
        true
        false
        true
        false
        true
        
        """)
}

// --- ErrorsNestedSets ---
error object Busy
error set Deep = { NetError, FsError, Busy, Missing }

private fun deep(k: Int): Deep!Int {
    if (k == 9) return Busy
    return try net(k)
}

private fun showDeep(k: Int): String {
    val v = try deep(k) catch {
        is NetError -> return name(ex)
        is Busy -> return "busy"
    }
    return v.toString()
}

@Test
fun errorsNestedSets() {
    assertThat(captureOutput {
        for (k in 0..<4) println(showDeep(k))
        println(try deep(9) catch { is FsError -> -1
            else -> -2 })
    }).isEqualTo("""
        0
        notfound
        denied
        timeout 250
        -2
        
        """)
}

// --- ErrorsTryForms ---
private fun maybe(k: Int): FsError!String? {
    if (k == 0) return null
    if (k == 1) return Missing
    return "s$k"
}

private fun twice(k: Int): FsError!Int {
    val a = try read(k)
    return a + try read(k)
}

class P(val a: Int)

private fun make(k: Int): FsError!P = if (k > 0) P(k) else { return Denied }

@Test
fun errorsTryForms() {
    assertThat(captureOutput {
        println(try? read(1) ?: -1)
        println(try? read(5) ?: -1)
        println(try? maybe(0) ?: "none")
        println(try? maybe(1) ?: "none")
        println(try? maybe(2) ?: "none")
        println(try! read(7))
        println((try! maybe(3))!!)
        println(try? twice(4) ?: -1)
        println(try? twice(2) ?: -1)
        println((try! make(3)).a)
        println((try? make(0))?.a ?: -1)
        println(try? read(1) ?: try? read(4) ?: 0)
        println("v=${try! read(1 + 2)}")
    }).isEqualTo("""
        -1
        50
        none
        none
        s2
        70
        s3
        80
        -1
        3
        -1
        40
        v=30
        
        """)
}

// --- ErrorsFallibleMain ---
private fun fallibleZeroMain(): !Unit { println(try read(2 - 2)) }

@Test
fun errorsFallibleMain() {
    assertThat(captureOutput { try! fallibleZeroMain() }).isEqualTo("""
        0
        
        """)
}

// --- ErrorsInferredSets ---
private fun helper(k: Int): !Int = try net(k)

private fun even(n: Int): !Boolean {
    if (n == 100) return Missing
    if (n == 0) return true
    return try odd(n - 1)
}

private fun odd(n: Int): !Boolean {
    if (n == 51) return Timeout(n)
    if (n == 0) return false
    return try even(n - 1)
}

class C {
    fun ping(k: Int): !Int {
        if (k == 0) return Timeout(1)
        return try pong(k - 1)
    }
    fun pong(k: Int): !Int {
        if (k == 0) return Denied
        return try ping(k - 1)
    }
}

private fun <T> get(x: T, fail: Boolean): !T {
    if (fail) return Missing
    return x
}

private fun inferredPick(k: Int): !Int = if (k > 0) k else { return if (k == 0) Missing else Denied }

private fun none(): !Int = 4

private fun alsoNone(): Int = none() + try none()

@Test
fun errorsInferredSets() {
    assertThat(captureOutput {
        for (k in 0..<4) {
            val v = try helper(k) catch {
                is NetError -> -1
            }
            println(v)
        }
        println(try? even(10) ?: false)
        val r = try even(120) catch {
            is Missing -> false
            is Timeout -> ex.ms == 51
        }
        println(r)
        println(try? C().ping(3) ?: -5)
        println(try? get(1, false) ?: -1)
        println(try? get(2, true) ?: -1)
        println(try! get("z", false))
        println(try inferredPick(0) catch { is FsError -> if (ex === Missing) -1 else -2 })
        println(alsoNone())
    }).isEqualTo("""
        0
        -1
        -1
        -1
        true
        false
        -5
        1
        -1
        z
        -1
        8
        
        """)
}

// --- ErrorsVirtualValues ---
trait Source {
    fun load(k: Int): FsError!Int
    fun safe(k: Int): FsError!Int = try load(k)
}

class Good : Source { override fun load(k: Int): FsError!Int = k }
class Lazy : Source { override fun load(k: Int): !Int = Missing }

trait Base { fun f(k: Int): FsError!Int }
class Derived : Base { override fun f(k: Int): FsError!Int = try read(k) }

trait Box<T> {
    val v: T
    fun get(): Missing!T = v
}

class Empty : Box<Int> {
    override val v: Int = 3
    override fun get(): Missing!Int { return Missing }
}

class StrBox : Box<String> { override val v: String = "k" }

private fun apply(f: (Int) -> FsError!Int, x: Int): NetError!Int = try f(x)

@Test
fun errorsVirtualValues() {
    assertThat(captureOutput {
        val sources = ArrayList<Source>()
        sources.add(Good())
        sources.add(Lazy())
        for (s in sources) println(try? s.safe(9) ?: -9)
        val b: Base = Derived()
        println(try? b.f(1) ?: -1)
        println(try! b.f(4))
        val boxed: Box<Int> = Empty()
        println(try? boxed.get() ?: -1)
        println(try! StrBox().get())
        println(try! apply({ x -> try read(x) }, 6))
        println(try? apply({ x -> try read(x) }, 2) ?: -2)
        var base = 100
        val g: (Int) -> FsError!Int = { x -> base + try read(x) }
        println(try? g(3) ?: 0)
    }).isEqualTo("""
        9
        -9
        -1
        40
        -1
        k
        60
        -2
        130
        
        """)
}

// --- ErrorsStructOptional ---
struct Point(val x: Int, val label: String)

private fun point(k: Int): FsError!Point {
    if (k < 0) return Denied
    return Point(k, "p$k")
}

private fun move(k: Int): FsError!Point {
    val p = try point(k)
    return Point(p.x + 1, p.label)
}

private fun opt(k: Int): FsError!Int? {
    if (k == 0) return null
    if (k == 1) return Missing
    return k
}

@Test
fun errorsStructOptional() {
    assertThat(captureOutput {
        val p = try! move(3)
        println(p.x.toString() + p.label)
        println((try? move(-1))?.x ?: -1)
        for (k in 0..<3) {
            val o = try? opt(k)
            if (o != null) println(o + 1) else println("null")
        }
    }).isEqualTo("""
        4p3
        -1
        null
        null
        3
        
        """)
}

// --- ErrorsSuccessValues ---
private fun successPick(k: Int): NetError!Missing {
    if (k == 0) return Denied
    return Missing
}

private fun successAny(k: Int): Missing!Any {
    if (k == 0) return Missing
    return "any"
}

@Test
fun errorsSuccessValues() {
    assertThat(captureOutput {
        println(try! successPick(1) === Missing)
        println((try? successPick(0)) == null)
        println((try? successAny(0)) == null)
        println(try! successAny(1))
    }).isEqualTo("""
        true
        true
        true
        any
        
        """)
}
