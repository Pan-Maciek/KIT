// Ported from tests/compiler/inheritance.cpp: traits, sealed traits, casts and type tests.

package language.inheritance

import kit.core.*
import kit.test.*

private fun errorOf(body: () -> Unit): String = assertThrows(body).message

var log = ""

trait Animal {
    val name: String
    init {
        log = log + "A:" + name + ";"
    }
    fun speak(): String = "..."
    fun intro(): String = name + ":" + speak()
}

class Cat(val name: String) : Animal

trait Dog : Animal {
    val breed: String
    init {
        log = log + "D:" + breed + ";"
    }
    override fun speak(): String = "woof(...)"
}

class Rex(val name: String, val breed: String) : Dog

trait Puppy : Dog {
    val age: Int
    init {
        log = log + "P;"
    }
}

class Pip(val name: String, val breed: String, val age: Int) : Puppy {
    override fun speak(): String = "yip+woof(...)"
}

trait Shape {
    val id: Int
    fun area(): Int
    fun tag(): Int = id * 10
}

class Rect(val id: Int, val w: Int, val h: Int) : Shape {
    override fun area(): Int = w * h
    override fun tag(): Int = id * 10 + 1
}

class Square(val id: Int, val side: Int) : Shape {
    override fun area(): Int = side * side
}

fun totalArea(shapes: Array<Shape>): Int {
    var s = 0
    for (sh in shapes) s += sh.area() + sh.tag()
    return s
}

@Test
fun traitsDispatchAndInitOrder() {
    val a: Animal = Cat("Cat")
    val d: Animal = Rex("Rex", "Lab")
    val p: Animal = Pip("Pip", "Pug", 1)
    var ok = 0
    if (a.intro() == "Cat:...") ok += 1
    if (d.intro() == "Rex:woof(...)") ok += 2
    if (p.intro() == "Pip:yip+woof(...)") ok += 4
    if (log == "A:Cat;A:Rex;D:Lab;A:Pip;D:Pug;P;") ok += 8

    val shapes = arrayOf<Shape>(Rect(1, 3, 4), Square(2, 5))
    // Rect: area=12, tag=11; Square: area=25, tag=20 -> 68
    if (totalArea(shapes) == 68) ok += 16

    // Join of sibling implementors yields their common trait.
    val chosen: Shape = if (ok > 0) Rect(3, 2, 2) else Square(4, 3)
    if (chosen.area() == 4) ok += 32

    // Allocate garbage to ensure subclass ref runs survive GC.
    var i = 0
    while (i < 150) {
        val junk = Array<Int>(64)
        junk[0] = i
        i++
    }
    if (p.intro() == "Pip:yip+woof(...)" && d.name == "Rex" && (d as Rex).breed == "Lab" && (p as Pip).age == 1) ok += 64
    assertThat(ok).isEqualTo(127)
}

trait Named {
    fun label(): String
    fun doubled(): String = label() + label()
}

trait Weighted : Named {
    fun weight(): Int
}

class Item(val title: String, val w: Int) : Weighted {
    override fun label(): String = title
    override fun weight(): Int = w
}

enum class Priority(val w: Int) : Weighted {
    Low(1),
    High(10);

    override fun label(): String = name
    override fun weight(): Int = w
}

fun sumNamed(xs: Array<Named>): Int {
    var total = 0
    for (x in xs) total += x.doubled().length
    return total
}

fun sumWeighted(xs: Array<Weighted>): Int {
    var total = 0
    for (x in xs) total += x.weight() + x.label().length
    return total
}

@Test
fun interfacesDefaultMethodsAndEnums() {
    val item = Item("box", 5)
    val named = arrayOf<Named>(item, Priority.Low, Priority.High)
    val weighted = arrayOf<Weighted>(item, Priority.Low, Priority.High)
    // doubled lengths: "boxbox"=6, "LowLow"=6, "HighHigh"=8 -> 20
    // weighted: (5+3) + (1+3) + (10+4) = 26
    assertThat(sumNamed(named) * 100 + sumWeighted(weighted)).isEqualTo(2026)
}

sealed trait Expr
class Num(val v: Int) : Expr
sealed trait BinOp : Expr {
    val lhs: Expr
    val rhs: Expr
}
class Add(val lhs: Expr, val rhs: Expr) : BinOp
class Mul(val lhs: Expr, val rhs: Expr) : BinOp

fun eval(e: Expr): Int = when (e) {
    is Num -> e.v
    is Add -> eval(e.lhs) + eval(e.rhs)
    is Mul -> eval(e.lhs) * eval(e.rhs)
}

fun evalOpt(e: Expr?): Int = when (e) {
    null -> -1
    is Num -> e.v
    is BinOp -> eval(e.lhs) + eval(e.rhs)
}

sealed trait Outcome
class Ok(val value: Int) : Outcome
class Err(val code: Int) : Outcome

fun unwrap(r: Outcome): Int = when (r) {
    is Ok -> r.value
    is Err -> -r.code
}

@Test
fun sealedClassesExhaustiveWhenAndSmartCasts() {
    val tree: Expr = Mul(Add(Num(2), Num(3)), Num(4))  // (2 + 3) * 4 = 20
    val r1 = eval(tree)
    val r2 = evalOpt(null)                             // -1
    val r3 = evalOpt(Add(Num(7), Num(8)))              // 15
    val r4 = unwrap(Ok(100)) + unwrap(Err(7))          // 93
    assertThat(r1 * 10000 + (r2 + 10) * 1000 + r3 * 100 + r4)
        .isEqualTo(20 * 10000 + 9 * 1000 + 15 * 100 + 93)
}

trait Tag
trait Base { val x: Int }
class SubA(val x: Int, val a: Int) : Base, Tag
class SubB(val x: Int, val b: Int) : Base

fun probe(v: Base?): Int {
    if (v !is SubA) {
        val sb = v as? SubB ?: return -1
        return sb.x + sb.b
    }
    // Smart-cast to non-null SubA after `if (v !is SubA) return`!
    return v.x + v.a
}

fun checkAndOr(v: Base?): Int {
    if (v is SubA && v.a > 5) return v.a * 10
    val nullableA: SubA? = v as SubA?
    return nullableA?.a ?: 0
}

trait CastRoot
class B : CastRoot
class C : CastRoot
class A

@Test
fun isAndAsCastsAndSmartCasts() {
    val a: Base = SubA(10, 7)
    val b: Base = SubB(20, 3)
    var ok = 0
    if (a is SubA && a is Base && a is Tag && a !is SubB) ok += 1
    if (b is SubB && b !is Tag) ok += 2
    val n: Base? = null
    if (!(n is SubA) && (n is SubA?) && (n as SubA?) == null && (n as? SubA) == null) ok += 4
    if (probe(a) == 17 && probe(b) == 23 && probe(null) == -1) ok += 8
    if (checkAndOr(a) == 70 && checkAndOr(null) == 0) ok += 16
    val castBack = a as SubA
    if (castBack.a == 7) ok += 32
    assertThat(ok).isEqualTo(63)
    assertThat(errorOf {
        val x: CastRoot = B()
        val c = x as C
        assertTrue(c is C, "unreachable")
    }).contains("cannot cast language.inheritance.B to language.inheritance.C")
    assertThat(errorOf {
        val x: A? = null
        val a2 = x as A
        assertTrue(a2 != null, "unreachable")
    }).contains("null reference")
}

sealed trait OutcomeG<T>
class OkG<T>(val value: T) : OutcomeG<T>
class FailG<T>(val message: String) : OutcomeG<T>

trait ShapeG<T> { fun get(): T }
class Box<T>(val v: T) : ShapeG<T> { override fun get(): T = v }
trait Two<X, Y> { val x: X; val y: Y }
class Swap<K, V>(b: V, a: K) : Two<V, K> {
    override val x: V = b
    override val y: K = a
}
class IntFirst<T>(val y: T) : Two<Int, T> {
    override val x: Int = 1
}
sealed trait Res<T>
class Good<T>(val v: T) : Res<T>
class Bad<T>(val code: Int) : Res<T>

fun pick(o: OutcomeG<Int>?): Int {
    if (o is FailG) return -1
    if (o !is OkG) return -2
    return o.value
}
fun viaWhen(o: OutcomeG<Int>): Int = when (o) {
    is OkG -> o.value
    is FailG -> -3
}
fun viaCast(o: OutcomeG<Int>): Int {
    val f = o as? FailG ?: return 7
    return 9
}
fun viaSubjectVar(o: OutcomeG<Int>): Int = when (val r = o) {
    is OkG -> r.value * 2
    else -> -4
}
fun asShape(s: ShapeG<Int>): Int = if (s is Box) s.v + 1 else 0
fun asShapeOf(b: Box<Int>): Int = if (b is ShapeG) b.get() * 2 else 0
fun swapped(t: Two<Int, String>): Int = if (t is Swap) t.x * 100 + t.y.length else 0
fun fixedFirst(t: Two<Int, String>): Int = if (t is IntFirst) t.y.length else 0
fun nullable(r: Res<Int>?): Int = when (r) {
    null -> 0
    is Good -> r.v
    is Bad -> -r.code
}
fun notIs(r: Res<Int>): Int {
    if (r !is Good) return -5
    return r.v
}
fun cast(r: Res<Int>): Int = (r as Good).v
fun exhaustive(r: Res<Int>): Int = when (r) {
    is Good -> 1
    is Bad -> 2
}

@Test
fun typeTestInfersTypeArguments() {
    // `is`, `!is`, `as`, `as?` and `when` take the type arguments of a generic
    // target from the subject's type (Kotlin's rule), including through
    // supertypes that reorder or fix arguments, and nullable subjects.
    val a: OutcomeG<Int> = OkG(40)
    val b: OutcomeG<Int> = FailG("x")
    val t: Two<Int, String> = Swap(3, "hi")
    val r: Res<Int> = Good(8)
    val f: Two<Int, String> = IntFirst("abc")
    val result = pick(a) + viaWhen(b) + viaCast(b) + viaSubjectVar(a) +
      pick(null) + asShape(Box(41)) + asShapeOf(Box(4)) + swapped(t) +
      nullable(r) + notIs(Bad(2)) + cast(r) + exhaustive(r) + fixedFirst(f)
    // 40 - 3 + 9 + 80 - 2 + 42 + 8 + 302 + 8 - 5 + 8 + 1 + 3
    assertThat(result).isEqualTo(491)
}
