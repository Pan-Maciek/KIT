// Whole-image cross-check: compares kitc's binary `.kimg` output
// (`--emit-kimg`, with and without `--part`) byte-for-byte against `image::save`
// via `ScopedVerifyKimg` over examples, `tests/data` programs and projects,
// `std/`, `kitc` itself, and `link_parts` inputs.
#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

#include "cli/compile.h"
#include "compiler/image_support.h"
#include "compiler/support.h"

namespace fs = std::filesystem;

namespace {

std::vector<SourceFile> data_sources(std::initializer_list<const char*> rels) {
  std::vector<SourceFile> out;
  for (const char* rel : rels) {
    std::string path = std::string("tests/data/") + rel;
    out.push_back({path, image_test::read_source(path)});
  }
  return out;
}

void check_whole_and_part(const std::vector<SourceFile>& files, std::span<const ModuleSpec> mods = {}) {
  ScopedVerifyKimg verify;
  auto whole = compile_module_ir(files, mods, "");
  if (!whole) std::println(stderr, "  {}", whole.error());
  REQUIRE(whole.has_value());

  auto part = compile(files, mods);
  if (!part.ok()) std::println(stderr, "  {}", part.error_text);
  REQUIRE(part.ok());
}

}  // namespace

TEST(image_crosscheck_examples) {
  std::vector<fs::path> paths;
  for (const auto& entry : fs::directory_iterator(KIT_EXAMPLES_DIR)) {
    if (entry.path().extension() == ".k") paths.push_back(entry.path());
  }
  std::ranges::sort(paths);
  REQUIRE(!paths.empty());
  for (const fs::path& p : paths) {
    const std::string rel = "examples/" + p.filename().string();
    check_whole_and_part({{rel, image_test::read_source(rel)}});
  }
}

TEST(image_crosscheck_tests_data) {
  for (const char* rel :
       {"argv.k", "golden/calls.k", "golden/consts.k", "golden/stores.k", "golden/structs.k"}) {
    check_whole_and_part(data_sources({rel}));
  }
  check_whole_and_part(data_sources({"multi_a.k", "multi_b.k"}));

  // Programs that use the `std-test` test library module.
  const std::vector<ModuleSpec> test_mods = {{std::string(kTestModule), {}}};
  for (const char* rel : {"overloading/Overloads.k", "testrunner/Passing.k"}) {
    std::vector<SourceFile> files = test_library_files();
    std::string path = std::string("tests/data/") + rel;
    files.push_back({path, image_test::read_source(path)});
    check_whole_and_part(files, test_mods);
  }

  // Valid `kit.toml` projects (`compile_project` cross-checks every module part).
  ScopedVerifyKimg verify;
  for (const char* name : {"app", "metrics-core", "metrics-prometheus", "tuples-lib", "tuples-app"}) {
    std::string dir = std::string(KIT_SOURCE_DIR) + "/tests/data/projects/" + name;
    auto built = compile_project(dir, false);
    if (!built) std::println(stderr, "  {}: {}", name, built.error());
    REQUIRE(built.has_value());
    auto linked = link_parts(std::move(built->parts));
    if (!linked.ok()) std::println(stderr, "  {}: {}", name, linked.error_text);
    REQUIRE(linked.ok());
  }
}

TEST(image_crosscheck_std_kitc_and_link_parts) {
  ScopedVerifyKimg verify;

  // `std` as a standalone module part, and `kitc` (compiler + driver) as a part linked with `std`.
  auto std_part = compile_module({}, {}, "std");
  if (!std_part) std::println(stderr, "  {}", std_part.error());
  REQUIRE(std_part.has_value());

  auto kitc = compile(image_test::compiler_sources());
  if (!kitc.ok()) std::println(stderr, "  {}", kitc.error_text);
  REQUIRE(kitc.ok());

  // Multi-module separate compilation and linking.
  std::vector<ModuleSpec> specs = {{"core", {}}, {"app2", {"core"}}};
  SourceFile core{"core.k",
                  "package core\nclass Box<T>(val v: T) {\n  fun get(): T = v\n}\n"
                  "fun <T> id(x: T): T = x\nval seed = 20\n",
                  "core"};
  SourceFile app{"app.k",
                 "package app\nimport core.*\nfun main(): Int = Box<Int>(id<Int>(seed)).get() + 22\n",
                 "app2"};
  auto core_part = compile_module(std::array{core}, std::span(specs).first(1), "core");
  if (!core_part) std::println(stderr, "  {}", core_part.error());
  REQUIRE(core_part.has_value());
  auto app_part = compile_module(std::array{core, app}, specs, "app2");
  if (!app_part) std::println(stderr, "  {}", app_part.error());
  REQUIRE(app_part.has_value());
  auto linked = link_parts({*std_part, *core_part, *app_part});
  if (!linked.ok()) std::println(stderr, "  {}", linked.error_text);
  REQUIRE(linked.ok());
  Vm vm(*linked.module);
  auto v = vm.call(linked.module->entry_name(), {});
  REQUIRE(v.has_value());
  CHECK_EQ(v->as_i32(), 42);
}
