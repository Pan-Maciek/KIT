// Traits (docs/design/traits-and-composition.md, stage 2A): `trait` / `sealed trait`, `final` and
// `protected` methods, properties (abstract, computed, stored), scoped private/protected fields,
// trait parameters, trait `init`, and catching traits.
#include "compiler/support.h"

TEST(front_traits_sealed_same_module) {
  std::vector<ModuleSpec> mods = {{"core", {}}, {"app", {"core"}}};
  SourceFile core{"core.kit", "package p\nsealed trait S\nclass A : S\n", "core"};
  SourceFile ok{"m.kit", "import p.*\nfun main(): Int = 0\n", "app"};
  {
    auto r = compile_mods({core, ok}, mods);
    if (!r.ok()) std::println(stderr, "  {}", r.error_text);
    CHECK(r.ok());
  }
  SourceFile bad{"m.kit", "import p.*\nclass B : S\nfun main(): Int = 0\n", "app"};
  auto r = compile_mods({core, bad}, mods);
  REQUIRE(!r.ok());
  CHECK(contains(r.error_text, "sealed"));
}
