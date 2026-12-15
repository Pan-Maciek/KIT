// Traits (docs/design/traits-and-composition.md, stage 2A): `trait` / `sealed trait`, `final` and
// `protected` methods, properties (abstract, computed, stored), scoped private/protected fields,
// trait parameters, trait `init`, and catching traits.
#include "compiler/support.h"

TEST(front_traits_properties_abstract_computed_stored) {
  CHECK_EQ(run_int(R"kit(
    trait Sized {
        val size: Int
        val isEmpty: Boolean get() = size == 0
    }
    class Box(val size: Int) : Sized
    class Rect(val w: Int, val h: Int) : Sized {
        override val size: Int get() = w * h
    }
    trait Counter {
        var count: Int = 0
        fun bump(): Int {
            count = count + 1
            return count
        }
    }
    class C1 : Counter
    fun main(): Int {
        val a: Sized = Box(0)
        val b: Sized = Rect(2, 3)
        val c = C1()
        c.bump()
        val t: Counter = c
        t.bump()
        var r = 0
        if (a.isEmpty) r += 1
        if (!b.isEmpty) r += 2
        if (b.size == 6) r += 4
        if (c.count == 2) r += 8
        return r
    }
  )kit"), 15);
}

TEST(front_traits_computed_var_through_trait_receiver) {
  CHECK_EQ(run_int(R"kit(
    trait T { var x: Int }
    class C : T {
        var store: Int = 0
        var x: Int
            get() = store
            set(v) { store = v }
    }
    fun main(): Int {
        val c = C()
        val t: T = c
        t.x = 5
        t.x += 2
        return c.x
    }
  )kit"), 7);
}

TEST(front_traits_lateinit_and_sealed_when) {
  CHECK_EQ(run_int(R"kit(
    sealed trait Expr {
        val loc: Int
        lateinit var type: String
        var mutates: Boolean = false
        fun render(): String
    }
    class IntLit(val loc: Int, val value: Long) : Expr {
        override fun render(): String = value.toString()
    }
    class Add(val loc: Int, val l: Expr, val r: Expr) : Expr {
        override fun render(): String = l.render() + "+" + r.render()
    }
    fun eval(e: Expr): Long = when (e) {
        is IntLit -> e.value
        is Add -> eval(e.l) + eval(e.r)
    }
    fun main(): Int {
        val e: Expr = Add(1, IntLit(2, 3L), IntLit(3, 4L))
        e.type = "int"
        e.mutates = true
        var r = 0
        if (eval(e) == 7L) r += 1
        if (e.render() == "3+4") r += 2
        if (e.type == "int" && e.mutates) r += 4
        return r
    }
  )kit"), 7);
}

TEST(front_traits_final_protected_and_private_fields) {
  CHECK_EQ(run_int(R"kit(
    var log = ""
    trait Closeable {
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
    class Socket(val fd: Int) : Closeable {
        override protected fun onClose() { log = log + "closed" + fd.toString() }
        override fun name(): String = "sock"
    }
    trait A {
        private var dirty: Boolean = false
        fun markA() { dirty = true }
        fun dirtyA(): Boolean = dirty
    }
    trait B {
        private var dirty: Boolean = false
        fun markB() { dirty = true }
        fun dirtyB(): Boolean = dirty
    }
    class AB : A, B
    fun main(): Int {
        val s = Socket(7)
        val c: Closeable = s
        var r = 0
        if (!c.isClosed()) r += 1
        if (c.twice() == 4) r += 2
        if (c.isClosed()) r += 4
        if (log == "closed7") r += 8
        val ab = AB()
        ab.markA()
        if (ab.dirtyA() && !ab.dirtyB()) r += 16
        return r
    }
  )kit"), 31);
}

TEST(front_traits_params_init_and_order) {
  CHECK_EQ(run_int(R"kit(
    var log = ""
    trait Resource(path: String) {
        private val fd: Int = path.length
        var tag: String = path + "!"
        fun fdv(): Int = fd
        init { log = log + "init:" + path + ";" }
    }
    trait Managed : Resource {
        fun managed(): Boolean = true
    }
    class Cfg(val path: String) : Managed, Resource(path)
    fun main(): Int {
        val cfg = Cfg("hello")
        var r = 0
        if (cfg.fdv() == 5 && cfg.tag == "hello!") r += 1
        if (log == "init:hello;") r += 2
        if (cfg.managed()) r += 4
        return r
    }
  )kit"), 7);
  // The trait's field initializers run before the class body and its `init` runs last.
  CHECK_EQ(run_output(R"kit(
    var log = ""
    trait T { var a: Int = mark(1)
        init { log = log + "T-init;" } }
    fun mark(n: Int): Int { log = log + "f" + n.toString() + ";"
        return n }
    class C : T {
        val b: Int = mark(2)
        init { log = log + "C-init;" }
    }
    fun main() { C()
        println(log) }
  )kit"), "f1;f2;C-init;T-init;\n");
}

TEST(front_traits_catch_and_throw) {
  CHECK_EQ(run_int(R"kit(
    trait Tagged { val tag: String }
    class MyEx(val code: Int) : Exception, Tagged {
        val message: String = "my"
        override val tag: String get() = "t" + code.toString()
    }
    fun thrower(n: Int) { if (n > 0) throw MyEx(n) }
    fun main(): Int {
        var r = 0
        try {
            thrower(5)
        } catch (t: Tagged) {
            if (t.tag == "t5") r += 1
        }
        val tg: Tagged = MyEx(9)
        try {
            throw tg
        } catch (x: MyEx) {
            if (x.code == 9) r += 2
        }
        return r
    }
  )kit"), 3);
}

TEST(front_traits_diamond_and_inherited_class) {
  CHECK_EQ(run_int(R"kit(
    trait Base { var x: Int = 4 }
    trait A : Base
    trait B : Base
    class C : A, B
    open class P : Base
    class Q : P()
    fun main(): Int {
        val c = C()
        c.x += 1
        return c.x * 10 + Q().x
    }
  )kit"), 54);
}

TEST(front_traits_errors) {
  auto err = [](std::string_view body) { return compile_err(body); };
  CHECK(contains(err("trait T { final fun f(): Int = 1 }\nclass C : T { override fun f(): Int = 2 }\nfun main(): Int = 0\n"),
                 "cannot override final method 'T.f'"));
  CHECK(contains(err("trait T { final fun f(): Int }\nfun main(): Int = 0\n"), "'final' method 'f' needs a body"));
  CHECK(contains(err("trait T { protected fun hook(): Int\n fun go(): Int = hook() }\n"
                     "class C : T { override fun hook(): Int = 3 }\n"
                     "fun main(): Int { val t: T = C()\n return t.hook() }\n"),
                 "cannot access 'hook': it is protected in 'T'"));
  CHECK(contains(err("trait T { protected fun hook(): Int = 1 }\nclass C : T\n"
                     "fun main(): Int { val t = C()\n return t.hook() }\n"),
                 "cannot access 'hook': it is protected in 'T'"));
  CHECK(contains(err("trait T { private var x: Int = 1 }\nclass C : T\n"
                     "fun main(): Int { val t: T = C()\n return t.x }\n"),
                 "cannot access 'x': it is private in 'T'"));
  CHECK(contains(err("trait T { protected var x: Int = 1 }\nclass C : T\n"
                     "fun main(): Int { val c = C()\n return c.x }\n"),
                 "cannot access 'x': it is protected in 'T'"));
  CHECK(contains(err("trait R(p: Int) { val q: Int = p }\ntrait M : R(1)\nfun main(): Int = 0\n"),
                 "trait 'M' cannot pass arguments to trait 'R'"));
  CHECK(contains(err("trait R(p: Int) { val q: Int = p }\nclass C : R\nfun main(): Int = 0\n"),
                 "class 'C' must pass the parameters of trait 'R'"));
  CHECK(contains(err("trait R(p: Int) { val q: Int = p }\ntrait M : R\nclass C : M\nfun main(): Int = 0\n"),
                 "class 'C' must pass the parameters of trait 'R'"));
  CHECK(contains(err("trait R(p: Int) { val q: Int = p + this.z()\n fun z(): Int = 1 }\nclass C : R(1)\nfun main(): Int = 0\n"),
                 "cannot use 'this'"));
  CHECK(contains(err("trait R(p: Int) { val q: Int = p }\nclass C : R(1, 2)\nfun main(): Int = 0\n"), "too many arguments for 'R'"));
  CHECK(contains(err("trait A { var x: Int = 1 }\ntrait B { var x: Int = 2 }\nclass C : A, B\nfun main(): Int = 0\n"),
                 "inherits more than one property 'x'"));
  CHECK(contains(err("trait T { var x: Int = 1 }\nstruct P(val a: Int) : T\nfun main(): Int = 0\n"),
                 "struct 'P' cannot implement trait 'T'"));
  CHECK(contains(err("trait G<T> { var x: Int = 1 }\nfun main(): Int = 0\n"), "a generic trait cannot declare stored fields"));
  CHECK(contains(err("trait T { var x: Int }\nclass C(val x: Int) : T\nfun main(): Int = 0\n"), "does not implement property 'T.x'"));
  CHECK(contains(err("trait T { val x: Int }\nclass C(val x: Long) : T\nfun main(): Int = 0\n"),
                 "property 'x' has type Long, but 'T' needs Int"));
  CHECK(contains(err("trait T { fun f(): Int }\nclass C : T { fun f(): Int = 1 }\nfun main(): Int = 0\n"), "override"));
}

TEST(front_traits_sealed_same_module) {
  std::vector<ModuleSpec> mods = {{"core", {}}, {"app", {"core"}}};
  SourceFile core{"core.k", "package p\nsealed trait S\nclass A : S\n", "core"};
  SourceFile ok{"m.k", "import p.*\nfun main(): Int = 0\n", "app"};
  {
    auto r = compile_mods({core, ok}, mods);
    if (!r.ok()) std::println(stderr, "  {}", r.error_text);
    CHECK(r.ok());
  }
  SourceFile bad{"m.k", "import p.*\nclass B : S\nfun main(): Int = 0\n", "app"};
  auto r = compile_mods({core, bad}, mods);
  REQUIRE(!r.ok());
  CHECK(contains(r.error_text, "sealed"));
}
