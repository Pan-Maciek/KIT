// `object`, `error object` and `enum class` as immortal classes (docs/design/objects.md, phase O2).

#include "compiler/support.h"

namespace {

const ClassInfo& class_named(const Module& m, std::string_view name) {
  const ClassInfo* c = m.find_class(std::string(name));
  REQUIRE(c != nullptr);
  return *c;
}

}  // namespace

TEST(front_object_value_type_and_when) {
  const char* src = R"(
    import kit.core.*
    import kit.io.*
    sealed trait Expr { fun eval(): Int }
    object Zero : Expr { override fun eval(): Int = 0 }
    class Lit(val v: Int) : Expr { override fun eval(): Int = v }
    object Empty
    fun direct(e: Expr): Int = when (e) {
      Zero -> Zero.eval() + 10
      is Lit -> e.v
    }
    fun tested(e: Expr?): Int = when (e) {
      is Zero -> e.eval() + 20
      is Lit -> e.v
      null -> -1
    }
    fun self(z: Zero): Int = when (z) { Zero -> 1 }
    fun main() {
      val z: Expr = Zero
      println("${direct(z)} ${direct(Lit(3))} ${tested(Zero)} ${tested(null)} ${self(Zero)}")
      println("${z === Zero} ${z == Zero} ${Zero !== Zero} ${z is Zero} ${Lit(0) == Zero}")
      println("$Zero ${Empty.toString()} ${Empty == Empty}")
      println("${Empty.hashCode() == Empty.hashCode()} ${Empty.hashCode() != Zero.hashCode()}")
      val all = arrayOf<Expr>(Zero, Zero, Lit(1))
      var sum = 0
      for (e in all) sum += e.eval()
      println(sum)
    }
  )";
  CHECK_EQ(run_output(src),
           "10 3 20 -1 1\ntrue true false true false\nZero Empty true\ntrue true\n1\n");
}

TEST(front_object_default_and_declared_members) {
  const char* src = R"(
    package geo
    import kit.core.*
    import kit.io.*
    trait Shown { fun show(): String = "shown $this" }
    object Plain : Shown
    object Custom {
      override fun toString(): String = "custom"
      override fun hashCode(): ULong = 7uL
      operator fun equals(other: Custom): Boolean = false
    }
    error object Oops
    fun main() {
      println("$Plain ${Plain.show()} ${Custom} ${Custom.hashCode()} $Oops")
      println("${Custom.equals(Custom)} ${Custom === Custom}")
      println(Plain.hashCode())
    }
  )";
  // FNV-1a of "geo.Plain".
  CHECK_EQ(run_output(src), "Plain shown Plain custom 7 Oops\nfalse true\n10378311386401400240\n");
}

TEST(front_object_lazy_initialization) {
  const char* src = R"(
    import kit.core.*
    import kit.io.*
    object Registry {
      var count: Int = 0
      val name: String = "registry"
      init { println("init $name") }
      fun add(): Int { count++; return count }
    }
    object Stateless { fun f(): Int = 1 }
    fun main() {
      val o: Any = Stateless
      println("start ${o is Registry}")
      println(Registry.add())
      println(Registry.add())
      Registry.count += 10
      println("${Registry.count} ${Stateless.f()}")
    }
  )";
  CHECK_EQ(run_output(src), "start false\ninit registry\n1\n2\n12 1\n");
}

TEST(front_object_initializer_uses_this) {
  // Traits with fields, field reads, method calls and closures before the last `val` is stored: the initializer
  // lets `this` out early, so its fields are not `readonly` in the IR.
  const char* src = R"(
    import kit.core.*
    import kit.io.*
    trait Named { var label: String = "none" }
    trait Greeter(name: String) {
      val greeting: String
        get() = "hi $label2"
      var label2: String = name
      init { println("greeter $name") }
    }
    object Config : Named, Greeter("cfg") {
      val host: String = "localhost"
      val size: Int = host.length
      lateinit var late: String
      init { println("init ${this.summary()}") }
      val after: Int = Config.size + 1
      val again: () -> Int = { Config.after + 1 }
      fun summary(): String = "$host/$size"
    }
    object Plain {
      val x: Int = 10
      val y: Int = 20
    }
    fun main() {
      println("${Config.summary()} ${Config.label} ${Config.greeting} ${Config.after} ${Config.again()}")
      Config.late = "set"
      println("${Config.late} ${Plain.x + Plain.y}")
    }
  )";
  CHECK_EQ(run_output(src), "init localhost/9\ngreeter cfg\nlocalhost/9 none hi cfg 10 11\nset 30\n");
  Module m = compile_ok(src);
  const ClassInfo& plain = class_named(m, "Plain");
  CHECK_EQ(plain.immortal_count, 1u);
  for (const FieldInfo& f : plain.fields) CHECK(f.readonly);
  for (const FieldInfo& f : class_named(m, "Config").fields) CHECK(!f.readonly);
  CHECK(m.find_global("Config::instance") == nullptr);
}

TEST(front_object_delegation_and_dispatch) {
  const char* src = R"(
    trait Counter { fun next(): Int }
    class Impl(var n: Int) : Counter { override fun next(): Int { n++; return n } }
    object Ids : Counter by inner { private val inner: Counter = Impl(40) }
    fun use(c: Counter): Int = c.next()
    fun main(): Int = use(Ids) + Ids.next() - 41
  )";
  CHECK_EQ(run_int(src), 42);
}

TEST(front_object_cyclic_initialization) {
  CHECK(contains(runtime_error(R"(
    object A {
      val v: Int = helper()
    }
    fun helper(): Int = A.v + 1
    fun main(): Int = A.v
  )"),
                 "cyclic initialization"));
}

TEST(front_enum_immortal_entries) {
  const char* src = R"(
    import kit.core.*
    import kit.io.*
    enum class Op(val prec: Int, val other: Int) {
      Add(1, 0), Mul(2, Op.Add.prec + 10), Pow(3, Op.Mul.ordinal);
      var uses: Int = 0
      val square: Int = prec * prec
      val doubled: () -> Int = { prec * 2 }
      init { println("init $name $ordinal") }
    }
    enum class One { Only }
    enum class Nothing0 {}
    fun total(ops: ReadOnlyArray<Op>): Int { var s = 0; for (o in ops) s += o.prec; return s }
    fun main() {
      println("start")
      Op.Add.uses++
      val es: ImmutableArray<Op> = Op.entries
      for (o in es) println("$o ${o.prec} ${o.other} ${o.square} ${o.doubled()} ${o.uses}")
      println("${total(Op.entries)} ${Op.entries[2] === Op.Pow} ${es === Op.entries}")
      println("${One.Only} ${One.entries.size} ${One.entries[0] === One.Only} ${Nothing0.entries.size}")
    }
  )";
  CHECK_EQ(run_output(src),
           "start\ninit Add 0\ninit Mul 1\ninit Pow 2\n"
           "Add 1 0 1 2 1\nMul 2 11 4 4 0\nPow 3 1 9 6 0\n"
           "6 true true\nOnly 1 true 0\n");
  Module m = compile_ok(src);
  CHECK_EQ(class_named(m, "Op").immortal_count, 3u);
  CHECK_EQ(class_named(m, "One").immortal_count, 1u);
  CHECK_EQ(class_named(m, "Nothing0").immortal_count, 0u);
  CHECK(m.find_global("Op::Add") == nullptr);
  CHECK(m.find_global("Op::entries") == nullptr);
}

TEST(front_object_holds_young_references) {
  // Immortal instances are roots for what they point at; run again by the GC-stress shards.
  const char* src = R"(
    import kit.collection.*
    import kit.core.*
    class Node(val v: Int)
    object Cache {
      var last: Node? = null
      val all: ArrayList<Node> = ArrayList<Node>()
    }
    enum class Slot { A, B; var held: Node? = null }
    fun main(): Int {
      for (i in 0 until 200) {
        Cache.last = Node(i)
        Cache.all.add(Node(i))
        Slot.A.held = Node(i + 1)
        Slot.entries[1].held = Node(i + 2)
      }
      var sum = 0
      for (n in Cache.all) sum += n.v
      return sum + Cache.last!!.v + Slot.A.held!!.v + Slot.B.held!!.v
    }
  )";
  CHECK_EQ(run_int(src), 19900 + 199 + 200 + 201);
}

TEST(front_error_object_is_immortal) {
  const char* src = R"(
    error object Missing
    error object Denied
    error set Gone = { Missing, Denied }
    fun f(x: Int): Gone!Int {
      if (x == 0) return Missing
      if (x == 1) return Denied
      return x
    }
    fun code(x: Int): Int = try f(x) catch {
      is Missing -> -1
      is Denied -> -2
    }
    fun main(): Int = code(0) * 100 + code(1) * 10 + code(5)
  )";
  CHECK_EQ(run_int(src), -115);
  Module m = compile_ok(src);
  CHECK_EQ(class_named(m, "Missing").immortal_count, 1u);
  CHECK(class_named(m, "Missing").immortal_init.empty());
  CHECK(m.find_global("Missing::instance") == nullptr);
}

TEST(front_object_across_modules) {
  std::vector<ModuleSpec> specs = {{"lib", {}}, {"app2", {"lib"}}};
  SourceFile lib{"lib.k",
                 "package lib\nsealed trait Shape { fun area(): Int }\n"
                 "object Point : Shape { override fun area(): Int = 0 }\n"
                 "class Sq(val s: Int) : Shape { override fun area(): Int = s * s }\n"
                 "object Registry { var count: Int = 0\n fun add(): Int { count++\n return count } }\n"
                 "enum class Unit2(val f: Int) { M(1), KM(1000) }\n"
                 "error object TooBig\n",
                 "lib"};
  SourceFile app{"app.k",
                 "package app\nimport lib.*\n"
                 "fun kind(s: Shape): Int = when (s) {\n Point -> 1\n is Sq -> 2\n }\n"
                 "fun main(): Int {\n  Registry.add()\n  var sum = 0\n  for (u in Unit2.entries) sum += u.f\n"
                 "  val h = if (Point.hashCode() == lib.Point.hashCode()) 1 else 0\n"
                 "  return kind(lib.Point) + kind(Sq(1)) + lib.Registry.add() * 10 + sum + h\n}\n",
                 "app2"};
  auto std_part = compile_module({}, {}, "std");
  std::vector<SourceFile> lib_files = {lib};
  std::vector<ModuleSpec> lib_specs = {specs[0]};
  std::vector<SourceFile> all = {lib, app};
  auto lib_part = compile_module(lib_files, lib_specs, "lib");
  auto app_part = compile_module(all, specs, "app2");
  if (!lib_part) std::println(stderr, "  {}", lib_part.error());
  if (!app_part) std::println(stderr, "  {}", app_part.error());
  REQUIRE(std_part.has_value() && lib_part.has_value() && app_part.has_value());
  std::vector<std::vector<uint8_t>> parts = {*std_part, *lib_part, *app_part};
  auto r = link_parts(parts);
  if (!r.ok()) std::println(stderr, "  {}", r.error_text);
  REQUIRE(r.ok());
  Vm vm(*r.module);
  auto v = vm.call(r.module->entry_name(), {});
  if (!v) std::println(stderr, "  runtime error: {}", v.error());
  REQUIRE(v.has_value());
  CHECK_EQ(v->as_i32(), 1 + 2 + 20 + 1001 + 1);
}

TEST(front_object_declaration_errors) {
  CHECK(contains(compile_err("object B<T>"), "an object cannot have type parameters"));
  CHECK(contains(compile_err("object C(val x: Int)"), "an object cannot have constructor parameters"));
  CHECK(contains(compile_err("object A { constructor fun make(): A = A {} }"),
                 "an object cannot have 'constructor fun's"));
  CHECK(contains(compile_err("class K { object Inner }"), "nested objects are not supported yet"));
  CHECK(contains(compile_err("class K { companion object }"), "the 'companion' modifier is not supported yet"));
  CHECK(contains(compile_err("fun f() { object Local }"), "an object can only be declared at the top level"));
  CHECK(contains(compile_err("sealed object A"), "invalid modifier on object declaration"));
  CHECK(contains(compile_err("object A { private inline val a = Array<Int>(4) }"),
                 "an 'inline' property cannot be declared in an object"));
  CHECK(contains(compile_err("object A\nclass H { lateinit var a: A }"), "'lateinit' cannot hold 'A'"));
  CHECK(contains(compile_err("error object A\nclass H { lateinit var a: A }"), "'lateinit' cannot hold 'A'"));
  CHECK(contains(compile_err("enum class E { X }\nclass H { lateinit var e: E }"), "'lateinit' cannot hold 'E'"));
  CHECK(contains(compile_err("object G\nval G: Int = 1"), "'G' is already declared"));
  CHECK(contains(compile_err("class H\nobject H"), "class 'H' is already declared"));
  CHECK(contains(compile_err("object H\nfun H(): Int = 1"), "conflicts with the constructor"));
  CHECK(contains(compile_err("object H\nclass I : H"), "cannot inherit from class 'H'"));
}

TEST(front_object_use_errors) {
  CHECK(contains(compile_err("object A\nfun f() { A() }"), "'A' is an object: use it without '()'"));
  CHECK(contains(compile_err("object A\nfun f() { A = 1 }"), "'A' is an object and cannot be reassigned"));
  CHECK(contains(compile_err("object A { val p: Int = A.q\n val q: Int = 1 }"),
                 "property 'q' must be initialized before it is used"));
  CHECK(contains(compile_err("object A { val x: Int = 1 }\nfun f() { A.x = 2 }"), "cannot be reassigned"));
  const char* not_yet = "is not initialized yet";
  CHECK(contains(compile_err("enum class E(val v: Int) { X(E.Y.v), Y(1) }"), not_yet));
  CHECK(contains(compile_err("enum class E(val v: Int) { X(E.X.v) }"), not_yet));
  CHECK(contains(compile_err("enum class E(val v: Int) { X(E.entries.size) }"), not_yet));
  CHECK(contains(compile_err("enum class E { P; val n: Int = E.entries.size }"), not_yet));
  CHECK(contains(compile_err("enum class E { P; init { val p = E.P } }"), not_yet));
  CHECK(contains(compile_err("enum class E { X }\nfun f() { val a: Array<E> = E.entries }"), "Array<E>"));
  CHECK(contains(compile_err("sealed trait S\nobject A : S\nobject B : S\n"
                             "fun f(s: S): Int = when (s) { A -> 1 }"),
                 "'when' expression must be exhaustive"));
}
