// Structured linking (docs/design/modules.md): declarations are identified by (name, open signature), not by
// mangled names.

#include "support/compile_helper.h"
#include "image/image.h"
#include "test.h"
#include "vm/vm.h"

using namespace kit;

namespace {

bool has(std::string_view hay, std::string_view needle) {
  bool ok = hay.find(needle) != std::string_view::npos;
  if (!ok) std::println(stderr, "  '{}' not found in '{}'", needle, hay);
  return ok;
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

}  // namespace

TEST(linking_corrupt_metadata) {
  auto kimg = compile_kimg(std::array{SourceFile{"t.kit", "var g: Int = 0\nfun main(): Int = g\n"}});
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
  SourceFile lib{"Lib.kit",
                 "package lib\n"
                 "private fun helper(): Int = 1\n"
                 "internal fun inside(): Int = 2\n"
                 "trait Base {\n"
                 "  val id: Int\n"
                 "  internal fun hidden(): Int = id\n"
                 "  fun own(): Int = helper() + inside()\n"
                 "  fun shown(): Int = own() + hidden()\n"
                 "  operator fun equals(other: Base): Boolean = id == other.id\n"
                 "  override fun hashCode(): ULong = id.toULong()\n"
                 "}\n"
                 "trait Named { fun name(): Int = helper() }\n"
                 "struct Point(private val x: Int, val y: Int)\n"
                 "enum class Color { Red, Green }\n"
                 "var counter = helper()\n"
                 "fun <T> pair(a: T) = (a, a)\n",
                 "lib"};
  SourceFile app{"App.kit",
                 "package app\nimport lib.*\n"
                 "class Derived(val id: Int) : Base, Named { fun derivedShown(): Int = shown() + name() }\n"
                 "fun main(): Int {\n"
                 "  val boxed: Any = Point(1, 2)\n"
                 "  val (a, b) = pair(boxed)\n"
                 "  val same: Any = Derived(3)\n"
                 "  var n = 0\n"
                 "  val bump = { n += Color.Green.ordinal; n }\n"
                 "  bump()\n"
                 "  val (c, d) = (1, 2)\n"
                 "  return Derived(3).derivedShown() + counter + n + c + d + (if (a == b && same == Derived(3)) 100 else 0)\n"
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

TEST(linking_modules_dispatch_without_recompiling_consumers) {
  // The application is compiled once, against the first version of the library, and relinked with the second.
  const std::string v1 =
      "package lib\n"
      "trait Shape { fun area(): Int\n  fun describe(): Int = 1000 }\n"
      "trait Named : Shape { override fun describe(): Int = 2000 }\n"
      "trait Box<T> : Shape {\n"
      "  fun put(x: T): Int = 1\n"
      "  fun put(x: Int): Int = 20\n"
      "  override fun area(): Int = 3\n"
      "}\n";
  const std::string v2 =
      "package lib\n"
      "trait Shape { fun extra(): Int = 7\n  fun describe(): Int = 1000\n  fun area(): Int }\n"
      "trait Named : Shape { override fun describe(): Int = 2000 }\n"
      "trait Box<T> : Shape {\n"
      "  override fun area(): Int = 3\n"
      "  fun put(x: Boolean): Int = 5\n"
      "  fun put(x: Int): Int = 20\n"
      "  fun put(x: T): Int = 1\n"
      "  fun another(): Int = 9\n"
      "}\n";
  SourceFile app{"App.kit",
                 "package app\nimport lib.*\n"
                 "class IntBox : Box<String> {\n"
                 "  override fun area(): Int = 43\n"
                 "}\n"
                 "class StringBox : Box<String> { override fun put(x: String): Int = 100 }\n"
                 "class NamedBox : Box<String>, Named\n"
                 "fun main(): Int {\n"
                 "  val s: Box<String> = StringBox()\n"
                 "  val i: Shape = IntBox()\n"
                 "  val n: Box<String> = NamedBox()\n"
                 "  return s.put(\"a\") + s.put(1) + i.area() + i.describe() + n.describe()\n"
                 "}\n",
                 "app2"};
  std::vector<ModuleSpec> specs = {{"lib", {}}, {"app2", {"lib"}}};
  std::vector<ModuleSpec> lib_specs = {specs[0]};
  auto std_part = compile_module({}, {}, "std");
  std::vector<SourceFile> lib_v1 = {{"Lib.kit", v1, "lib"}};
  auto lib1 = compile_module(lib_v1, lib_specs, "lib");
  std::vector<SourceFile> lib_v2 = {{"Lib.kit", v2, "lib"}};
  auto lib2 = compile_module(lib_v2, lib_specs, "lib");
  std::vector<SourceFile> all = {{"Lib.kit", v1, "lib"}, app};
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
