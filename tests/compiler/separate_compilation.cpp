#include "compiler/support.h"
#include "image/image.h"

TEST(separate_compilation_and_link) {
  std::vector<ModuleSpec> specs = {{"core", {}}, {"app2", {"core"}}};
  SourceFile core{"core.kit",
                  "package core\nclass Box(val v: Int) { fun twice(): Int = v * 2 }\n"
                  "class InlineBuf {\n"
                  "  private inline val data: Array<Int>\n"
                  "  constructor fun new(n: Int, init: (Int) -> Int): InlineBuf = InlineBuf { data = Array<Int>(n, init) }\n"
                  "  fun at(i: Int): Int = data[i]\n"
                  "}\n"
                  "fun unusedHelper(): Int = 7\nval seed = 20\nenum class K { A, B }\n",
                  "core"};
  SourceFile app{"m.kit", "package app\nimport core.*\nimport kit.collection.*\nfun main(): Int = Box(seed).twice() + K.B.ordinal + listOf() + bufferValue()\n"
                        "fun bufferValue(): Int = InlineBuf(3) { i -> i + 10 }.at(2)\n"
                        "fun listOf(): Int {\n  val l = ArrayList<Int>()\n  l.add(1)\n  return l.size()\n}\n",
                 "app2"};
  auto std_part = compile_module({}, {}, "std");
  if (!std_part) std::println(stderr, "  {}", std_part.error());
  REQUIRE(std_part.has_value());
  std::vector<std::vector<uint8_t>> std_only = {*std_part};
  // std alone is a complete module.
  {
    auto r = link_parts(std_only);
    if (!r.ok()) std::println(stderr, "  {}", r.error_text);
    REQUIRE(r.ok());
  }
  std::vector<SourceFile> core_files = {core};
  std::vector<ModuleSpec> core_specs = {specs[0]};
  auto core_ir = compile_module_ir(core_files, core_specs, "core");
  REQUIRE(core_ir.has_value());
  std::vector<SourceFile> all = {core, app};
  auto app_ir = compile_module_ir(all, specs, "app2");
  REQUIRE(app_ir.has_value());
  // Each part holds only its own module; a library keeps every declaration.
  CHECK(contains(*core_ir, "fun [core]core.unusedHelper("));
  CHECK(core_ir->find("[app2]") == std::string::npos);
  CHECK(core_ir->find("fun [std]") == std::string::npos);
  CHECK(app_ir->find("fun [core]") == std::string::npos);
  CHECK(contains(*app_ir, "entry [app2]main[]"));
  // Private construction details must stay in the separately compiled library.
  CHECK(contains(*app_ir, "InlineBuf::new"));
  CHECK(app_ir->find("new.inline") == std::string::npos);
  auto core_part = compile_module(core_files, core_specs, "core");
  auto app_part = compile_module(all, specs, "app2");
  REQUIRE(core_part.has_value() && app_part.has_value());
  std::vector<std::vector<uint8_t>> parts = {*std_part, *core_part, *app_part};
  auto r = link_parts(parts);
  if (!r.ok()) std::println(stderr, "  {}", r.error_text);
  REQUIRE(r.ok());
  Vm vm(*r.module);
  auto v = vm.call(r.module->entry_name(), {});
  REQUIRE(v.has_value());
  CHECK_EQ(v->as_i32(), 40 + 1 + 1 + 12);
  // The same module linked twice: every name is defined twice.
  std::vector<std::vector<uint8_t>> dup_parts = {*std_part, *core_part, *core_part, *app_part};
  auto dup = link_parts(dup_parts);
  REQUIRE(!dup.ok());
  CHECK(contains(dup.error_text, "duplicate"));
  // Two different entry functions.
  auto ea = compile_module(std::array{SourceFile{"a.kit", "fun main(): Int = 1\n", "a"}},
                           std::array{ModuleSpec{"a", {}}}, "a");
  auto eb = compile_module(std::array{SourceFile{"b.kit", "fun main(): Int = 2\n", "b"}},
                           std::array{ModuleSpec{"b", {}}}, "b");
  REQUIRE(ea.has_value() && eb.has_value());
  std::vector<std::vector<uint8_t>> two_parts = {*std_part, *ea, *eb};
  auto two = link_parts(two_parts);
  REQUIRE(!two.ok());
  CHECK(contains(two.error_text, "two entry functions"));
}

TEST(module_part_images_link) {
  std::vector<ModuleSpec> specs = {{"core", {}}, {"app2", {"core"}}};
  SourceFile core{"core.kit", "package core\nclass Box(val v: Int) { fun twice(): Int = v * 2 }\nval seed = 20\n", "core"};
  SourceFile app{"m.kit", "package app\nimport core.*\nfun main(): Int = Box(seed).twice() + 2\n", "app2"};
  std::vector<SourceFile> core_files = {core};
  std::vector<ModuleSpec> core_specs = {specs[0]};
  std::vector<SourceFile> all = {core, app};
  auto std_part = compile_module({}, {}, "std");
  auto core_part = compile_module(core_files, core_specs, "core");
  auto app_part = compile_module(all, specs, "app2");
  REQUIRE(std_part.has_value() && core_part.has_value() && app_part.has_value());
  // A part image refuses to load as a whole program, but loads with link = false.
  auto as_program = image::load(*core_part);
  REQUIRE(!as_program.has_value());
  CHECK(contains(as_program.error(), "module part"));
  auto loaded = image::load(*core_part, image::LoadOptions{.link = false});
  REQUIRE(loaded.has_value());
  // Linked from images.
  std::vector<std::vector<uint8_t>> linked_parts = {*std_part, *core_part, *app_part};
  auto r = link_parts(linked_parts);
  if (!r.ok()) std::println(stderr, "  {}", r.error_text);
  REQUIRE(r.ok());
  Vm vm(*r.module);
  auto v = vm.call(r.module->entry_name(), {});
  REQUIRE(v.has_value());
  CHECK_EQ(v->as_i32(), 42);
  // A missing part leaves names unresolved.
  std::vector<std::vector<uint8_t>> missing_parts = {*std_part, *app_part};
  auto missing = link_parts(missing_parts);
  REQUIRE(!missing.ok());
  CHECK(contains(missing.error_text, "unknown"));
}

TEST(c_interop_separate_compilation) {
  auto part = [](std::string module, std::string result) {
    auto source = "package " + module + "\n@C(\"native_add\") external fun sum(a: Int, b: Int): " + result;
    return compile_module(std::array{SourceFile{"s.kit", source, module}}, std::array{ModuleSpec{module, {}}}, module);
  };
  auto a = part("left", "Int");
  auto b = part("right", "Int");
  auto bad = part("right", "Long");
  REQUIRE(a && b && bad);
  auto linked = link_parts(std::array{std_module_kimg(), *a, *b});
  REQUIRE(linked.ok());
  Vm vm(*linked.module);
  int bindings = 0;
  for (const auto& fn : linked.module->functions) {
    if (fn.binding_kind != BindingKind::C || fn.binding_name != "native_add") continue;
    ++bindings;
    auto value = vm.call(fn.name, std::array{Value::of_i32(40), Value::of_i32(2)});
    REQUIRE(value.has_value());
    CHECK_EQ(value->as_i32(), 42);
  }
  CHECK_EQ(bindings, 2);
  auto conflict = link_parts(std::array{std_module_kimg(), *a, *bad});
  REQUIRE(!conflict.ok());
  CHECK(contains(conflict.error_text, "conflicting signatures for C symbol 'native_add'"));
}
