// Ported from tests/compiler/delegation.cpp: trait delegation to a class-body
// field runtime behaviour.

package language.delegation

import kit.core.*
import kit.test.*

class DelegationRequest(val method: String, val url: String)
class DelegationResponse(val body: String)

trait DelegationHttpClient {
    fun send(req: DelegationRequest): DelegationResponse
    fun close()
    final fun get(url: String): DelegationResponse = send(DelegationRequest("GET", url))
}

class DelegationRealClient : DelegationHttpClient {
    var closed: Boolean = false
    override fun send(req: DelegationRequest): DelegationResponse = DelegationResponse("real:" + req.url)
    override fun close() { closed = true }
}

class DelegationPooled : DelegationHttpClient by backend {
    val backend: DelegationHttpClient = DelegationRealClient()
    var sent: Int = 0
    override fun send(req: DelegationRequest): DelegationResponse {
        sent = sent + 1
        return backend.send(req)
    }
}

@Test
fun delegationTraitClassBodyField() {
    val p = DelegationPooled()
    val c: DelegationHttpClient = p
    c.get("/x")
    c.get("/y")
    p.close()
    assertThat(p.sent).isEqualTo(2)
}

class Request(val method: String, val url: String)
class Response(val body: String)

trait HttpClient {
    fun send(req: Request): Response
    fun close()
    final fun get(url: String): Response = send(Request("GET", url))
}

class RealClient : HttpClient {
    var closed: Boolean = false
    override fun send(req: Request): Response = Response("real:" + req.url)
    override fun close() { closed = true }
}

class LoggingHttpClient(private val inner: HttpClient) : HttpClient by inner {
    var log: String = ""
    override fun send(req: Request): Response {
        log = log + "send " + req.url + ";"
        return inner.send(req)
    }
}

@Test
fun delegationTraitPrimaryConstructor() {
    assertThat(captureOutput {
        val real = RealClient()
        val logging = LoggingHttpClient(real)
        // `get` is a `final fun` of the trait: it runs with `this` = the wrapper, so its `send` is the wrapper's.
        println(logging.get("/a").body)
        println(logging.log)
        val viaTrait: HttpClient = logging
        println(viaTrait.get("/b").body)
        println(logging.log)
        logging.close()  // forwarded
        println(real.closed)
    }).isEqualTo("real:/a\nsend /a;\nreal:/b\nsend /a;send /b;\ntrue\n")
}

trait Closeable {
    private var closed: Boolean = false
    fun isClosed(): Boolean = closed
    fun close() {
        if (closed) return
        closed = true
        onClose()
    }
    protected fun onClose()
    final fun describe(): String = if (closed) "closed" else "open"
}

trait Resource(path: String) : Closeable {
    private val fd: Int = path.length
    fun fdv(): Int = fd
}

class Handle(val path: String) : Resource(path) {
    var log: String = ""
    override protected fun onClose() { log = log + "handle-closed;" }
}

// Neither passes `Resource(path)` nor stores `closed` or `fd`: they live in `inner`.
class Wrapper(val inner: Resource) : Resource by inner
class NamedCloseable(val inner: Closeable) : Closeable by inner

@Test
fun delegationTraitStatefulParameterized() {
    assertThat(captureOutput {
        val h = Handle("abcd")
        val w = Wrapper(h)
        println(w.fdv())
        println(w.describe())   // a `final fun` of Closeable, reading `closed` of the delegate
        w.close()
        println(w.describe())
        println(w.isClosed())
        println(h.isClosed())
        println(h.log)
        w.close()
        println(h.log)
        val h2 = Handle("z")
        val n = NamedCloseable(h2)
        println(n.describe())
        n.close()
        println(h2.describe())
    }).isEqualTo("4\nopen\nclosed\ntrue\ntrue\nhandle-closed;\nhandle-closed;\nopen\nclosed\n")
}

trait MultiCloseable {
    private var closed: Boolean = false
    fun isClosed(): Boolean = closed
    fun close() { closed = true }
}

trait Reader : MultiCloseable { fun read(): Int }
trait Writer : MultiCloseable { fun write(n: Int) }

class Sock : Reader, Writer {
    var total: Int = 0
    override fun read(): Int = 7
    override fun write(n: Int) { total = total + n }
}

// Different delegates: both reach `MultiCloseable`, so the class says what `close` and `isClosed` mean.
class Both(val r: Reader, val w: Writer) : Reader by r, Writer by w {
    override fun close() { r.close(); w.close() }
    override fun isClosed(): Boolean = r.isClosed() && w.isClosed()
}

// One delegate for both traits: `MultiCloseable` is forwarded once.
class Same(val s: Sock) : Reader by s, Writer by s

@Test
fun delegationMultipleTraits() {
    assertThat(captureOutput {
        val a = Sock()
        val b = Sock()
        val both = Both(a, b)
        both.write(5)
        println(both.read() + both.read())
        println(b.total)
        println(both.isClosed())
        both.close()
        println(a.isClosed())
        println(both.isClosed())
        val s = Sock()
        val same = Same(s)
        same.write(3)
        same.write(4)
        println(s.total)
        same.close()
        println(same.isClosed())
        println(s.isClosed())
    }).isEqualTo("14\n5\nfalse\ntrue\ntrue\n7\ntrue\ntrue\n")
}

trait Shape {
    val sides: Int
    var label: String
    fun area(): Int
    fun describe(): String = label + ":" + area().toString()
}

class Square : Shape {
    val sides: Int = 4
    var label: String = "sq"
    override fun area(): Int = 9
}

// `sides` is the wrapper's own stored property; `describe` is its own override; the rest is forwarded.
class Tagged(val inner: Shape) : Shape by inner {
    val sides: Int = 40
    override fun describe(): String = "tagged " + inner.describe()
}

@Test
fun delegationOwnMembersWin() {
    assertThat(captureOutput {
        val sq = Square()
        val t = Tagged(sq)
        val s: Shape = t
        println(s.sides)
        println(sq.sides)
        s.label = "new"
        println(sq.label)
        println(s.area())
        println(s.describe())
    }).isEqualTo("40\n4\nnew\n9\ntagged new:9\n")
}

trait Source<T> {
    fun next(): T
    fun peek(): T
}

class Nums : Source<Int> {
    var i: Int = 0
    override fun next(): Int { i = i + 1; return i }
    override fun peek(): Int = i + 1
}

class Counting<T>(val inner: Source<T>) : Source<T> by inner {
    var calls: Int = 0
    override fun next(): T { calls = calls + 1; return inner.next() }
}

class Plain(val inner: Source<Int>) : Source<Int> by inner

@Test
fun delegationGenericTraitAndClass() {
    assertThat(captureOutput {
        val c = Counting<Int>(Nums())
        println(c.next())
        println(c.peek())
        println(c.calls)
        val p: Source<Int> = Plain(Nums())
        println(p.next() + p.next())
    }).isEqualTo("1\n2\n1\n3\n")
}

class Tracing(val inner: HttpClient, val tag: String) : HttpClient by inner {
    override fun send(req: Request): Response = Response(tag + "(" + inner.send(req).body + ")")
}

@Test
fun delegationNestedWrappers() {
    assertThat(captureOutput {
        val c: HttpClient = Tracing(Tracing(RealClient(), "a"), "b")
        println(c.get("/z").body)
    }).isEqualTo("b(a(real:/z))\n")
}

struct Lazy<T>(private var init: () -> T, private var value: T?, private var computed: Boolean) {
    fun getValue(): T {
        if (!computed) {
            value = init()
            computed = true
        }
        return value!!
    }
}

fun <T> lazy(init: () -> T): Lazy<T> = Lazy<T>(init, null, false)

struct Clamped(var v: Int, val lo: Int, val hi: Int) {
    fun getValue(): Int = v
    fun setValue(n: Int) {
        v = if (n < lo) lo else if (n > hi) hi else n
    }
}

class Signal<T>(var v: T) {
    fun getValue(): T = v
    fun setValue(n: T) { v = n }
}

class LazyEvalConfig {
    var evals: Int = 0
    val host: String by lazy { evals = evals + 1; "example.org" }
    val port: Int by lazy { evals = evals + 10; 8080 }
}

@Test
fun delegationPropertyLazySingleEvaluation() {
    assertThat(captureOutput {
        val c = LazyEvalConfig()
        println(c.evals)
        println(c.host)
        println(c.host)
        println(c.evals)
        println(c.port + 1)
        println(c.port + 2)
        println(c.evals)
        val d = LazyEvalConfig()
        println(d.host)
        println(d.evals)
        println(c.evals)
    }).isEqualTo("0\nexample.org\nexample.org\n1\n8081\n8082\n11\nexample.org\n1\n11\n")
}

class InferredConfig {
    val port by lazy { 8080 }
    val name by lazy { "cfg" }
    var level by Clamped(3, 0, 10)
    var shared by Signal<Int>(1)
}

@Test
fun delegationPropertyTypeInference() {
    assertThat(captureOutput {
        val c = InferredConfig()
        val p: Int = c.port + 1
        val n: String = c.name + "!"
        c.level = 99
        c.level -= 1
        c.shared += 5
        println(p)
        println(n)
        println(c.level)
        println(c.shared)
    }).isEqualTo("8081\ncfg!\n9\n6\n")
}

class View(shared: Signal<Int>) {
    var value: Int by shared
}

@Test
fun delegationPropertySharedReference() {
    assertThat(captureOutput {
        val s = Signal<Int>(10)
        val a = View(s)
        val b = View(s)
        a.value = 42
        println(b.value)
        b.value += 1
        println(a.value)
        println(s.v)
    }).isEqualTo("42\n43\n43\n")
}

trait PropertyConfig {
    val host: String
    var title: String
    fun summary(): String = title + "@" + host
}

class AppConfig : PropertyConfig {
    var evals: Int = 0
    val host: String by lazy { evals = evals + 1; "example" }
    var title: String by Signal<String>("t0")
}

@Test
fun delegationPropertySatisfiesTrait() {
    assertThat(captureOutput {
        val app = AppConfig()
        val c: PropertyConfig = app
        println(c.host)
        c.title = "t1"
        println(c.summary())
        println(c.summary())
        println(app.evals)
    }).isEqualTo("example\nt1@example\nt1@example\n1\n")
}

class Box<T>(init: T) {
    var item: T by Signal<T>(init)
}

class Cached(val inner: HttpClient) : HttpClient by inner {
    var hits: Int = 0
    val banner: String by lazy { hits = hits + 1; "client" }
    override fun send(req: Request): Response = Response(banner + ":" + inner.send(req).body)
}

@Test
fun delegationPropertyGenericAndTrait() {
    assertThat(captureOutput {
        val b = Box<String>("a")
        b.item = b.item + "b"
        println(b.item)
        val c = Cached(RealClient())
        println(c.get("/1").body)
        println(c.get("/2").body)
        println(c.hits)
    }).isEqualTo("ab\nclient:real:/1\nclient:real:/2\n1\n")
}
