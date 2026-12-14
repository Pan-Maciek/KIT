// Cross-check Kit's `.kimg` linker (`compiler/image/Linker.k`) and
// `ImgImage` + `Code` section writer (`compiler/image/ImageWriter.k`)
// against C++ `link_modules` and `image::save` byte-for-byte.
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <string>
#include <string_view>
#include <unistd.h>
#include <vector>

#include "support/compile_helper.h"
#include "compiler/image_support.h"
#include "compiler/support.h"
#include "image/image.h"
#include "ir/parser.h"
#include "vm/vm.h"

namespace fs = std::filesystem;
using namespace kit;

namespace {

struct TempDir {
  fs::path path;
  explicit TempDir(std::string_view tag) {
    path = fs::temp_directory_path() /
           std::format("kit-linker-test-{}-{}", static_cast<long>(::getpid()), tag);
    fs::create_directories(path);
  }
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
};

void write_bytes(const fs::path& p, std::span<const uint8_t> data) {
  std::ofstream out(p, std::ios::binary);
  REQUIRE(out.good());
  out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
  REQUIRE(out.good());
}

std::vector<uint8_t> read_bytes(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  REQUIRE(in.good());
  return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

struct KitcResult {
  int exit_code = 0;
  std::string output;
};

Vm& shared_kitc_vm() {
  static auto* vm = [] {
    HeapOptions heap_options;
    heap_options.initial_size = std::size_t{64} << 20;
    heap_options.stress_from_env = false;
    JitOptions jit_options = JitOptions::from_env();
    jit_options.log = false;
    return new Vm(kitc_module(), heap_options, std::move(jit_options));
  }();
  return *vm;
}

KitcResult run_kitc(const std::vector<std::string>& args) {
  const Module& kitc = kitc_module();
  const Function* fn = kitc.find(kitc.entry_name());
  REQUIRE(fn != nullptr);
  Vm& vm = shared_kitc_vm();
  vm.clear_exit_code();
  std::string out;
  vm.capture_output = &out;
  vm.capture_stderr = &out;

  std::expected<Value, std::string> r;
  {
    HandleScope scope(vm.heap());
    ArrayObject* raw =
        vm.heap().alloc_array(vm.types().string_array_mt(), static_cast<uint32_t>(args.size()));
    REQUIRE(raw != nullptr);
    Handle<ArrayObject> arr(vm.heap(), raw);
    for (std::size_t i = 0; i < args.size(); ++i) {
      StringObject* str = vm.heap().alloc_string(vm.types().string_mt(), args[i]);
      REQUIRE(str != nullptr);
      vm.heap().store_ref(arr.get(), arr->data() + 8 * i, str);
    }
    Value v{fn->regs[0].type, reinterpret_cast<uint64_t>(arr.get())};
    r = vm.call(kitc.entry_name(), std::span(&v, 1));
  }
  vm.capture_output = nullptr;
  vm.capture_stderr = nullptr;
  if (!r) {
    out += r.error();
    return {1, out};
  }
  int rc = vm.exit_code().value_or(0);
  vm.clear_exit_code();
  return {rc, out};
}

std::vector<uint8_t> kit_link(const TempDir& dir, const std::vector<std::vector<uint8_t>>& part_bytes,
                              std::span<const uint8_t> code = {}) {
  std::vector<std::string> args;
  args.push_back("--link");
  for (std::size_t i = 0; i < part_bytes.size(); ++i) {
    fs::path p = dir.path / std::format("part{}.kimg", i);
    write_bytes(p, part_bytes[i]);
    args.push_back(p.string());
  }
  if (!code.empty()) {
    fs::path cp = dir.path / "code.bin";
    write_bytes(cp, code);
    args.push_back("--code");
    args.push_back(cp.string());
  }
  fs::path out_path = dir.path / "out.kimg";
  args.push_back("-o");
  args.push_back(out_path.string());

  KitcResult res = run_kitc(args);
  if (res.exit_code != 0) std::println(stderr, "kitc --link failed: {}", res.output);
  REQUIRE(res.exit_code == 0);
  return read_bytes(out_path);
}

std::string kit_link_error(const TempDir& dir, std::initializer_list<std::string_view> kir_sources) {
  std::vector<std::string> args;
  args.push_back("--link");
  std::size_t idx = 0;
  for (std::string_view src : kir_sources) {
    auto m = parse_module(src, "p.kir", {.resolve = false});
    if (!m) std::println(stderr, "parse_module failed: {}", m.error());
    REQUIRE(m.has_value());
    std::vector<uint8_t> bytes = image::save(*m, image::SaveOptions{.part = true});
    fs::path p = dir.path / std::format("err_part{}.kimg", idx++);
    write_bytes(p, bytes);
    args.push_back(p.string());
  }
  fs::path out_path = dir.path / "err_out.kimg";
  args.push_back("-o");
  args.push_back(out_path.string());

  KitcResult res = run_kitc(args);
  CHECK(res.exit_code != 0);
  return res.output;
}

bool has(std::string_view hay, std::string_view needle) {
  bool ok = hay.find(needle) != std::string_view::npos;
  if (!ok) std::println(stderr, "  '{}' not found in '{}'", needle, hay);
  return ok;
}

}  // namespace

TEST(image_linker_std_and_app_and_projects) {
  TempDir dir("pos");

  // 1. std + simple app part.
  std::vector<uint8_t> std_bytes = image::save(std_module_part(), image::SaveOptions{.part = true});
  std::vector<ModuleSpec> simple_specs = {{"app", {}}};
  SourceFile simple_app{"simple.k", "fun main(): Int = 42\n", "app"};
  auto simple_part = compile_module(std::array{simple_app}, simple_specs, "app");
  REQUIRE(simple_part.has_value());
  std::vector<uint8_t> simple_bytes = image::save(*simple_part, image::SaveOptions{.part = true});

  auto cpp_simple = link_modules({std_module_part(), *simple_part});
  REQUIRE(cpp_simple.has_value());
  std::vector<uint8_t> expected_simple = image::save(*cpp_simple);
  std::vector<uint8_t> actual_simple = kit_link(dir, {std_bytes, simple_bytes});
  CHECK(actual_simple == expected_simple);

  // 2. Multi-module program with generics + globals.
  std::vector<ModuleSpec> specs = {{"core", {}}, {"app2", {"core"}}};
  SourceFile core{"core.k",
                  "package core\nclass Box<T>(val v: T) {\n  fun get(): T = v\n}\n"
                  "fun <T> id(x: T): T = x\nval seed = 20\n",
                  "core"};
  SourceFile app{"app.k",
                 "package app\nimport core.*\nfun main(): Int = Box<Int>(id<Int>(seed)).get() + 22\n",
                 "app2"};
  auto core_part = compile_module(std::array{core}, std::span(specs).first(1), "core");
  REQUIRE(core_part.has_value());
  auto app_part = compile_module(std::array{core, app}, specs, "app2");
  REQUIRE(app_part.has_value());

  auto cpp_multi = link_modules({std_module_part(), *core_part, *app_part});
  REQUIRE(cpp_multi.has_value());
  std::vector<uint8_t> expected_multi = image::save(*cpp_multi);
  std::vector<uint8_t> actual_multi =
      kit_link(dir, {std_bytes, image::save(*core_part, image::SaveOptions{.part = true}),
                     image::save(*app_part, image::SaveOptions{.part = true})});
  CHECK(actual_multi == expected_multi);

  // 3. kit.toml projects (including shared tuple shapes across parts).
  for (const char* name : {"app", "metrics-core", "metrics-prometheus", "tuples-lib", "tuples-app"}) {
    std::string proj_dir = std::string(KIT_SOURCE_DIR) + "/tests/data/projects/" + name;
    auto built = compile_project(proj_dir, false);
    if (!built) std::println(stderr, "  {}: {}", name, built.error());
    REQUIRE(built.has_value());

    std::vector<std::vector<uint8_t>> part_bytes;
    for (std::size_t i = 0; i < built->parts.size(); ++i) {
      if (!built->part_kimgs[i].empty()) part_bytes.push_back(built->part_kimgs[i]);
      else part_bytes.push_back(image::save(built->parts[i], image::SaveOptions{.part = true}));
    }
    auto cpp_proj = link_modules(std::move(built->parts));
    if (!cpp_proj) std::println(stderr, "  {}: {}", name, cpp_proj.error());
    REQUIRE(cpp_proj.has_value());
    std::vector<uint8_t> expected_proj = image::save(*cpp_proj);
    std::vector<uint8_t> actual_proj = kit_link(dir, part_bytes);
    CHECK(actual_proj == expected_proj);
  }

  // 4. Extern natives shared across parts.
  auto nat_a = parse_module(R"(
module "na" ""
native kit.rt.timeNs
extern fun [na]t(): i64
)",
                            "a.kir", {.resolve = false});
  auto nat_b = parse_module(R"(
module "nb" "" deps "na"
native kit.rt.timeNs
extern fun [na]t(): i64
fun [nb]main(): i32
  regs %x: i64, %r: i32
entry:
  %x = call [na]t[]()
  %r = const.i32 0
  ret %r
end
)",
                            "b.kir", {.resolve = false});
  REQUIRE(nat_a.has_value());
  REQUIRE(nat_b.has_value());
  auto cpp_nat = link_modules({*nat_a, *nat_b});
  REQUIRE(cpp_nat.has_value());
  std::vector<uint8_t> actual_nat =
      kit_link(dir, {image::save(*nat_a, image::SaveOptions{.part = true}),
                     image::save(*nat_b, image::SaveOptions{.part = true})});
  CHECK(actual_nat == image::save(*cpp_nat));
}

TEST(image_linker_code_section) {
  TempDir dir("code");
  std::vector<uint8_t> std_bytes = image::save(std_module_part(), image::SaveOptions{.part = true});
  std::vector<ModuleSpec> app_specs = {{"app", {}}};
  SourceFile app{"app.k", "fun main(): Int = 7\n", "app"};
  auto app_part = compile_module(std::array{app}, app_specs, "app");
  REQUIRE(app_part.has_value());
  std::vector<uint8_t> app_bytes = image::save(*app_part, image::SaveOptions{.part = true});

  auto cpp_linked = link_modules({std_module_part(), *app_part});
  REQUIRE(cpp_linked.has_value());

  // Non-8-byte-aligned code payload to exercise alignment & section table placement.
  const std::vector<uint8_t> fake_code = {0x48, 0x89, 0xe5, 0xb8, 0x2a, 0x00, 0x00, 0x00, 0x5d, 0xc3, 0x90, 0x90, 0xcc};
  std::vector<uint8_t> expected = image::save(*cpp_linked, image::SaveOptions{.code = fake_code});
  std::vector<uint8_t> actual = kit_link(dir, {std_bytes, app_bytes}, fake_code);
  CHECK(actual == expected);
  auto loaded = image::load(actual);
  REQUIRE(loaded.has_value());
  auto sec = image::code_section(actual);
  CHECK(std::vector<uint8_t>(sec.begin(), sec.end()) == fake_code);
}

TEST(image_linker_negative_cases) {
  TempDir dir("neg");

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

  // Duplicate module, global, struct, class, function.
  CHECK(has(kit_link_error(dir, {kLib, kLib}), "duplicate module 'lib'"));
  CHECK(has(kit_link_error(dir, {"module \"a\" \"\"\nglobal g: i32\n", "module \"b\" \"\"\nglobal g: i32\n"}),
            "duplicate global 'g'"));
  CHECK(has(kit_link_error(dir, {"module \"a\" \"\"\nstruct S size 4 align 4\n  field x: i32 at 0\nend\n",
                                 "module \"b\" \"\"\nstruct S size 4 align 4\n  field x: i32 at 0\nend\n"}),
            "duplicate struct 'S'"));
  CHECK(has(kit_link_error(dir, {"module \"a\" \"\"\nclass C\nend\n", "module \"b\" \"\"\nclass C\nend\n"}),
            "duplicate class 'C'"));
  CHECK(has(kit_link_error(dir, {"module \"a\" \"\"\nfun f(%x: i32): i32\nentry:\n  ret %x\nend\n",
                                 "module \"b\" \"\"\nfun f(%x: i32): i32\nentry:\n  ret %x\nend\n"}),
            "duplicate function 'f' with signature [i32]"));

  // Entry function errors.
  CHECK(has(kit_link_error(dir, {"module \"a\" \"\"\nentry a\nfun a()\nentry:\n  ret\nend\n",
                                 "module \"b\" \"\"\nentry b\nfun b()\nentry:\n  ret\nend\n"}),
            "two entry functions, 'a' and 'b'"));
  CHECK(has(kit_link_error(dir, {"module \"a\" \"\"\nentry missing\nfun a()\nentry:\n  ret\nend\n"}),
            "unknown entry function 'missing'"));

  // Unresolved call / class / field / global.
  CHECK(has(kit_link_error(dir, {"module \"a\" \"\"\nfun f(): i32\n  regs %r: i32\nentry:\n  %r = call gone[]()\n  ret %r\nend\n"}),
            "unknown function 'gone[]'"));
  CHECK(has(kit_link_error(dir, {"module \"a\" \"\"\nfun f()\n  regs %b: ref<NoSuch>\nentry:\n  %b = new NoSuch\n  ret\nend\n"}),
            "unknown class 'NoSuch'"));
  CHECK(has(kit_link_error(dir, {"module \"a\" \"\"\nclass B\nend\nfun f(%b: ref<B>): i32\n  regs %r: i32\nentry:\n  %r = field.load.i32 %b, B::missing\n  ret %r\nend\n"}),
            "class 'B' has no field 'missing'"));
  CHECK(has(kit_link_error(dir, {"module \"a\" \"\"\nfun f(): i32\n  regs %r: i32\nentry:\n  %r = global.load.i32 gone_g\n  ret %r\nend\n"}),
            "unknown global 'gone_g'"));

  // Visibility & dependency errors.
  CHECK(has(kit_link_error(dir, {kLib, "module \"app\" \"\" deps \"lib\"\nfun [app]main(): i32\n  regs %r: i32\nentry:\n  %r = call [lib]inner[]()\n  ret %r\nend\n"}),
            "'[app]main' uses '[lib]inner', which is internal to module 'lib'"));
  CHECK(has(kit_link_error(dir, {kLib, "module \"app\" \"\" deps \"lib\"\nfun [app]main(): i32\n  regs %r: i32\nentry:\n  %r = call [lib]secret[]()\n  ret %r\nend\n"}),
            "which is private to module 'lib' (file 'Lib.k')"));
  CHECK(has(kit_link_error(dir, {kLib, "module \"app\" \"\"\nfun [app]main(): i32\n  regs %r: i32\nentry:\n  %r = call [lib]outer[]()\n  ret %r\nend\n"}),
            "module 'app' does not depend on module 'lib'"));
  CHECK(has(kit_link_error(dir, {"module \"a\" \"\" deps \"gone\"\n"}),
            "module 'a' depends on missing module 'gone'"));
}
