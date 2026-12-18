// Ported from tests/compiler/construction.cpp: object-literal vs trailing-lambda
// disambiguation runtime behaviour and construction literal forms.

package language.construction

import kit.core.*
import kit.test.*

class DisambigRunner {
    val n: Int
    constructor fun new(n: Int): DisambigRunner = DisambigRunner { n }
}

private fun disambigRun(f: () -> Int): Int = f()

private fun constructionDisambigFirst(): Int {
    val a = 3
    val b = 4
    var r = 0
    if (a < b) r += 1
    val x = disambigRun { a + b }
    return r + x * 10 + DisambigRunner(a).n * 100
}

class DisambigHold {
    val f: () -> Int
    constructor fun new(f: () -> Int): DisambigHold = DisambigHold { f }
    constructor fun fixed(): DisambigHold = DisambigHold({ 7 })
    constructor fun literal(): DisambigHold = DisambigHold { f = { 8 } }
}

private fun constructionDisambigSecond(): Int =
    DisambigHold.fixed().f() * 10 + DisambigHold.literal().f()

@Test
fun constructionDisambiguation() {
    assertThat(constructionDisambigFirst()).isEqualTo(371)
    assertThat(constructionDisambigSecond()).isEqualTo(78)
}

class Person {
    val name: String
    var age: Int
    constructor fun new(name: String): Person = Person { name = name, age = 1 }
    constructor fun of(name: String, age: Int): Person = Person { name, age }
    constructor fun of(age: Int): Person = Person { name = "anon", age }
    constructor fun twin(p: Person): Person {
        val a = p.age + 100
        return Person { name = p.name, age = a }
    }
    fun show(): String = "$name:$age"
}

@Test
fun constructionNamedOverloaded() {
    assertThat(captureOutput {
        println(Person("bob").show())
        println(Person.of("al", 4).show())
        println(Person.of(9).show())
        println(Person.twin(Person.of("z", 2)).show())
    }).isEqualTo("bob:1\nal:4\nanon:9\nz:102\n")
}

class Cfg {
    val name: String
    val size: Int = 10
    var flag: Boolean = false
    lateinit var note: String
    constructor fun plain(name: String): Cfg = Cfg { name }
    constructor fun big(name: String): Cfg = Cfg { name = name, size = 99, flag = true }
    constructor fun multi(name: String): Cfg = Cfg {
        name
        size = 7,
        flag = true,
    }
    fun show(): String = "$name $size $flag"
}

class Empty {
    var n: Int = 3
    constructor fun new(): Empty = Empty { }
    constructor fun braces(): Empty = Empty {}
}

@Test
fun constructionLiteralForms() {
    assertThat(captureOutput {
        println(Cfg.plain("a").show())
        println(Cfg.big("b").show())
        println(Cfg.multi("c").show())
        println(Empty().n + Empty.braces().n)
    }).isEqualTo("a 10 false\nb 99 true\nc 7 true\n6\n")
}

error object Bad
error object Zero

class FailableItem {
    val label: String
    constructor fun new(label: String): FailableItem = FailableItem { label }
    constructor fun checked(label: String): Bad!FailableItem {
        if (label == "") return Bad
        return FailableItem { label = label }
    }
    constructor fun maybe(label: String): FailableItem? {
        if (label == "") return null
        return FailableItem { label }
    }
    constructor fun trapping(n: Int): !FailableItem {
        if (n < 0) return Zero
        return FailableItem { label = "t" + n.toString() }
    }
}

@Test
fun constructionFailable() {
    assertThat(captureOutput {
        println(FailableItem.maybe("")?.label ?: "none")
        println(FailableItem.maybe("q")?.label ?: "some")
        val r = try FailableItem.checked("") catch { else -> FailableItem("fallback") }
        println(r.label)
        println((try FailableItem.checked("ok") catch { else -> FailableItem("bad") }).label)
        println((try FailableItem.trapping(3) catch { else -> FailableItem("bad") }).label)
        try FailableItem.trapping(-1) catch { is Zero -> println("zero") }
    }).isEqualTo("none\nq\nfallback\nok\nt3\nzero\n")
}

trait Named {
    val label: String
    var hits: Int = 0
    fun describe(): String = "$label/$hits"
}

trait Counter {
    var n: Int = 10
    init { n = n + 1 }
}

class TraitItem : Named, Counter {
    override val label: String
    val extra: Int = 5
    constructor fun new(label: String): TraitItem = TraitItem { label }
    constructor fun hit(label: String, hits: Int): TraitItem = TraitItem { label, hits }
    fun count(): Int = n
}

class Wrap : Named by inner {
    val inner: TraitItem
    constructor fun new(inner: TraitItem): Wrap = Wrap { inner }
}

@Test
fun constructionTraits() {
    assertThat(captureOutput {
        val i = TraitItem("x")
        println(i.describe())
        println(i.count())
        println(i.extra)
        val j = TraitItem.hit("y", 4)
        println(j.describe())
        println(j.count())
        println(Wrap(j).describe())
    }).isEqualTo("x/0\n11\n5\ny/4\n11\ny/4\n")
}
