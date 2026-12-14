// Structured linking (docs/design/modules.md): declarations are identified by (name, open signature), not by
// mangled names.

#include "support/compile_helper.h"
#include "image/image.h"
#include "ir/parser.h"
#include "ir/printer.h"
#include "test.h"
#include "vm/vm.h"

using namespace kit;

namespace {

Module load(std::string_view src) {
  auto m = parse_module(src, "t.kir");
  if (!m) std::println(stderr, "  {}", m.error());
  REQUIRE(m.has_value());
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

}  // namespace

TEST(linking_metadata_round_trips) {
  Module m = load(R"(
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
)");
  const Function& native = m.functions[m.index_of("[natives]typeName")];
  CHECK_EQ(native.binding(), "kit.rt.typeName");
  CHECK(native.meta.provenance == "N.k");
  auto again = parse_module(print_module(m), "again.kir");
  if (!again) std::println(stderr, "  {}", again.error());
  REQUIRE(again.has_value());
  CHECK(*again == m);
  // A 'meta' line must be followed by a declaration it can describe.
  CHECK(has(parse_error("meta internal\n"), "'meta' must precede a declaration"));
  CHECK(has(parse_error("native a.b\nfun f()\nentry:\n  ret\nend\n"), "'native' must precede an extern function"));
  CHECK(has(parse_error("meta public wat\nfun f()\nentry:\n  ret\nend\n"), "unknown generated kind 'wat'"));
}

TEST(linking_corrupt_metadata) {
  auto kimg = compile_kimg(std::array{SourceFile{"t.k", "var g: Int = 0\nfun main(): Int = g\n"}});
  REQUIRE(kimg.has_value());
  const std::vector<uint8_t>& good = *kimg;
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
  std::vector<std::vector<uint8_t>> parts = {*std_part, *lib_part, *app_part};
  auto r = link_parts(parts);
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
    std::vector<std::vector<uint8_t>> parts = {*std_part, lib, *app_part};
    auto r = link_parts(parts);
    if (!r.ok()) std::println(stderr, "  {}", r.error_text);
    REQUIRE(r.ok());
    Vm vm(*r.module);
    auto v = vm.call(r.module->entry_name(), {});
    if (!v) std::println(stderr, "  {}", v.error());
    REQUIRE(v.has_value());
    CHECK_EQ(v->as_i32(), 100 + 20 + 43 + 1000 + 2000);
  }
}
