// Ported from tests/compiler/exceptions.cpp: exception traces and uncaught
// exception reporting.

package language.exceptions

import kit.collection.*
import kit.core.*
import kit.test.*

trait AppException : Exception
class AppError(val message: String) : AppException
class Missing(val message: String, val key: Int) : AppException

private fun raise(k: Int): Int {
    if (k == 1) throw Missing("missing", 41)
    if (k == 2) throw AppError("app")
    if (k == 3) throw IllegalStateException("state")
    return k * 10
}

private fun through(k: Int): Int = raise(k) + 1

private fun rethrowInner() {
    try {
        raise(1)
    } catch (e: Missing) {
        throw e
    }
}

private fun throwEmptyFromHelper() {
    throw IllegalStateException("")
}

private fun countOf(hay: String, needle: String): Int {
    var n = 0
    var at = hay.indexOf(needle)
    while (at >= 0) {
        n++
        at = hay.indexOf(needle, at + 1)
    }
    return n
}

// The trace with each frame's `(file:line:column)` cut off, for comparing whole traces.
private fun frameNames(trace: String): String {
    val out = StringBuilder()
    for (line in trace.lines()) {
        val at = line.indexOf(" (")
        if (at < 0) continue
        if (out.length > 0) out.append("\n")
        out.append(line.substring(0, at))
    }
    return out.toString()
}

private fun zero(): Int = 0

// --- ExceptionsClauses ---
private fun handle(k: Int): String {
    try {
        return "value ${through(k)}"
    } catch (e: Missing) {
        return "missing ${e.key}"
    } catch (e: AppException) {
        return "app ${e.message}"
    } catch (e: Exception) {
        return "other ${e.message}"
    }
}

// --- ExceptionsExpressions ---
private fun orElse(k: Int): Int = try { raise(k) } catch (e: AppException) { -1 }

private fun need(s: String?): String = s ?: throw IllegalStateException("no string")

// --- ExceptionsLoopsLambdas ---
trait Shape { fun area(): Int }

class Square(val side: Int) : Shape {
    override fun area(): Int = if (side < 0) throw IllegalStateException("negative") else side * side
}

private fun loops(): Int {
    var total = 0
    for (i in 0 until 10) {
        try {
            if (i == 2) continue
            if (i == 8) break
            if (i % 3 == 0) throw PanicException("x")
            total = total + i
        } catch (e: PanicException) {
            if (i == 6) continue
            total = total + 100
        }
    }
    return total
}

// --- ExceptionsHandlerLocals ---
struct P(var x: Int, var y: Int)

private fun nested(): Int {
    var n = 0
    try {
        try { n = 1; throw IllegalStateException("a") }
        catch (e: IllegalStateException) {
            n = 2
            try { n = 3; val z: String? = null; z!!; n = 99 }
            catch (e2: NullPointerException) { n = n * 10; throw ArithmeticException("b") }
        }
    } catch (e: ArithmeticException) {
        return n + e.message.length
    }
    return -1
}

private fun struct1(): Int {
    var p = P(1, 2)
    try {
        p.x = 10
        p = P(p.x, 20)
        p.y = p.y / zero()
    } catch (e: ArithmeticException) {
        return p.x * 100 + p.y
    }
    return 0
}

private fun smart(a: Int?): Int {
    var x: Int? = a
    if (x == null) return -1
    try {
        x = null
        throw PanicException("now")
    } catch (e: PanicException) {
        return if (x == null) 1 else 2
    }
}

// --- ExceptionsRuntimeFaults ---
class Node(var v: Int) { fun get(): Int = v }

private fun div(a: Int, b: Int): Int = a / b
private fun rem(a: Long, b: Long): Long = a % b
private fun field(n: Node?): Int = n!!.v
private fun method(n: Node?): Int = n!!.get()
private fun at(a: Array<Int>, i: Int): Int = a[i]
private fun make(n: Int): Array<Int> = Array<Int>(n) { 0 }
private fun cast(a: Any): Node = a as Node

// --- ExceptionsGlobalInit ---
val seed: Int = 10 / zero()

class Loud {
    override fun toString(): String { panic("toString failed") }
}

// --- ExceptionsTryBang ---
error object TryBangMissing
error class TryBangTimeout(val ms: Int)
error set TryBangError = { TryBangMissing, TryBangTimeout }

private fun tryBangGet(k: Int): TryBangError!Int {
    if (k == 1) return TryBangMissing
    if (k == 2) return TryBangTimeout(250)
    return k
}

private fun tryBangName(k: Int): String {
    try {
        return "ok ${try! tryBangGet(k)}"
    } catch (e: UnhandledErrorException) {
        return when (val error = e.error) {
            is TryBangTimeout -> "timeout ${error.ms}"
            is TryBangMissing -> "notfound"
            else -> "?"
        } + " [${e.message}]"
    }
}

// --- ExceptionsErrorsTogether ---
error object Bad

private fun checkValue(k: Int): !Int {
    if (k == 0) return Bad
    return raise(k)
}

private fun both(k: Int): !Int {
    try {
        val v = try checkValue(k)
        return v
    } catch (e: Missing) {
        return Bad
    }
}

private fun show(k: Int): String {
    try {
        val v = try both(k) catch { else -> return "error $k" }
        return "value $v"
    } catch (e: AppException) {
        return "exception ${e.message}"
    }
}

@Test
fun rethrowAndNestKeepTheFirstTrace() {
    val first = assertThrows {
        try {
            rethrowInner()
        } catch (e: IllegalStateException) {
            fail("wrong")
        }
    }
    assertTrue(first is AppException, "rethrown error keeps its class")
    assertTrue(first is Missing, "still the Missing instance")
    assertThat(first.message).isEqualTo("missing")
    assertThat(first.stackTrace).contains("  at language.exceptions.raise (")
    assertThat(first.stackTrace).contains("ExceptionsTest.k:15:17)\n  at language.exceptions.rethrowInner (")
    assertThat(first.stackTrace).contains("ExceptionsTest.k:25:9)\n  at ")
    assertThat(countOf(first.stackTrace, "  at language.exceptions.raise ")).isEqualTo(1)

    val wrapped = assertThrows {
        try {
            raise(2)
        } catch (e: AppException) {
            try {
                raise(3)
            } catch (second: IllegalStateException) {
                assertThat(second.message).isEqualTo("state")
            }
            throw IllegalStateException("from catch").causedBy(e)
        }
    }
    assertTrue(wrapped is IllegalStateException, "wrapped exception class")
    assertThat(wrapped.message).isEqualTo("from catch")
    assertThat(wrapped.cause!!.message).isEqualTo("app")
}

@Test
fun uncaughtReportClassAndTrace() {
    val err = assertThrows { through(1) }
    assertTrue(err is Missing, "thrown exception class")
    assertThat(err.message).isEqualTo("missing")
    assertThat(err.stackTrace).contains("ExceptionsTest.k:15:17)\n  at language.exceptions.through (")
    assertThat(err.stackTrace).contains("ExceptionsTest.k:21:36)\n  at ")

    // Rethrown: still where it was first thrown.
    val rethrown = assertThrows {
        try {
            through(2)
        } catch (e: AppException) {
            throw e
        }
    }
    assertTrue(rethrown is AppError, "rethrown class")
    assertThat(rethrown.message).isEqualTo("app")
    assertThat(rethrown.stackTrace).contains("  at language.exceptions.raise ")

    val empty = assertThrows { throwEmptyFromHelper() }
    assertTrue(empty is IllegalStateException, "empty exception class")
    assertThat(empty.message).isEqualTo("")
    assertThat(empty.stackTrace).contains("  at language.exceptions.throwEmptyFromHelper")

    // A fault nothing catches is reported as the fault, inside a `try` for others too.
    val fault = assertThrows {
        try {
            val a = Array<Int>(1) { 0 }
            println(a[3])
        } catch (e: NullPointerException) {
            println("no")
        }
    }
    assertTrue(fault is IndexOutOfBoundsException, "uncaught fault class")
    assertThat(fault.message).contains("array index 3 out of bounds for length 1")
    assertFalse(fault.message.contains("uncaught exception"), "fault is not wrapped in uncaught exception")
}

// --- Folded exception programs ---

@Test
fun clauses() {
    assertThat(captureOutput {
        for (k in 0 until 4) println(handle(k))
    }).isEqualTo("""
        value 1
        missing 41
        app app
        other state
        
        """)
}

@Test
fun expressions() {
    assertThat(captureOutput {
        println(orElse(0) + orElse(5))
        println(orElse(2))
        val x: Int? = try { if (orElse(1) < 0) null else 1 } catch (e: Exception) { 2 }
        println(x == null)
        val s = try { need(null) } catch (e: IllegalStateException) { e.message }
        println(s)
        println(need("here"))
        val d: Double = try { raise(1); 1.5 } catch (e: Missing) { 2.0 }
        println(d)
        try { raise(1) } catch (_: Missing) { println("ignored") }
    }).isEqualTo("""
        50
        -1
        true
        no string
        here
        2.0
        ignored
        
        """)
}

@Test
fun carryText() {
    assertThat(captureOutput {
        val e = Missing("gone", 1)
        println(e.cause == null)
        println(e.stackTrace.length)
        println(e)
        println(AppError(""))
        val w = AppError("wrap").causedBy(e)
        println(w.cause!!.message)
        val any: Exception = e
        if (any is Missing) println(any.key)
    }).isEqualTo("""
        true
        0
        language.exceptions.Missing: gone
        language.exceptions.AppError
        gone
        1
        
        """)
}

@Test
fun loopsLambdas() {
    assertThat(captureOutput {
        println(loops())
        val shapes = ArrayList<Shape>()
        shapes.add(Square(2))
        shapes.add(Square(-1))
        var hits = 0
        val area = { i: Int -> try { shapes[i].area() } catch (e: IllegalStateException) { hits = hits + 1; -1 } }
        println(area(0) + area(1) * 10)
        println(hits)
    }).isEqualTo("""
        217
        -6
        1
        
        """)
}

@Test
fun handlerLocals() {
    assertThat(captureOutput {
        println(nested())
        println(struct1())
        println(smart(5))
    }).isEqualTo("""
        31
        1020
        1
        
        """)
}

@Test
fun runtimeFaults() {
    assertThat(captureOutput {
        try { div(1, 0) } catch (e: ArithmeticException) { println(e.message) }
        try { rem(1L, 0L) } catch (e: ArithmeticException) { println(e.message) }
        try { field(null) } catch (e: NullPointerException) { println(e.message) }
        try { method(null) } catch (e: NullPointerException) { println("NPE ${e.stackTrace.length > 0}") }
        try { at(make(3), 7) } catch (e: IndexOutOfBoundsException) { println(e.message) }
        try { at(make(3), -1) } catch (e: IndexOutOfBoundsException) { println(e.message) }
        try { make(-5) } catch (e: IndexOutOfBoundsException) { println(e.message) }
        val list = ArrayList<Int>()
        try { list[0] } catch (e: IndexOutOfBoundsException) { println(e.message) }
        try { "abc".substring(2, 9) } catch (e: IndexOutOfBoundsException) { println(e.message) }
        try { cast("s") } catch (e: ClassCastException) { println(e.message) }
        try { panic("oh no") } catch (e: PanicException) { println(e) ; println(frameNames(e.stackTrace)) }
        try { div(1, 0) } catch (e: Exception) { println(e) }
    }).isEqualTo("""
        division by zero
        division by zero
        null reference in 'nonnull'
        NPE true
        array index 7 out of bounds for length 3
        array index -1 out of bounds for length 3
        negative array length -5
        index 0 out of bounds for length 0
        range [2, 9) out of bounds for length 3
        cannot cast String to language.exceptions.Node
        PanicException: oh no
          at [std]panic
          at language.exceptions.runtimeFaults.__lam0
          at [std-test]kit.test.captureOutput
          at language.exceptions.runtimeFaults
        ArithmeticException: division by zero
        
        """)
}

@Test
fun globalInit() {
    assertThat(captureOutput {
        try { println(seed) } catch (e: ArithmeticException) { println(e.message) }
        try { println("${Loud()}") } catch (e: PanicException) { println(e.message) }
    }).isEqualTo("""
        division by zero
        toString failed
        
        """)
}

@Test
fun tryBang() {
    assertThat(captureOutput {
        for (k in 0 until 3) println(tryBangName(k))
    }).isEqualTo("""
        ok 0
        notfound [unhandled error]
        timeout 250 [unhandled error]
        
        """)
}

@Test
fun errorsTogether() {
    assertThat(captureOutput {
        for (k in 0 until 3) println(show(k))
        println(try { try! both(1) } catch (e: UnhandledErrorException) { -7 })
        println(try? both(0) == null)
        println(try? both(4) == null)
        println(try? both(4) ?: -1)
    }).isEqualTo("""
        error 0
        error 1
        exception app
        -7
        true
        false
        40
        
        """)
}
