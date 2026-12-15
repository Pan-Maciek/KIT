// Delegation (docs/design/traits-and-composition.md §3, stage 2B): `class C : T by field` forwards a trait to a `val`
// field of the class, and `val x by Delegate(...)` / `var x by Delegate(...)` reads and writes a delegate that is stored in
// a hidden field of the object (inline, for a `struct`).
#include "compiler/support.h"

namespace {

// The output of `main`, which must be the same when every allocation collects.
std::string stressed_output(std::string_view src) {
  Module m = compile_ok(src);
  std::string first;
  for (bool stress : {false, true}) {
    Vm vm(m, HeapOptions{.stress = stress});
    std::string out;
    vm.capture_output = &out;
    auto r = vm.call("main", {});
    if (!r) std::println(stderr, "  runtime error (stress={}): {}", stress, r.error());
    REQUIRE(r.has_value());
    if (!stress) first = out;
    else CHECK_EQ(out, first);
  }
  return first;
}

constexpr std::string_view kHttp = R"kit(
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
)kit";

constexpr std::string_view kLazy = R"kit(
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
)kit";

}  // namespace

// --- Trait delegation ---

TEST(front_delegation_trait_primary_constructor_field) {
  std::string src = std::string(kHttp) + R"kit(
    class LoggingHttpClient(private val inner: HttpClient) : HttpClient by inner {
        var log: String = ""
        override fun send(req: Request): Response {
            log = log + "send " + req.url + ";"
            return inner.send(req)
        }
    }
    fun main() {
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
    }
  )kit";
  CHECK_EQ(stressed_output(src), "real:/a\nsend /a;\nreal:/b\nsend /a;send /b;\ntrue\n");
}

TEST(front_delegation_trait_class_body_field) {
  std::string src = std::string(kHttp) + R"kit(
    class Pooled : HttpClient by backend {
        val backend: HttpClient = RealClient()
        var sent: Int = 0
        override fun send(req: Request): Response {
            sent = sent + 1
            return backend.send(req)
        }
    }
    fun main(): Int {
        val p = Pooled()
        val c: HttpClient = p
        c.get("/x")
        c.get("/y")
        p.close()
        return p.sent
    }
  )kit";
  CHECK_EQ(run_int(src), 2);
}

TEST(front_delegation_stateful_and_parameterized_trait) {
  std::string src = R"kit(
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

    fun main() {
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
    }
  )kit";
  CHECK_EQ(stressed_output(src), "4\nopen\nclosed\ntrue\ntrue\nhandle-closed;\nhandle-closed;\nopen\nclosed\n");
}

TEST(front_delegation_multiple_traits) {
  std::string src = R"kit(
    trait Closeable {
        private var closed: Boolean = false
        fun isClosed(): Boolean = closed
        fun close() { closed = true }
    }
    trait Reader : Closeable { fun read(): Int }
    trait Writer : Closeable { fun write(n: Int) }
    class Sock : Reader, Writer {
        var total: Int = 0
        override fun read(): Int = 7
        override fun write(n: Int) { total = total + n }
    }
    // Different delegates: both reach `Closeable`, so the class says what `close` and `isClosed` mean.
    class Both(val r: Reader, val w: Writer) : Reader by r, Writer by w {
        override fun close() { r.close(); w.close() }
        override fun isClosed(): Boolean = r.isClosed() && w.isClosed()
    }
    // One delegate for both traits: `Closeable` is forwarded once.
    class Same(val s: Sock) : Reader by s, Writer by s

    fun main() {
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
    }
  )kit";
  CHECK_EQ(stressed_output(src), "14\n5\nfalse\ntrue\ntrue\n7\ntrue\ntrue\n");
}

TEST(front_delegation_own_members_win) {
  std::string src = R"kit(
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
    fun main() {
        val sq = Square()
        val t = Tagged(sq)
        val s: Shape = t
        println(s.sides)
        println(sq.sides)
        s.label = "new"
        println(sq.label)
        println(s.area())
        println(s.describe())
    }
  )kit";
  CHECK_EQ(stressed_output(src), "40\n4\nnew\n9\ntagged new:9\n");
}

TEST(front_delegation_generic_trait_and_class) {
  std::string src = R"kit(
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
    fun main() {
        val c = Counting<Int>(Nums())
        println(c.next())
        println(c.peek())
        println(c.calls)
        val p: Source<Int> = Plain(Nums())
        println(p.next() + p.next())
    }
  )kit";
  CHECK_EQ(stressed_output(src), "1\n2\n1\n3\n");
}

TEST(front_delegation_nested_wrappers) {
  std::string src = std::string(kHttp) + R"kit(
    class Tracing(val inner: HttpClient, val tag: String) : HttpClient by inner {
        override fun send(req: Request): Response = Response(tag + "(" + inner.send(req).body + ")")
    }
    fun main() {
        val c: HttpClient = Tracing(Tracing(RealClient(), "a"), "b")
        println(c.get("/z").body)
    }
  )kit";
  CHECK_EQ(stressed_output(src), "b(a(real:/z))\n");
}

TEST(front_delegation_ir_has_no_new_state) {
  // The wrapper stores its field and nothing of the trait's.
  Module m = compile_ok(R"kit(
    trait Closeable {
        private var closed: Boolean = false
        fun close() { closed = true }
    }
    class Impl : Closeable
    class Wrap(val inner: Closeable) : Closeable by inner
    fun main() {}
  )kit");
  const ClassInfo* w = m.find_class("Wrap");
  const ClassInfo* i = m.find_class("Impl");
  REQUIRE(w != nullptr);
  REQUIRE(i != nullptr);
  CHECK_EQ(w->fields.size(), 1u);
  CHECK_EQ(i->fields.size(), 1u);
  CHECK(w->fields[0].name == "inner");
}

TEST(front_delegation_trait_errors) {
  auto err = [](std::string_view body) { return compile_err(body); };
  constexpr std::string_view kT = "trait T { fun f(): Int }\nclass R : T { override fun f(): Int = 1 }\n";
  auto with = [&](std::string_view rest) { return std::string(kT) + std::string(rest) + "\nfun main(): Int = 0\n"; };
  CHECK(contains(err(with("class C(val a: Int) : T by nope")), "'nope' is not a property of 'C'"));
  CHECK(contains(err(with("class C(a: R) : T by a")), "'a' is not a property of 'C'"));
  CHECK(contains(err(with("class C(var inner: R) : T by inner")), "'inner' is a 'var'"));
  CHECK(contains(err(with("class O\nclass C(val inner: O) : T by inner")), "'inner' has type O, which is not a 'T'"));
  CHECK(contains(err(with("class C(val inner: R?) : T by inner")), "delegated to a non-null value"));
  CHECK(contains(err(with("class C(val x: Int) : T by x")), "'x' has type Int, which is not a 'T'"));
  CHECK(contains(err(with("class C : T by inner { val inner = R() }")), "'inner' needs a declared type"));
  CHECK(contains(err(with("class C : T by inner { val inner: R get() = R() }")), "'inner' is not a stored property"));
  CHECK(contains(err(with("class B\nclass C(val b: B) : B by b")), "cannot inherit from class 'B'; classes are final, use a 'trait'"));
  CHECK(contains(err(with("class C(val inner: R) : T(1) by inner")), "cannot both take arguments and be delegated"));
  CHECK(contains(err(with("trait U : T by x")), "trait 'U' cannot delegate 'T'"));
  CHECK(contains(err(with("struct S(val inner: R) : T by inner")), "a struct cannot implement a trait"));
  // Without a delegate for `f`, an unrelated trait with the same member needs an override.
  CHECK(contains(err("trait A { fun f(): Int }\ntrait B { fun f(): Int }\n"
                     "class RA : A { override fun f(): Int = 1 }\nclass RB : B { override fun f(): Int = 2 }\n"
                     "class C(val a: A, val b: B) : A by a, B by b\nfun main(): Int = 0\n"),
                 "inherits 'f' from more than one delegated trait ('A' and 'B'); override it"));
  CHECK(contains(err("trait A { fun f(): Int }\ntrait B { fun f(): Int = 2 }\n"
                     "class RA : A { override fun f(): Int = 1 }\n"
                     "class C(val a: A) : A by a, B\nfun main(): Int = 0\n"),
                 "inherits 'f' from delegated trait 'A' and from trait 'B'; override it"));
  // The same `Closeable.close` reached through two delegates.
  CHECK(contains(err("trait Cl { fun close() }\ntrait Rd : Cl\ntrait Wr : Cl\n"
                     "class S : Rd, Wr { override fun close() {} }\n"
                     "class C(val r: Rd, val w: Wr) : Rd by r, Wr by w\nfun main(): Int = 0\n"),
                 "inherits 'close' of trait 'Cl' from more than one delegate ('r', 'w'); override it"));
  CHECK(contains(err(with("class Z\nclass C(val inner: R) : T by inner, Z by inner")),
                 "cannot inherit from class 'Z'; classes are final, use a 'trait'"));
  CHECK(contains(err("trait G { fun <U> map(u: U): U }\nclass R : G { override fun <U> map(u: U): U = u }\n"
                     "class C(val inner: R) : G by inner\nfun main(): Int = 0\n"),
                 "cannot delegate 'map' of 'G' yet (it is generic)"));
}

// --- Property delegation ---

TEST(front_delegation_property_lazy_struct_single_evaluation) {
  std::string src = std::string(kLazy) + R"kit(
    class Config {
        var evals: Int = 0
        val host: String by lazy { evals = evals + 1; "example.org" }
        val port: Int by lazy { evals = evals + 10; 8080 }
    }
    fun main() {
        val c = Config()
        println(c.evals)
        println(c.host)
        println(c.host)
        println(c.evals)
        println(c.port + 1)
        println(c.port + 2)
        println(c.evals)
        val d = Config()
        println(d.host)
        println(d.evals)
        println(c.evals)
    }
  )kit";
  CHECK_EQ(stressed_output(src), "0\nexample.org\nexample.org\n1\n8081\n8082\n11\nexample.org\n1\n11\n");
}

TEST(front_delegation_property_type_inference) {
  std::string src = std::string(kLazy) + R"kit(
    class Config {
        val port by lazy { 8080 }
        val name by lazy { "cfg" }
        var level by Clamped(3, 0, 10)
        var shared by Signal<Int>(1)
    }
    fun main() {
        val c = Config()
        val p: Int = c.port + 1
        val n: String = c.name + "!"
        c.level = 99
        c.level -= 1
        c.shared += 5
        println(p)
        println(n)
        println(c.level)
        println(c.shared)
    }
  )kit";
  CHECK_EQ(stressed_output(src), "8081\ncfg!\n9\n6\n");
}

TEST(front_delegation_property_struct_delegate_is_stored_inline_and_mutated_in_place) {
  std::string src = std::string(kLazy) + R"kit(
    struct Ticker(var n: Int) {
        fun getValue(): Int {
            n = n + 1
            return n
        }
    }
    class Clock {
        val a by Ticker(0)
        val b by Ticker(100)
    }
    fun main(): Int {
        val c = Clock()
        var sum = 0
        sum += c.a   // 1
        sum += c.a   // 2
        sum += c.b   // 101
        sum += c.a   // 3
        return sum
    }
  )kit";
  CHECK_EQ(run_int(src), 107);
  Module m = compile_ok(src);
  const ClassInfo* clock = m.find_class("Clock");
  REQUIRE(clock != nullptr);
  CHECK_EQ(clock->fields.size(), 2u);
  for (const FieldInfo& f : clock->fields) CHECK(f.type.is_struct());
}

TEST(front_delegation_property_class_delegate_is_a_shared_reference) {
  std::string src = std::string(kLazy) + R"kit(
    class View(shared: Signal<Int>) {
        var value: Int by shared
    }
    fun main() {
        val s = Signal<Int>(10)
        val a = View(s)
        val b = View(s)
        a.value = 42
        println(b.value)
        b.value += 1
        println(a.value)
        println(s.v)
    }
  )kit";
  CHECK_EQ(stressed_output(src), "42\n43\n43\n");
}

TEST(front_delegation_property_satisfies_trait_property) {
  std::string src = std::string(kLazy) + R"kit(
    trait Config {
        val host: String
        var title: String
        fun summary(): String = title + "@" + host
    }
    class AppConfig : Config {
        var evals: Int = 0
        val host: String by lazy { evals = evals + 1; "example" }
        var title: String by Signal<String>("t0")
    }
    fun main() {
        val app = AppConfig()
        val c: Config = app
        println(c.host)
        c.title = "t1"
        println(c.summary())
        println(c.summary())
        println(app.evals)
    }
  )kit";
  CHECK_EQ(stressed_output(src), "example\nt1@example\nt1@example\n1\n");
}

TEST(front_delegation_property_in_generic_class_and_with_trait_delegation) {
  std::string src = std::string(kLazy) + std::string(kHttp) + R"kit(
    class Box<T>(init: T) {
        var item: T by Signal<T>(init)
    }
    class Cached(val inner: HttpClient) : HttpClient by inner {
        var hits: Int = 0
        val banner: String by lazy { hits = hits + 1; "client" }
        override fun send(req: Request): Response = Response(banner + ":" + inner.send(req).body)
    }
    fun main() {
        val b = Box<String>("a")
        b.item = b.item + "b"
        println(b.item)
        val c = Cached(RealClient())
        println(c.get("/1").body)
        println(c.get("/2").body)
        println(c.hits)
    }
  )kit";
  CHECK_EQ(stressed_output(src), "ab\nclient:real:/1\nclient:real:/2\n1\n");
}

TEST(front_delegation_property_errors) {
  auto err = [](std::string_view body) { return compile_err(body); };
  std::string lib = std::string(kLazy);
  auto with = [&](std::string_view body) { return lib + std::string(body) + "\nfun main(): Int = 0\n"; };
  CHECK(contains(err(with("class C { val a: String by Clamped(1, 0, 2) }")), "type mismatch: expected String, found Int"));
  CHECK(contains(err(with("class C { val a by Ticker(1) }\nstruct Ticker(val n: Int)")), "unresolved reference 'getValue'"));
  CHECK(contains(err(with("class C { var a: Int by lazy { 1 } }")), "unresolved reference 'setValue'"));
  CHECK(contains(err(with("class C { val a: Int = 1 by lazy { 1 } }")), "'by' follows a property's name and type"));
  CHECK(contains(err(with("class C { lateinit var a: String by lazy { \"\" } }")), "a 'lateinit' property cannot be delegated"));
  CHECK(contains(err(with("class C { val a: Int by lazy { 1 }\n get() = 2 }")), "cannot have 'get()' or 'set(...)'"));
  CHECK(contains(err(with("trait T { val a: Int by lazy { 1 } }")), "a trait property cannot be delegated"));
  CHECK(contains(err(with("struct S(val q: Int) { val a: Int by lazy { 1 } }")), "a struct cannot have a delegated property"));
  CHECK(contains(err(with("class C { val a: Int by lazy { 1 } }\nfun f(c: C) { c.a = 3 }")), "'a' is a val and cannot be reassigned"));
}
