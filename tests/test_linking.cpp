// Structured linking (docs/modules.md): declarations are identified by (name, open signature), not by
// mangled names.

#include "image/image.h"
#include "ir/parser.h"
#include "ir/printer.h"
#include "ir/verifier.h"
#include "test.h"
#include "vm/vm.h"

using namespace kit;

namespace {

Module load(std::string_view src) {
  auto m = parse_module(src, "t.kir");
  if (!m) std::println(stderr, "  {}", m.error());
  REQUIRE(m.has_value());
  auto errs = verify(*m);
  for (const auto& e : errs) std::println(stderr, "  verify: {}", e);
  REQUIRE(errs.empty());
  return std::move(*m);
}

int32_t run_i32(const Module& m, std::string_view fn) {
  Vm vm(m);
  auto r = vm.call(fn, {});
  if (!r) std::println(stderr, "  runtime error: {}", r.error());
  REQUIRE(r.has_value());
  return r->as_i32();
}

std::string parse_error(std::string_view src) {
  auto m = parse_module(src, "t.kir");
  return m ? std::string() : m.error();
}

bool has(std::string_view hay, std::string_view needle) {
  bool ok = hay.find(needle) != std::string_view::npos;
  if (!ok) std::println(stderr, "  '{}' not found in '{}'", needle, hay);
  return ok;
}

constexpr std::string_view kOverloads = R"(
class W
  vmethod put(i32): i32 = W::put[ref<W>, i32]
  vmethod put(ref<String>): i32 = W::put[ref<W>, ref<String>]
end
class V extends W
  vmethod put(i32): i32 = V::put[ref<V>, i32]
  vmethod put(ref<String>): i32 = W::put[ref<W>, ref<String>]
end
fun W::put(%this: ref<W>, %x: i32): i32
entry:
  ret %x
end
fun W::put(%this: ref<W>, %s: ref<String>): i32
  regs %r: i32
entry:
  %r = const.i32 2
  ret %r
end
fun V::put(%this: ref<V>, %x: i32): i32
  regs %r: i32
entry:
  %r = const.i32 30
  ret %r
end
fun abs(%x: i32): i32
entry:
  ret %x
end
fun abs(%x: i64): i64
entry:
  ret %x
end
fun main(): i32
  regs %w: ref<W>, %i: i32, %l: i64, %s: ref<String>, %a: i32, %b: i32, %c: i32, %d: i64
entry:
  %w = new V
  %i = const.i32 1
  %l = const.i64 7
  %s = const.str "x"
  %a = call.virt W::put[i32](%w, %i)
  %b = call.virt W::put[ref<String>](%w, %s)
  %c = call abs[i32](%i)
  %d = call abs[i64](%l)
  %a = add.i32 %a, %b
  %a = add.i32 %a, %c
  ret %a
end
)";

}  // namespace

TEST(linking_overloads_share_a_name) {
  Module m = load(kOverloads);
  // Slot 0 is overridden by V, slot 1 inherited; both calls bind by signature, not by name.
  CHECK_EQ(run_i32(m, "main"), 30 + 2 + 1);
  CHECK(m.functions[3].name == m.functions[4].name);
  // The text and image forms keep the signatures and round trip.
  std::string text = print_module(m);
  CHECK(has(text, "call.virt W::put[ref<String>](%w, %s)"));
  CHECK(has(text, "call abs[i64](%l)"));
  auto again = parse_module(text, "again.kir");
  REQUIRE(again.has_value());
  CHECK(*again == m);
  auto loaded = image::load_verified(image::save(m));
  REQUIRE(loaded.has_value());
  CHECK(*loaded == m);
}

TEST(linking_bare_name_must_be_unique) {
  // A reference without a signature is ambiguous once the name is overloaded.
  std::string src(kOverloads);
  src.replace(src.find("call abs[i32](%i)"), 17, "call abs(%i)");
  CHECK(has(parse_error(src), "call to unknown or ambiguous function 'abs'"));
  // A signature that matches nothing is unresolved.
  src.assign(kOverloads);
  src.replace(src.find("call abs[i32](%i)"), 17, "call abs[f64](%i)");
  CHECK(has(parse_error(src), "abs[f64]"));
  // Duplicate (name, signature) is rejected; the same name with another signature is not.
  CHECK(has(parse_error("fun f(%a: i32)\nentry:\n  ret\nend\nfun f(%a: i32)\nentry:\n  ret\nend\n"),
            "duplicate function 'f' with signature [i32]"));
  CHECK(parse_error("fun f(%a: i32)\nentry:\n  ret\nend\nfun f(%a: i64)\nentry:\n  ret\nend\n").empty());
}

TEST(linking_type_parameters_are_ordinals) {
  // Renaming a type parameter does not change the declaration's identity, and a call states the open
  // signature (`#0` is the first type parameter of the callee), not the caller's spelling.
  Module m = load(R"(
fun id<T>(%x: T): T
entry:
  ret %x
end
fun main(): i32
  regs %v: i32
entry:
  %v = const.i32 4
  %v = call id<i32>[#0](%v)
  %v = call id<i32>(%v)
  ret %v
end
)");
  CHECK_EQ(run_i32(m, "main"), 4);
  CHECK(m.functions[0].sig() == "[#0]");
  CHECK(has(print_module(m), "call id<i32>[#0](%v)"));
  // Another spelling of the same open signature is a duplicate.
  CHECK(has(parse_error("fun id<T>(%x: T)\nentry:\n  ret\nend\nfun id<U>(%x: U)\nentry:\n  ret\nend\n"),
            "duplicate function 'id' with signature [#0]"));
}

TEST(linking_consumer_survives_a_new_overload) {
  // A consumer compiled against a library with one `f` keeps its target after the library adds an
  // overload: it names `[i32]`, and relinking does not re-run overload selection.
  constexpr std::string_view consumer = R"(
fun main(): i32
  regs %v: i32
entry:
  %v = const.i32 9
  %v = call [lib]f[i32](%v)
  ret %v
end
)";
  constexpr std::string_view lib1 = R"(
fun [lib]f(%x: i32): i32
entry:
  ret %x
end
)";
  constexpr std::string_view lib2 = R"(
fun [lib]f(%x: i64): i64
entry:
  ret %x
end
fun [lib]f(%x: i32): i32
  regs %r: i32
entry:
  %r = const.i32 1
  %r = add.i32 %r, %x
  ret %r
end
)";
  for (auto [lib, want] : {std::pair{lib1, 9}, std::pair{lib2, 10}}) {
    auto a = parse_module(consumer, "c.kir", {.resolve = false});
    auto b = parse_module(lib, "l.kir", {.resolve = false});
    REQUIRE(a.has_value());
    REQUIRE(b.has_value());
    std::vector<Module> parts;
    parts.push_back(std::move(*a));
    parts.push_back(std::move(*b));
    auto linked = link_modules(std::move(parts));
    if (!linked) std::println(stderr, "  {}", linked.error());
    REQUIRE(linked.has_value());
    CHECK(verify(*linked).empty());
    CHECK_EQ(run_i32(*linked, "main"), want);
  }
}
