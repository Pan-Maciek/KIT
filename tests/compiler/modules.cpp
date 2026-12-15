#include "compiler/support.h"
#include "ir/link.h"

TEST(front_modules_internal_and_deps) {
  std::vector<ModuleSpec> mods = {{"core", {}}, {"ext", {"core"}}, {"app2", {"ext", "core"}}};
  // core: a public API plus internal helpers; ext extends core's namespace.
  SourceFile core{"core.k",
                  "package metrics\n"
                  "class Registry(internal val count: Int) {\n  fun size(): Int = count\n  internal fun secret(): Int = 1\n}\n"
                  "internal fun hidden(): Int = 5\nfun registry(): Registry = Registry(hidden())\n",
                  "core"};
  SourceFile core_test{"core_test.k", "package metrics\nfun coreSelf(): Int = hidden() + registry().count + registry().secret()\n",
                       "core"};
  SourceFile ext{"ext.k", "package metrics.prometheus\nimport metrics.*\nfun scrape(): Int = registry().size() * 10\n", "ext"};
  {
    SourceFile app{"m.k", "import metrics.prometheus.scrape\nimport metrics.coreSelf\nfun main(): Int = scrape() + coreSelf()\n",
                   "app2"};
    auto r = compile_mods({core, core_test, ext, app}, mods);
    if (!r.ok()) std::println(stderr, "  {}", r.error_text);
    REQUIRE(r.ok());
    CHECK_EQ(r.module->entry, std::string("[app2]main[]"));
    Vm vm(*r.module);
    auto v = vm.call(r.module->entry_name(), {});
    REQUIRE(v.has_value());
    CHECK_EQ(v->as_i32(), 50 + 11);
  }
  auto err_with = [&](std::string body) {
    SourceFile app{"m.k", std::move(body), "app2"};
    auto r = compile_mods({core, core_test, ext, app}, mods);
    CHECK(!r.verifier_failed);
    REQUIRE(!r.ok());
    return r.error_text;
  };
  CHECK(contains(err_with("import metrics.hidden\nfun main(): Int = hidden()\n"),
                 "cannot access 'metrics.hidden': it is internal in module 'core'"));
  CHECK(contains(err_with("fun main(): Int = metrics.registry().count\n"),
                 "cannot access 'count': it is internal in module 'core'"));
  CHECK(contains(err_with("fun main(): Int = metrics.registry().secret()\n"),
                 "cannot access 'secret': it is internal in module 'core'"));
  // ext does not depend on app2: a module only sees its dependencies.
  {
    SourceFile app{"m.k", "package appx\nfun v(): Int = 1\nfun main() {}\n", "app2"};
    SourceFile ext2{"ext2.k", "package metrics.otel\nfun w(): Int = appx.v()\n", "ext"};
    auto r = compile_mods({core, ext, ext2, app}, mods);
    REQUIRE(!r.ok());
    CHECK(contains(r.error_text, "module 'ext' does not depend on module 'app2'"));
  }
  // The same qualified name in two modules is rejected for now.
  {
    SourceFile a{"a.k", "package p\nfun f(): Int = 1\n", "core"};
    SourceFile b{"b.k", "package p\nfun f(): Int = 2\nfun main() {}\n", "ext"};
    auto r = compile_mods({a, b}, {{"core", {}}, {"ext", {"core"}}});
    REQUIRE(!r.ok());
    CHECK(contains(r.error_text, "'p.f' is declared in both module 'core' and module 'ext'"));
  }
  // Dependency graph errors.
  {
    SourceFile a{"a.k", "fun main() {}\n", "x"};
    auto r = compile_mods({a}, {{"x", {"y"}}, {"y", {"x"}}});
    REQUIRE(!r.ok());
    CHECK(contains(r.error_text, "module dependency cycle: x -> y -> x"));
    auto r2 = compile_mods({a}, {{"x", {"nope"}}});
    REQUIRE(!r2.ok());
    CHECK(contains(r2.error_text, "depends on unknown module 'nope'"));
  }
}

TEST(front_overload_signatures_packages_and_modules) {
  // Overloading on classes with the same simple name in different packages.
  CHECK_EQ(run_files_int({
               {"a.k", "package a\nclass Foo(val v: Int)\nclass Box<T>(val x: T)\n"},
               {"b.k", "package b\nclass Foo(val v: Int)\nclass Box<T>(val x: T)\n"},
               {"m.k",
                "fun pick(x: a.Foo): Int = x.v * 10\n"
                "fun pick(x: b.Foo): Int = x.v * 100\n"
                "fun box(x: a.Box<Int>): Int = x.x + 1\n"
                "fun box(x: b.Box<Int>): Int = x.x + 2\n"
                "class Handler {\n"
                "  fun handle(x: a.Foo): Int = x.v + 3\n"
                "  fun handle(x: b.Foo): Int = x.v + 4\n"
                "}\n"
                "fun main(): Int {\n"
                "  val h = Handler()\n"
                "  return pick(a.Foo(2)) + pick(b.Foo(3)) + box(a.Box<Int>(5)) + box(b.Box<Int>(6)) +\n"
                "    h.handle(a.Foo(7)) + h.handle(b.Foo(8))\n"
                "}\n"},
           }),
           20 + 300 + 6 + 8 + 10 + 12);

  // Overloading on classes from named modules (including '-' and '_' in module names).
  std::vector<ModuleSpec> mods = {{"mod-a", {}}, {"mod_a", {}}, {"mod-b", {}}, {"app2", {"mod-a", "mod_a", "mod-b"}}};
  SourceFile fa{"a.k", "package a\nclass Foo(val v: Int)\n", "mod-a"};
  SourceFile fb{"b.k", "package b\nclass Foo(val v: Int)\n", "mod_a"};
  SourceFile fc{"c.k", "class Bar(val v: Int)\n", "mod-b"};
  SourceFile fapp{"m.k",
                  "fun tag(x: a.Foo): Int = x.v\n"
                  "fun tag(x: b.Foo): Int = x.v * 10\n"
                  "fun tag(x: Bar): Int = x.v * 100\n"
                  "fun tag(x: ArrayList<Int>): Int = x.size()\n"
                  "fun main(): Int {\n"
                  "  val l = ArrayList<Int>()\n"
                  "  l.add(7)\n"
                  "  return tag(a.Foo(2)) + tag(b.Foo(3)) + tag(Bar(4)) + tag(l)\n"
                  "}\n",
                  "app2"};
  auto r = compile_mods({fa, fb, fc, fapp}, mods);
  if (!r.ok()) std::println(stderr, "  {}", r.error_text);
  CHECK(!r.verifier_failed);
  REQUIRE(r.ok());
  const Function* app_main = r.module->find("[app2]main[]");
  REQUIRE(app_main != nullptr);
  bool saw_a_foo = false, saw_b_foo = false, saw_bar = false, saw_list = false;
  for (const Block& b : app_main->blocks) {
    for (const Instr& in : b.instrs) {
      if (in.op != Op::Call) continue;
      const CallInfo& ci = app_main->calls[static_cast<std::size_t>(in.imm)];
      if (ci.callee == "[app2]tag" && ci.sig == "[ref<[mod-a]a.Foo>]") saw_a_foo = true;
      if (ci.callee == "[app2]tag" && ci.sig == "[ref<[mod_a]b.Foo>]") saw_b_foo = true;
      if (ci.callee == "[app2]tag" && ci.sig == "[ref<[mod-b]Bar>]") saw_bar = true;
      if (ci.callee == "[app2]tag" && ci.sig == "[ref<[std]ArrayList<i32>>]") saw_list = true;
    }
  }
  CHECK(saw_a_foo && saw_b_foo && saw_bar && saw_list);
  for (const Function& fn : r.module->functions) CHECK(fn.name.find("[app2]tag$") == std::string::npos);
  Vm vm(*r.module);
  auto v = vm.call(r.module->entry_name(), {});
  REQUIRE(v.has_value());
  CHECK_EQ(v->as_i32(), 2 + 30 + 400 + 1);
}

TEST(front_open_signatures_use_the_declaration_scope) {
  const char* src = R"kit(
    class Box<T>(val value: T) {
      fun <U> convert(x: U): String = "generic"
      fun convert(x: Int, y: Int): String = "pair"
    }
    trait Base {
      fun put(x: Int): String = "int"
      fun put(x: String): String = "string"
    }
    class Derived : Base {
      override fun put(x: Int): String = "derived int"
      override fun put(x: String): String = "derived string"
    }
    fun main(): Int {
      val b = Box<String>("x")
      val base: Base = Derived()
      if (b.convert(1) != "generic") return 1
      if (b.convert(1, 2) != "pair") return 2
      if (base.put(1) != "derived int") return 3
      if (base.put("x") != "derived string") return 4
      return 0
    }
  )kit";
  Module m = compile_ok(src);
  const Function* m_main = m.find("main");
  REQUIRE(m_main != nullptr);
  // A signature names the callee's own parameters (the class's, then the method's), not the arguments at this
  // call site; the linker resolves each name to its position. Virtual signatures exclude `this`.
  bool saw_conv_gen = false, saw_conv_pair = false, saw_put_i32 = false, saw_put_str = false;
  for (const Block& b : m_main->blocks) {
    for (const Instr& in : b.instrs) {
      if (in.op != Op::Call && in.op != Op::CallIface) continue;
      const CallInfo& ci = m_main->calls[static_cast<std::size_t>(in.imm)];
      std::string named_sig = ci.sig;
      if (in.op == Op::Call && ci.callee_index < m.functions.size())
        named_sig = name_sig_params(ci.sig, m.functions[ci.callee_index].type_params);
      if (in.op == Op::Call && ci.callee == "Box::convert" && ci.method.empty()) {
        if (ci.type_args == std::vector<Type>{Type::ref_string(), Type::i32()} && named_sig == "[ref<Box<#T>>, #U]")
          saw_conv_gen = true;
        if (ci.type_args == std::vector<Type>{Type::ref_string()} && named_sig == "[ref<Box<#T>>, i32, i32]")
          saw_conv_pair = true;
      }
      if (in.op == Op::CallIface && ci.callee == "Base" && ci.method == "put") {
        if (ci.sig == "[i32]") saw_put_i32 = true;
        if (ci.sig == "[ref<String>]") saw_put_str = true;
      }
    }
  }
  CHECK(saw_conv_gen);
  CHECK(saw_conv_pair);
  CHECK(saw_put_i32);
  CHECK(saw_put_str);
  const ClassInfo* derived = m.find_class("Derived");
  REQUIRE(derived != nullptr);
  bool saw_override = false;
  for (const IfaceImplInfo& ii : derived->iface_impls) {
    if (ii.iface != "Base") continue;
    for (const IfaceEntryInfo& e : ii.entries) {
      if (e.name == "put" && e.sig == "[i32]" && e.impl == "Derived::put[ref<Derived>, i32]")
        saw_override = true;
    }
  }
  CHECK(saw_override);
  CHECK(derived->vdecls.empty());
  CHECK(derived->overrides.empty());
  Vm vm(m);
  auto result = vm.call("main", {});
  REQUIRE(result.has_value());
  CHECK_EQ(result->as_i32(), 0);
}

TEST(front_overloads_colliding_after_substitution_get_their_own_slots) {
  const char* src = R"kit(
    trait Shape {
      fun area(): Int
      fun describe(): Int = area() + 100
    }
    class Box<T>(val v: T) : Shape {
      fun put(x: T): Int = 1
      fun put(x: Int): Int = 2
      override fun area(): Int = 3
    }
    class Leaf(val c: Char) : Shape {
      override fun area(): Int = 40
      fun put(x: Char): Int = 31
      fun put(x: String): Int = 1
      fun put(x: Int): Int = 2
    }
    fun viaBox(b: Box<String>): Int = b.put("s") * 100 + b.put(1)
    fun main(): Int {
      val m = Box<Boolean>(true)
      if (m.put(true) != 1) return 1
      if (m.put(1) != 2) return 2
      val s: Shape = Leaf('c')
      if (s.area() != 40) return 3
      if (s.describe() != 140) return 4
      val mc: Leaf = Leaf('c')
      if (mc.put('c') != 31) return 5
      if (viaBox(Box<String>("x")) != 102) return 6
      return 0
    }
  )kit";
  Module m = compile_ok(src);
  Vm vm(m);
  auto result = vm.call("main", {});
  REQUIRE(result.has_value());
  CHECK_EQ(result->as_i32(), 0);
}

TEST(front_the_most_derived_default_method_wins) {
  const char* src = R"kit(
    trait Shape { fun describe(): Int = 100 }
    trait Named : Shape { override fun describe(): Int = 7 }
    trait Other { fun other(): Int = 1 }
    trait A : Shape
    class Later : A, Named
    trait Mid : Shape { fun own(): Int = describe() + this.describe() }
    class MidImpl : Mid, Named
    class Sub : Mid, Named { override fun describe(): Int = 8 }
    trait G<T> { fun get(): Int = 3 }
    trait H<T> : G<T> { override fun get(): Int = 4 }
    class GC<T> : G<T>, H<T> { fun own(): Int = get() }
    trait Abs : Shape
    class Conc : Abs
    trait Left : Shape { override fun describe(): Int = 11 }
    trait Right : Shape { override fun describe(): Int = 22 }
    class Both : Left, Right { override fun describe(): Int = 33 }
    fun <T : Shape> generic(t: T): Int = t.describe()
    fun main(): Int {
        val s: Shape = Later()
        val a: A = Later()
        if (s.describe() != 7 || a.describe() != 7 || Later().describe() != 7) return 1
        if (MidImpl().own() != 14) return 2
        val m: Mid = Sub()
        if (m.describe() != 8 || m.own() != 16 || (m as Shape).describe() != 8) return 3
        val g: G<String> = GC<String>()
        if (g.get() != 4 || GC<Int>().own() != 4) return 6
        val c: Abs = Conc()
        if (c.describe() != 100) return 7
        if ((Both() as Left).describe() != 33 || (Both() as Shape).describe() != 33) return 8
        return 0
    }
  )kit";
  Module m = compile_ok(src);
  Vm vm(m);
  auto result = vm.call("main", {});
  REQUIRE(result.has_value());
  CHECK_EQ(result->as_i32(), 0);
}

TEST(front_conflicting_default_methods_need_an_override) {
  const std::string shapes =
      "trait Shape { fun describe(): Int = 100 }\n"
      "trait Left : Shape { override fun describe(): Int = 11 }\n"
      "trait Right : Shape { override fun describe(): Int = 22 }\n";
  const std::string conflict = "inherits more than one implementation of 'describe' (from 'Left', 'Right'); override it";
  auto has = [](const std::string& error, const std::string& part) { return error.find(part) != std::string::npos; };
  CHECK(has(compile_err(shapes + "class Both : Left, Right\n"), "class 'Both' " + conflict));
  CHECK(has(compile_err(shapes + "trait Joined : Left, Right\n"), "trait 'Joined' " + conflict));
  CHECK(has(compile_err(shapes + "class Some : Left, Right\n"), "class 'Some' " + conflict));
  // A sub-trait may take the body away again.
  CHECK(has(compile_err(shapes + "trait Re : Shape { override fun describe(): Int }\nclass Missing : Re\n"),
            "class 'Missing' does not implement 'Shape.describe'"));
}
