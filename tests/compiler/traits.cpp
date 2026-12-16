// Traits (docs/design/traits-and-composition.md, stage 2A): `trait` / `sealed trait`, `final` and
// `protected` methods, properties (abstract, computed, stored), scoped private/protected fields,
// trait parameters, trait `init`, and catching traits.
#include "compiler/support.h"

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
