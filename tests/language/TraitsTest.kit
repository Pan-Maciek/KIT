// Ported from tests/compiler/traits.cpp: trait properties, defaults, init order,
// catch traits and diamond inheritance runtime behaviour.

package language.traits

import kit.core.*
import kit.test.*

trait PropSized {
    val size: Int
    val isEmpty: Boolean get() = size == 0
}

class PropBox(val size: Int) : PropSized

class PropRect(val w: Int, val h: Int) : PropSized {
    override val size: Int get() = w * h
}

trait PropCounter {
    var count: Int = 0
    fun bump(): Int {
        count = count + 1
        return count
    }
}

class PropC1 : PropCounter

@Test
fun traitsPropertiesAbstractComputedStored() {
    val a: PropSized = PropBox(0)
    val b: PropSized = PropRect(2, 3)
    val c = PropC1()
    c.bump()
    val t: PropCounter = c
    t.bump()
    var r = 0
    if (a.isEmpty) r += 1
    if (!b.isEmpty) r += 2
    if (b.size == 6) r += 4
    if (c.count == 2) r += 8
    assertThat(r).isEqualTo(15)
}

trait ComputedT { var x: Int }

class ComputedC : ComputedT {
    var store: Int = 0
    var x: Int
        get() = store
        set(v) { store = v }
}

@Test
fun traitsComputedVarThroughTraitReceiver() {
    val c = ComputedC()
    val t: ComputedT = c
    t.x = 5
    t.x += 2
    assertThat(c.x).isEqualTo(7)
}

sealed trait LateinitExpr {
    val loc: Int
    lateinit var type: String
    var mutates: Boolean = false
    fun render(): String
}

class LateinitIntLit(val loc: Int, val value: Long) : LateinitExpr {
    override fun render(): String = value.toString()
}

class LateinitAdd(val loc: Int, val l: LateinitExpr, val r: LateinitExpr) : LateinitExpr {
    override fun render(): String = l.render() + "+" + r.render()
}

private fun lateinitEval(e: LateinitExpr): Long = when (e) {
    is LateinitIntLit -> e.value
    is LateinitAdd -> lateinitEval(e.l) + lateinitEval(e.r)
}

@Test
fun traitsLateinitAndSealedWhen() {
    val e: LateinitExpr = LateinitAdd(1, LateinitIntLit(2, 3L), LateinitIntLit(3, 4L))
    e.type = "int"
    e.mutates = true
    var r = 0
    if (lateinitEval(e) == 7L) r += 1
    if (e.render() == "3+4") r += 2
    if (e.type == "int" && e.mutates) r += 4
    assertThat(r).isEqualTo(7)
}

private var finalCloseLog = ""

trait FinalCloseable {
    private var closed: Boolean = false
    fun isClosed(): Boolean = closed
    fun close() {
        if (closed) return
        closed = true
        onClose()
    }
    protected fun onClose()
    final fun twice(): Int {
        close()
        close()
        return name().length
    }
    fun name(): String
}

class FinalSocket(val fd: Int) : FinalCloseable {
    override protected fun onClose() { finalCloseLog = finalCloseLog + "closed" + fd.toString() }
    override fun name(): String = "sock"
}

trait FinalA {
    private var dirty: Boolean = false
    fun markA() { dirty = true }
    fun dirtyA(): Boolean = dirty
}

trait FinalB {
    private var dirty: Boolean = false
    fun markB() { dirty = true }
    fun dirtyB(): Boolean = dirty
}

class FinalAB : FinalA, FinalB

@Test
fun traitsFinalProtectedAndPrivateFields() {
    finalCloseLog = ""
    val s = FinalSocket(7)
    val c: FinalCloseable = s
    var r = 0
    if (!c.isClosed()) r += 1
    if (c.twice() == 4) r += 2
    if (c.isClosed()) r += 4
    if (finalCloseLog == "closed7") r += 8
    val ab = FinalAB()
    ab.markA()
    if (ab.dirtyA() && !ab.dirtyB()) r += 16
    assertThat(r).isEqualTo(31)
}

private var traitParamLog = ""

trait ParamResource(path: String) {
    private val fd: Int = path.length
    var tag: String = path + "!"
    fun fdv(): Int = fd
    init { traitParamLog = traitParamLog + "init:" + path + ";" }
}

trait ParamManaged : ParamResource {
    fun managed(): Boolean = true
}

class ParamCfg(val path: String) : ParamManaged, ParamResource(path)

@Test
fun traitsParamsInitAndOrder() {
    traitParamLog = ""
    val cfg = ParamCfg("hello")
    var r = 0
    if (cfg.fdv() == 5 && cfg.tag == "hello!") r += 1
    if (traitParamLog == "init:hello;") r += 2
    if (cfg.managed()) r += 4
    assertThat(r).isEqualTo(7)
}

// `val` / `var` trait parameters are the parameter plus a stored field of the same name.
trait ParamFields(val x: Int, private val y: Int, var z: Int) {
    fun sum(): Int = x * 2 + y + z
}

class ParamFieldsImpl : ParamFields(10, 1, 5)

private fun paramFieldsX(f: ParamFields): Int = f.x

@Test
fun traitsValVarParameters() {
    val b = ParamFieldsImpl()
    b.z = 7
    var r = 0
    if (b.x == 10 && paramFieldsX(b) == 10) r += 1
    if (b.sum() == 28) r += 2
    assertThat(r).isEqualTo(3)
}

// A hot function that builds an object of a class with trait parameters and reads the fields back, directly and
// through the trait: the optimizing tiers inline the constructor, setters and getters of the new object.
private fun paramFieldsHot(n: Int): Int {
    val b = ParamFieldsImpl()
    b.z = n
    return b.x + paramFieldsX(b) + b.sum()
}

@Test
fun traitsValVarParametersHotPath() {
    var total = 0
    var i = 0
    while (i < 5000) {
        total += paramFieldsHot(i % 3)
        i += 1
    }
    // x = 10, y = 1: 10 + 10 + (20 + 1 + z) with z cycling 0, 1, 2
    var expected = 0
    i = 0
    while (i < 5000) {
        expected += 41 + i % 3
        i += 1
    }
    assertThat(total).isEqualTo(expected)
}

trait CatchTagged { val tag: String }

class CatchMyEx(val code: Int) : Exception, CatchTagged {
    val message: String = "my"
    override val tag: String get() = "t" + code.toString()
}

private fun catchThrower(n: Int) { if (n > 0) throw CatchMyEx(n) }

@Test
fun traitsCatchAndThrow() {
    var r = 0
    try {
        catchThrower(5)
    } catch (t: CatchTagged) {
        if (t.tag == "t5") r += 1
    }
    val tg: CatchTagged = CatchMyEx(9)
    try {
        throw tg
    } catch (x: CatchMyEx) {
        if (x.code == 9) r += 2
    }
    assertThat(r).isEqualTo(3)
}

trait DiamondBase { var x: Int = 4 }
trait DiamondA : DiamondBase
trait DiamondB : DiamondBase
class DiamondC : DiamondA, DiamondB
class DiamondQ : DiamondBase

@Test
fun traitsDiamondAndInheritedClass() {
    val c = DiamondC()
    c.x += 1
    val result = c.x * 10 + DiamondQ().x
    assertThat(result).isEqualTo(54)
}

var log = ""
trait T { var a: Int = mark(1)
    init { log = log + "T-init;" } }
fun mark(n: Int): Int { log = log + "f" + n.toString() + ";"
    return n }
class C : T {
    val b: Int = mark(2)
    init { log = log + "C-init;" }
}

@Test
fun traitsInitOrder() {
    assertThat(captureOutput {
        log = ""
        C()
        println(log)
    }).isEqualTo("f1;f2;C-init;T-init;\n")
}

// Ported from tests/integration/linking.cpp: overloads share a name and bind by signature.
trait OvSink {
    fun put(x: Int): Int = x
    fun put(s: String): Int = 2
}
class OvSinkImpl : OvSink {
    override fun put(x: Int): Int = 30
}
private fun ovAbs(x: Int): Int = x
private fun ovAbs(x: Long): Long = x

@Test
fun traitsOverloadsShareAName() {
    val w: OvSink = OvSinkImpl()
    val d = ovAbs(7L)
    // put(Int) is implemented by the class, put(String) is the trait's default.
    assertThat(w.put(1) + w.put("x") + ovAbs(1)).isEqualTo(30 + 2 + 1)
    assertThat(d).isEqualTo(7L)
}
