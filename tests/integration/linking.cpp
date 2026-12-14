// Structured linking (docs/design/modules.md): declarations are identified by (name, open signature), not by
// mangled names.

#include "support/compile_helper.h"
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
  virtual put(i32): i32 = W::put[ref<W>, i32]
  virtual put(ref<String>): i32 = W::put[ref<W>, ref<String>]
end
class V extends W
  override W::put[i32] = V::put[ref<V>, i32]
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

// Parses each source as an unresolved part and links them; "" or the link / verify error.
std::string link_error(std::initializer_list<std::string_view> sources, Module* out = nullptr) {
  std::vector<Module> parts;
  for (std::string_view src : sources) {
    auto m = parse_module(src, "p.kir", {.resolve = false});
    if (!m) return m.error();
    parts.push_back(std::move(*m));
  }
  auto linked = link_modules(std::move(parts));
  if (!linked) return linked.error();
  auto errors = verify(*linked);
  if (!errors.empty()) return errors.front();
  if (out) *out = std::move(*linked);
  return {};
}

// Offset of a section's data in an image.
std::size_t section_offset(const std::vector<uint8_t>& bytes, image::SectionKind kind) {
  auto u = [&](std::size_t at, int n) {
    uint64_t v = 0;
    for (int i = 0; i < n; ++i) v |= uint64_t{bytes.at(at + static_cast<std::size_t>(i))} << (8 * i);
    return v;
  };
  for (std::size_t i = 0; i < u(16, 4); ++i) {
    std::size_t entry = image::kHeaderSize + i * image::kSectionEntrySize;
    if (u(entry, 4) == static_cast<uint32_t>(kind)) return u(entry + 8, 8);
  }
  REQUIRE(false);
  return 0;
}

// A library with one public and several hidden declarations.
constexpr std::string_view kLib = R"(
module "lib" "1.0"
meta internal
global [lib]hidden: i32
meta public
class [lib]Box
  meta private
  field secret: i32
  field open: i32
  meta internal
  virtual peek(): i32 = [lib]Box::peek[ref<[lib]Box>]
end
fun [lib]Box::peek(%this: ref<[lib]Box>): i32
  regs %v: i32
entry:
  %v = field.load.i32 %this, [lib]Box::open
  ret %v
end
meta internal
fun [lib]inner(): i32
  regs %v: i32
entry:
  %v = const.i32 1
  ret %v
end
meta private file "Lib.k"
fun [lib]secret(): i32
  regs %v: i32
entry:
  %v = const.i32 2
  ret %v
end
fun [lib]outer(): i32
  regs %v: i32
entry:
  %v = call [lib]inner[]()
  ret %v
end
)";

std::string app_using(std::string_view regs, std::string_view body) {
  return std::format(
      "module \"app\" \"\" deps \"lib\"\nfun [app]main(): i32\n  regs %r: i32{}\nentry:\n{}  ret %r\nend\n", regs,
      body);
}

}  // namespace

TEST(linking_module_visibility) {
  CHECK_EQ(link_error({kLib, app_using("", "  %r = call [lib]outer[]()\n")}), "");
  CHECK(has(link_error({kLib, app_using("", "  %r = call [lib]inner[]()\n")}),
            "'[app]main' uses '[lib]inner', which is internal to module 'lib'"));
  CHECK(has(link_error({kLib, app_using("", "  %r = call [lib]secret[]()\n")}),
            "which is private to module 'lib' (file 'Lib.k')"));
  CHECK(has(link_error({kLib, app_using("", "  %r = global.load.i32 [lib]hidden\n")}), "'[lib]hidden', which is internal"));
  CHECK(has(link_error({kLib, app_using(", %b: ref<[lib]Box>", "  %b = new [lib]Box\n  %r = field.load.i32 %b, [lib]Box::secret\n")}),
            "'[lib]Box::secret', which is private"));
  CHECK(has(link_error({kLib, app_using(", %b: ref<[lib]Box>", "  %b = new [lib]Box\n  %r = call.virt [lib]Box::peek[](%b)\n")}),
            "'[lib]Box::peek', which is internal"));
  CHECK_EQ(link_error({kLib, app_using(", %b: ref<[lib]Box>", "  %b = new [lib]Box\n  %r = field.load.i32 %b, [lib]Box::open\n")}),
           "");
}

TEST(linking_module_dependencies) {
  constexpr std::string_view mid = "module \"mid\" \"\" deps \"lib\"\n";
  auto app = [](std::string_view deps) {
    return std::format("module \"app\" \"\"{}\nfun [app]main(): i32\n  regs %r: i32\nentry:\n  %r = call [lib]outer[]()\n  ret %r\nend\n",
                       deps);
  };
  CHECK(has(link_error({kLib, app("")}), "module 'app' does not depend on module 'lib'"));
  // A declaration may arrive through a dependency of a dependency; the implicit module sees everything.
  CHECK_EQ(link_error({kLib, mid, app(" deps \"mid\"")}), "");
  CHECK_EQ(link_error({kLib, app(" implicit")}), "");
  CHECK(has(link_error({app(" deps \"gone\"")}), "unknown"));
  CHECK(has(link_error({"module \"a\" \"\" deps \"gone\"\n"}), "module 'a' depends on missing module 'gone'"));
  CHECK(has(link_error({kLib, kLib}), "duplicate module 'lib'"));
}

TEST(linking_stale_contracts) {
  const std::string app = app_using("", "  %r = call [lib]outer[]()\n");
  CHECK_EQ(link_error({kLib, app}), "");
  auto changed = [&](std::string_view from, std::string_view to) {
    std::string lib(kLib);
    std::size_t at = lib.find(from);
    REQUIRE(at != std::string::npos);
    lib.replace(at, from.size(), to);
    return link_error({lib, app});
  };
  // The library narrowed the visibility, renamed the function, or changed its result type.
  CHECK(has(changed("fun [lib]outer", "meta internal\nfun [lib]outer"), "is internal to module 'lib'"));
  CHECK(has(changed("fun [lib]outer", "fun [lib]other"), "unknown function '[lib]outer[]'"));
  CHECK(has(changed("fun [lib]outer(): i32\n  regs %v: i32\nentry:\n  %v = call [lib]inner[]()",
                    "fun [lib]outer(): i64\n  regs %v: i64\nentry:\n  %v = const.i64 1"),
            "[app]main"));
}

TEST(linking_same_name_in_two_modules) {
  auto part = [](std::string_view mod, int value) {
    return std::format(
        "module \"{0}\" \"\"\nclass [{0}]Box\nend\nfun [{0}]get(%b: ref<[{0}]Box>): i32\n  regs %v: i32\nentry:\n  %v = const.i32 {1}\n  ret %v\nend\n",
        mod, value);
  };
  Module m;
  std::string err = link_error({part("a", 40), part("b", 2), R"(
module "app" "" deps "a", "b"
fun main(): i32
  regs %a: ref<[a]Box>, %b: ref<[b]Box>, %x: i32, %y: i32
entry:
  %a = new [a]Box
  %b = new [b]Box
  %x = call [a]get[ref<[a]Box>](%a)
  %y = call [b]get[ref<[b]Box>](%b)
  %x = add.i32 %x, %y
  ret %x
end
)"},
                               &m);
  CHECK_EQ(err, "");
  CHECK_EQ(run_i32(m, "main"), 42);
}

TEST(linking_metadata_round_trips) {
  Module m;
  CHECK_EQ(link_error({kLib, app_using("", "  %r = call [lib]outer[]()\n"), R"(
module "natives" "0.2"
meta private file "N.k"
native kit.rt.typeName
extern fun [natives]typeName(%o: ref<Any>): ref<ImmutableArray<u8>>
meta public tuple
class __tuple.2<#A, #B>
  field _0: #A readonly
end
meta internal
struct [natives]P size 4 align 4
  meta private
  field x: i32 at 0
end
meta public structBox owner "[natives]P"
class [natives]P.__box
  field value: struct<[natives]P>
end
class Any
end
)"},
                       &m),
           "");
  const Function& native = m.functions[m.index_of("[natives]typeName")];
  CHECK_EQ(native.binding(), "kit.rt.typeName");
  CHECK(native.meta.provenance == "N.k");
  auto again = parse_module(print_module(m), "again.kir");
  if (!again) std::println(stderr, "  {}", again.error());
  REQUIRE(again.has_value());
  CHECK(*again == m);
  std::vector<uint8_t> bytes = image::save(m);
  auto loaded = image::load(bytes);
  if (!loaded) std::println(stderr, "  {}", loaded.error());
  REQUIRE(loaded.has_value());
  CHECK(*loaded == m);
  CHECK(image::save(*loaded) == bytes);
  // A 'meta' line must be followed by a declaration it can describe.
  CHECK(has(parse_error("meta internal\n"), "'meta' must precede a declaration"));
  CHECK(has(parse_error("native a.b\nfun f()\nentry:\n  ret\nend\n"), "'native' must precede an extern function"));
  CHECK(has(parse_error("meta public wat\nfun f()\nentry:\n  ret\nend\n"), "unknown generated kind 'wat'"));
}

TEST(linking_corrupt_metadata) {
  auto m = parse_module("module \"m\" \"\"\nglobal g: i32\nfun f()\nentry:\n  ret\nend\n", "m.kir");
  REQUIRE(m.has_value());
  const std::vector<uint8_t> good = image::save(*m);
  auto load_with = [&](image::SectionKind kind, std::size_t offset, uint8_t value) {
    std::vector<uint8_t> bytes = good;
    bytes.at(section_offset(bytes, kind) + offset) = value;
    auto r = image::load(bytes, image::LoadOptions{.verify_checksum = false});
    return r ? std::string() : r.error();
  };
  // Modules: count, then name, version, flags. Globals: count, then name, type, init, meta.
  CHECK(has(load_with(image::SectionKind::Modules, 12, 7), "invalid flags"));
  CHECK(has(load_with(image::SectionKind::Globals, 16, 3), "invalid visibility"));
  CHECK(has(load_with(image::SectionKind::Globals, 16, 0x7c), "invalid generated kind"));
  CHECK(has(load_with(image::SectionKind::Refs, 0, 0xff), "reference count"));
}

TEST(linking_compiled_modules) {
  // What a module may use of another's: nothing here is a false positive of the cross-module check.
  SourceFile lib{"Lib.k",
                 "package lib\n"
                 "private fun helper(): Int = 1\n"
                 "internal fun inside(): Int = 2\n"
                 "open class Base(private val id: Int) {\n"
                 "  internal open fun hidden(): Int = id\n"
                 "  private fun own(): Int = helper() + inside()\n"
                 "  open fun shown(): Int = own() + hidden()\n"
                 "  operator fun equals(other: Base): Boolean = id == other.id\n"
                 "  override fun hashCode(): ULong = id.toULong()\n"
                 "}\n"
                 "interface Named { fun name(): Int = helper() }\n"
                 "struct Point(private val x: Int, val y: Int)\n"
                 "enum class Color { Red, Green }\n"
                 "var counter = helper()\n"
                 "fun <T> pair(a: T) = (a, a)\n",
                 "lib"};
  SourceFile app{"App.k",
                 "package app\nimport lib.*\n"
                 "class Derived : Base(3), Named { override fun shown(): Int = super.shown() + name() }\n"
                 "fun main(): Int {\n"
                 "  val boxed: Any = Point(1, 2)\n"
                 "  val (a, b) = pair(boxed)\n"
                 "  val same: Any = Derived()\n"
                 "  var n = 0\n"
                 "  val bump = { n += Color.Green.ordinal; n }\n"
                 "  bump()\n"
                 "  val (c, d) = (1, 2)\n"
                 "  return Derived().shown() + counter + n + c + d + (if (a == b && same == Derived()) 100 else 0)\n"
                 "}\n",
                 "app2"};
  std::vector<ModuleSpec> specs = {{"lib", {}}, {"app2", {"lib"}}};
  std::vector<SourceFile> lib_files = {lib}, all = {lib, app};
  std::vector<ModuleSpec> lib_specs = {specs[0]};
  auto std_part = compile_module({}, {}, "std");
  auto lib_part = compile_module(lib_files, lib_specs, "lib");
  auto app_part = compile_module(all, specs, "app2");
  if (!lib_part) std::println(stderr, "  {}", lib_part.error());
  if (!app_part) std::println(stderr, "  {}", app_part.error());
  REQUIRE(std_part.has_value() && lib_part.has_value() && app_part.has_value());
  auto r = link_parts({*std_part, *lib_part, *app_part});
  if (!r.ok()) std::println(stderr, "  {}", r.error_text);
  REQUIRE(r.ok());
  Vm vm(*r.module);
  auto v = vm.call(r.module->entry_name(), {});
  if (!v) std::println(stderr, "  {}", v.error());
  REQUIRE(v.has_value());
  CHECK_EQ(v->as_i32(), (1 + 2 + 3 + 1) + 1 + 1 + 3 + 100);
}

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
fun id<#T>(%x: #T): #T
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
  // The printer spells the signature with the callee's own parameter name; either spelling parses to the same call.
  CHECK(has(print_module(m), "call id<i32>[#T](%v)"));
  Module named = load(R"(
fun id<#U>(%x: #U): #U
entry:
  ret %x
end
fun main(): i32
  regs %v: i32
entry:
  %v = const.i32 4
  %v = call id<i32>[#U](%v)
  ret %v
end
)");
  CHECK_EQ(run_i32(named, "main"), 4);
  CHECK(named.functions[0].sig() == "[#0]");
  CHECK(has(print_module(named), "call id<i32>[#U](%v)"));
  // A name the callee does not declare names no function.
  CHECK(has(parse_error("fun id<#U>(%x: #U): #U\nentry:\n  ret %x\nend\n"
                        "fun main(): i32\n  regs %v: i32\nentry:\n  %v = const.i32 4\n  %v = call id<i32>[#X](%v)\n  ret %v\nend\n"),
            "id"));
  // Another spelling of the same open signature is a duplicate.
  CHECK(has(parse_error("fun id<#T>(%x: #T)\nentry:\n  ret\nend\nfun id<#U>(%x: #U)\nentry:\n  ret\nend\n"),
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

// --- linker-assigned dispatch (docs/design/modules.md L3) ----------------------------------

namespace {

// A consumer part of `Lib`, written once and linked against each version of it.
constexpr std::string_view kDispatchApp = R"(
class Sub extends [lib]Base<i32>
  override [lib]Base::put[#0] = Sub::put[ref<Sub>, i32]
  iface [lib]Sized<i32>
end
fun Sub::put(%this: ref<Sub>, %x: i32): i32
  regs %r: i32
entry:
  %r = const.i32 100
  ret %r
end
fun Sub::init(): ref<Sub>
  regs %this: ref<Sub>
entry:
  %this = new Sub
  ret %this
end
fun main(): i32
  regs %s: ref<Sub>, %v: i32, %a: i32, %b: i32, %c: i32
entry:
  %s = call Sub::init()
  %v = const.i32 0
  %a = call.virt [lib]Base<i32>::put[#0](%s, %v)
  %b = call.virt [lib]Base<i32>::put[i32](%s, %v)
  %c = call.iface [lib]Sized<i32>::size[](%s)
  %a = add.i32 %a, %b
  %a = add.i32 %a, %c
  ret %a
end
)";

// `put(T)` and `put(i32)` collide on `Base<i32>`, and stay two slots.
constexpr std::string_view kDispatchLib = R"(
interface [lib]Sized<#T>
  virtual size(): i32 = [lib]Sized::size[ref<[lib]Sized<#0>>]
end
class [lib]Base<#T>
  virtual put(#T): i32 = [lib]Base::putT[ref<[lib]Base<#0>>, #0]
  virtual put(i32): i32 = [lib]Base::putInt[ref<[lib]Base<#0>>, i32]
  iface [lib]Sized<#T>
end
fun [lib]Sized::size<this #T>(%this: ref<[lib]Sized<#T>>): i32
  regs %r: i32
entry:
  %r = const.i32 1000
  ret %r
end
fun [lib]Base::putT<this #T>(%this: ref<[lib]Base<#T>>, %x: #T): i32
  regs %r: i32
entry:
  %r = const.i32 1
  ret %r
end
fun [lib]Base::putInt<this #T>(%this: ref<[lib]Base<#T>>, %x: i32): i32
  regs %r: i32
entry:
  %r = const.i32 20
  ret %r
end
)";

std::string replaced(std::string_view text, std::string_view from, std::string_view to) {
  std::string s(text);
  std::size_t at = s.find(from);
  REQUIRE(at != std::string::npos);
  s.replace(at, from.size(), to);
  return s;
}

}  // namespace

TEST(linking_dispatch_slots_survive_library_changes) {
  // Reordered declarations, and new overloads in the class and the interface.
  std::string v2 = replaced(kDispatchLib,
                            "  virtual put(#T): i32 = [lib]Base::putT[ref<[lib]Base<#0>>, #0]\n"
                            "  virtual put(i32): i32 = [lib]Base::putInt[ref<[lib]Base<#0>>, i32]\n",
                            "  virtual put(bool): i32 = [lib]Base::putBool[ref<[lib]Base<#0>>, bool]\n"
                            "  virtual put(i32): i32 = [lib]Base::putInt[ref<[lib]Base<#0>>, i32]\n"
                            "  virtual put(#T): i32 = [lib]Base::putT[ref<[lib]Base<#0>>, #0]\n"
                            "  virtual a(): i32 = [lib]Base::a[ref<[lib]Base<#0>>]\n");
  v2 = replaced(v2, "  virtual size(): i32", "  virtual size(i32): i32\n  virtual size(): i32");
  v2 = replaced(v2, "  iface [lib]Sized<#T>\n",
                "  iface [lib]Sized<#T>\n  implement [lib]Sized<#T>::size[i32] = [lib]Base::sized[ref<[lib]Base<#0>>, i32]\n");
  v2 +=
      "fun [lib]Base::putBool<this #T>(%this: ref<[lib]Base<#T>>, %x: bool): i32\n  regs %r: i32\nentry:\n"
      "  %r = const.i32 3\n  ret %r\nend\n"
      "fun [lib]Base::a<this #T>(%this: ref<[lib]Base<#T>>): i32\n  regs %r: i32\nentry:\n  %r = const.i32 4\n  ret %r\nend\n"
      "fun [lib]Base::sized<this #T>(%this: ref<[lib]Base<#T>>, %x: i32): i32\nentry:\n  ret %x\nend\n";
  uint32_t slot_v1 = 0;
  for (std::string_view lib : {std::string_view(kDispatchLib), std::string_view(v2)}) {
    Module m;
    CHECK_EQ(link_error({kDispatchApp, lib}, &m), "");
    CHECK_EQ(run_i32(m, "main"), 100 + 20 + 1000);
    const ClassInfo* base = m.find_class("[lib]Base");
    REQUIRE(base != nullptr);
    const uint32_t slot = base->vmethod_index("put", "[#0]");
    if (lib == std::string_view(kDispatchLib))
      slot_v1 = slot;
    else
      CHECK(slot != slot_v1);  // the numbers moved; the consumer did not name them
    // The image and text keep the relationships, not the numbers.
    auto loaded = image::load_verified(image::save(m));
    REQUIRE(loaded.has_value());
    CHECK(*loaded == m);
    auto again = parse_module(print_module(m), "again.kir");
    REQUIRE(again.has_value());
    CHECK(*again == m);
  }
}

TEST(linking_dispatch_relationships_are_checked) {
  auto link = [](std::string_view app) { return link_error({app, kDispatchLib}); };
  CHECK(has(link(replaced(kDispatchApp, "override [lib]Base::put[#0]", "override [lib]Base::put[bool]")),
            "declares no virtual method 'put[bool]'"));
  CHECK(has(link(replaced(kDispatchApp, "override [lib]Base::put[#0]", "override Sub::put[#0]")),
            "'Sub' is not a superclass"));
  CHECK(has(link(replaced(kDispatchApp, "override [lib]Base::put[#0]", "virtual put(i32): i32 = Sub::put[ref<Sub>, i32]\n"
                                                                       "  override [lib]Base::put[#0]")),
            "redeclares an inherited one"));
  CHECK(has(link(replaced(kDispatchApp, "iface [lib]Sized<i32>",
                          "iface [lib]Sized<i32>\n  implement [lib]Sized<i32>::nope[] = Sub::put[ref<Sub>, i32]")),
            "declares no virtual method 'nope[]'"));
  // The implementation must have the declaration's types in the subclass's context.
  std::string wrong = replaced(kDispatchApp, "extends [lib]Base<i32>", "extends [lib]Base<i64>");
  wrong = replaced(wrong, "iface [lib]Sized<i32>", "iface [lib]Sized<i64>");
  CHECK(has(link(wrong), "expected i64"));
}

TEST(linking_modules_dispatch_without_recompiling_consumers) {
  // The application is compiled once, against the first version of the library, and relinked with the second.
  const std::string v1 =
      "package lib\n"
      "interface Shape { fun area(): Int\n  fun describe(): Int = 1000 }\n"
      "interface Named : Shape { override fun describe(): Int = 2000 }\n"
      "open class Box<T>(val v: T) : Shape {\n"
      "  open fun put(x: T): Int = 1\n"
      "  open fun put(x: Int): Int = 20\n"
      "  override fun area(): Int = 3\n"
      "}\n";
  const std::string v2 =
      "package lib\n"
      "interface Shape { fun extra(): Int = 7\n  fun describe(): Int = 1000\n  fun area(): Int }\n"
      "interface Named : Shape { override fun describe(): Int = 2000 }\n"
      "open class Box<T>(val v: T) : Shape {\n"
      "  override fun area(): Int = 3\n"
      "  open fun put(x: Boolean): Int = 5\n"
      "  open fun put(x: Int): Int = 20\n"
      "  open fun put(x: T): Int = 1\n"
      "  open fun another(): Int = 9\n"
      "}\n";
  SourceFile app{"App.k",
                 "package app\nimport lib.*\n"
                 "open class IntBox : Box<Int>(0) {\n"
                 "  override fun area(): Int = super.area() + 40\n"
                 "}\n"
                 "class StringBox : Box<String>(\"s\") { override fun put(x: String): Int = 100 }\n"
                 "class NamedBox : Box<Int>(0), Named\n"
                 "fun main(): Int {\n"
                 "  val s: Box<String> = StringBox()\n"
                 "  val i: Shape = IntBox()\n"
                 "  val n: Box<Int> = NamedBox()\n"
                 "  return s.put(\"a\") + s.put(1) + i.area() + i.describe() + n.describe()\n"
                 "}\n",
                 "app2"};
  std::vector<ModuleSpec> specs = {{"lib", {}}, {"app2", {"lib"}}};
  std::vector<ModuleSpec> lib_specs = {specs[0]};
  auto std_part = compile_module({}, {}, "std");
  std::vector<SourceFile> lib_v1 = {{"Lib.k", v1, "lib"}};
  auto lib1 = compile_module(lib_v1, lib_specs, "lib");
  std::vector<SourceFile> lib_v2 = {{"Lib.k", v2, "lib"}};
  auto lib2 = compile_module(lib_v2, lib_specs, "lib");
  std::vector<SourceFile> all = {{"Lib.k", v1, "lib"}, app};
  auto app_part = compile_module(all, specs, "app2");
  if (!app_part) std::println(stderr, "  {}", app_part.error());
  REQUIRE(std_part.has_value() && lib1.has_value() && lib2.has_value() && app_part.has_value());
  for (const auto& lib : {*lib1, *lib2}) {
    auto r = link_parts({*std_part, lib, *app_part});
    if (!r.ok()) std::println(stderr, "  {}", r.error_text);
    REQUIRE(r.ok());
    Vm vm(*r.module);
    auto v = vm.call(r.module->entry_name(), {});
    if (!v) std::println(stderr, "  {}", v.error());
    REQUIRE(v.has_value());
    CHECK_EQ(v->as_i32(), 100 + 20 + 43 + 1000 + 2000);
  }
}
