// Test-only .kit front end backed by the self-hosted compiler (build/kit.kimg,
// or KIT_KITC if set), reading std/kit/**/*.kit and std/test/**/*.kit directly from disk.

#include "support/compile_helper.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <print>
#include <sstream>
#include <unistd.h>
#include <utility>
#include <vector>

#include "image/exe.h"
#include "image/image.h"
#include "ir/string_literal.h"
#include "runtime/heap.h"
#include "runtime/object.h"
#include "vm/vm.h"
#include "test.h"

namespace fs = std::filesystem;

namespace kit {

namespace {

bool read_file(const fs::path& path, std::string& out) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return false;
  std::ostringstream ss;
  ss << f.rdbuf();
  out = std::move(ss).str();
  return true;
}

bool write_file(const fs::path& path, std::string_view text) {
  std::ofstream f(path, std::ios::binary);
  f.write(text.data(), static_cast<std::streamsize>(text.size()));
  return static_cast<bool>(f);
}

void replace_all(std::string& s, std::string_view from, std::string_view to) {
  if (from.empty()) return;
  for (std::size_t pos = 0; (pos = s.find(from, pos)) != std::string_view::npos; pos += to.size())
    s.replace(pos, from.size(), to);
}

[[noreturn]] void fatal(std::string_view msg) {
  std::println(stderr, "kit_tests: kitc: {}", msg);
  std::exit(2);
}

std::vector<fs::path> list_k_files(const fs::path& dir) {
  std::vector<fs::path> paths;
  std::error_code ec;
  for (const auto& entry : fs::recursive_directory_iterator(dir, ec)) {
    if (entry.is_regular_file() && entry.path().extension() == ".kit") paths.push_back(entry.path());
  }
  std::ranges::sort(paths);
  return paths;
}

const std::vector<fs::path>& std_files() {
  static const std::vector<fs::path> files = list_k_files(fs::path(KIT_SOURCE_DIR) / "std" / "kit");
  return files;
}

const std::vector<fs::path>& std_test_files() {
  static const std::vector<fs::path> files = list_k_files(fs::path(KIT_SOURCE_DIR) / "std" / "test");
  return files;
}

// A fresh directory under the system temp dir, removed on destruction.
struct TempDir {
  fs::path path;
  TempDir() {
    std::string tmpl = (fs::temp_directory_path() / "kitc-XXXXXX").string();
    if (!mkdtemp(tmpl.data())) fatal("cannot create a temporary directory");
    path = tmpl;
  }
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
  TempDir(const TempDir&) = delete;
  TempDir& operator=(const TempDir&) = delete;
};

struct CaptureGuard {
  Vm& vm;
  CaptureGuard(Vm& in, std::string* out, std::string* err) : vm(in) {
    vm.capture_output = out;
    vm.capture_stderr = err;
  }
  ~CaptureGuard() {
    vm.capture_output = nullptr;
    vm.capture_stderr = nullptr;
  }
};

// image_bytes and module are declared before vm so ~Vm() runs before ~Module() and image_bytes.
struct KitcState {
  std::vector<uint8_t> image_bytes;
  std::unique_ptr<Module> module;
  std::unique_ptr<Vm> vm;
};

KitcState& kitc_state() {
  static KitcState state = [] {
    KitcState s;
    const char* path = std::getenv("KIT_KITC");
    if (path && *path) {
      auto bytes = image::read_file_bytes(path);
      if (!bytes) fatal(std::format("cannot read '{}': {}", path, bytes.error()));
      s.image_bytes = std::move(*bytes);
      auto m = image::load(s.image_bytes);
      if (!m) fatal(std::format("{}: {}", path, m.error()));
      s.module = std::make_unique<Module>(std::move(*m));
    } else {
      std::string kit_exe = std::string(KIT_BINARY_DIR) + "/kit";
      auto embedded = image::read_embedded_image(kit_exe);
      if (!embedded) fatal(embedded.error());
      if (*embedded) {
        s.image_bytes = std::move(**embedded);
        // read_embedded_image() already verified the footer checksum.
        auto m = image::load(s.image_bytes, {.verify_checksum = false});
        if (!m) fatal(std::format("{}: {}", kit_exe, m.error()));
        s.module = std::make_unique<Module>(std::move(*m));
      } else {
        std::string default_path = std::string(KIT_BINARY_DIR) + "/kit.kimg";
        auto bytes = image::read_file_bytes(default_path);
        if (!bytes) fatal(std::format("cannot read '{}': {}", default_path, bytes.error()));
        s.image_bytes = std::move(*bytes);
        auto m = image::load(s.image_bytes);
        if (!m) fatal(std::format("{}: {}", default_path, m.error()));
        s.module = std::make_unique<Module>(std::move(*m));
      }
    }
    return s;
  }();
  return state;
}

Vm& kitc_vm(KitcState& s) {
  if (!s.vm) {
    // Isolate kitc's own VM from user env flags (KIT_GC_STRESS, KIT_JIT_DUMP).
    HeapOptions heap_options;
    heap_options.initial_size = std::size_t{64} << 20;
    heap_options.stress_from_env = false;
    JitOptions jit_options = JitOptions::from_env();
    jit_options.log = false;  // KIT_LOG is for the test program
    jit_options.dump.clear();
    jit_options.precompiled = image::code_section(s.image_bytes);
    auto vm = std::make_unique<Vm>(*s.module, heap_options, std::move(jit_options));
    if (auto r = vm->init_globals(); !r) fatal(std::format("init_globals failed: {}", r.error()));
    s.vm = std::move(vm);
  }
  return *s.vm;
}

// Runs kit.kimg's `main(["compile", args...])`; returns its exit code and writes stdout/stderr.
int run_kitc(const std::vector<std::string>& args, std::string& out, std::string& err) {
  KitcState& state = kitc_state();
  const Module& kitc = *state.module;
  // The entry of the compiler project is module-qualified: `[kit]main`.
  const std::string entry(kitc.entry_name());
  const Function* fn = kitc.find(entry);
  if (!fn || fn->num_params != 1 || fn->regs[0].type.non_null() != Type::ref_array(Type::ref_string())) {
    err += "kitc: module has no main(args: Array<String>)\n";
    return 1;
  }
  std::vector<std::string> full_args;
  full_args.reserve(args.size() + 1);
  full_args.emplace_back("compile");
  full_args.insert(full_args.end(), args.begin(), args.end());

  Vm& vm = kitc_vm(state);
  vm.clear_exit_code();
  std::expected<Value, std::string> result;
  {
    CaptureGuard capture(vm, &out, &err);
    HandleScope scope(vm.heap());
    ArrayObject* raw =
        vm.heap().alloc_array(vm.types().string_array_mt(), static_cast<uint32_t>(full_args.size()));
    if (!raw) fatal("out of memory allocating kitc arguments");
    Handle<ArrayObject> arr(vm.heap(), raw);
    for (std::size_t i = 0; i < full_args.size(); ++i) {
      StringObject* str = vm.heap().alloc_string(vm.types().string_mt(), full_args[i]);
      if (!str) fatal("out of memory allocating kitc arguments");
      vm.heap().store_ref(arr.get(), arr->data() + 8 * i, str);
    }
    Value v{fn->regs[0].type, reinterpret_cast<uint64_t>(arr.get())};
    result = vm.call(entry, std::span(&v, 1));
  }
  if (!result) {
    err += std::format("kitc: runtime error: {}\n", result.error());
    state.vm.reset();
    return 1;
  }
  int rc = vm.exit_code().value_or(0);
  vm.clear_exit_code();
  return rc;
}

int run_kitc(const std::vector<std::string>& args, std::string& err) {
  std::string out;
  return run_kitc(args, out, err);
}

// run_kitc() with the diagnostics' paths mapped back by `renames`, most
// specific first. Returns the error text if kitc failed.
std::expected<void, std::string> run_kitc_renaming(const std::vector<std::string>& args,
                                                   std::span<const std::pair<std::string, std::string>> renames) {
  std::string err;
  int rc = run_kitc(args, err);
  for (const auto& [from, to] : renames) replace_all(err, from, to);
  while (!err.empty() && err.back() == '\n') err.pop_back();
  if (rc != 0) return std::unexpected(err.empty() ? std::format("kitc: failed with exit code {}", rc) : err);
  return {};
}

// Runs the IR verifier on a linked image; the C++ loader does not type-check code.
std::expected<void, std::string> verify_image(const fs::path& path) {
  auto r = run_kitc_renaming({"--verify", path.string()}, {});
  if (!r) return std::unexpected("internal compiler error: invalid program: " + r.error());
  return {};
}

// Appends std/**/*.kit, `--module`, `--emit-module`, `--external`, `--list-tests` args.
void append_kitc_inputs(const TempDir& tmp, std::span<const SourceFile> files, std::span<const ModuleSpec> modules,
                        std::string_view emit_module, std::string_view external, std::vector<std::string>* tests,
                        const fs::path& tests_path, std::vector<std::string>& args,
                        std::vector<std::pair<std::string, std::string>>& renames) {
  for (const fs::path& sf : std_files()) {
    args.emplace_back("--std");
    args.push_back(sf.string());
  }
  auto add_file = [&](std::size_t i) {
    fs::path dir = tmp.path / std::format("src{}", i);
    fs::create_directories(dir);
    fs::path p = dir / fs::path(files[i].filename).filename();
    if (p.filename().empty()) p = dir / "input.kit";
    if (!write_file(p, files[i].source)) fatal(std::format("cannot write '{}'", p.string()));
    args.insert(args.end(), {"--source-root", dir.string(), p.string()});
    renames.emplace_back(p.string(), files[i].filename);
  };
  for (std::size_t i = 0; i < files.size(); ++i)
    if (files[i].module.empty()) add_file(i);
  for (const ModuleSpec& ms : modules) {
    args.push_back("--module");
    args.push_back(ms.name);
    if (!ms.deps.empty()) {
      std::string deps;
      for (const auto& d : ms.deps) deps += (deps.empty() ? "" : ",") + d;
      args.push_back("--deps");
      args.push_back(deps);
    }
    for (std::size_t i = 0; i < files.size(); ++i)
      if (files[i].module == ms.name) add_file(i);
  }
  if (!emit_module.empty()) {
    args.push_back("--emit-module");
    args.push_back(std::string(emit_module));
  }
  if (!external.empty()) {
    args.push_back("--external");
    args.push_back(std::string(external));
  }
  if (tests) {
    args.push_back("--list-tests");
    args.push_back(tests_path.string());
  }
  renames.emplace_back((tmp.path / "").string(), "");
}

std::expected<void, std::string> validate_file_modules(std::span<const SourceFile> files,
                                                       std::span<const ModuleSpec> modules) {
  for (const SourceFile& f : files) {
    bool known = f.module.empty();
    for (const ModuleSpec& ms : modules) known = known || ms.name == f.module;
    if (!known)
      return std::unexpected(
          std::format("error: file '{}' is in module '{}', which is not declared", f.filename, f.module));
  }
  return {};
}

  // Runs kitc to emit a binary `.kimg` part directly, returning the `.kimg` bytes.
std::expected<std::vector<uint8_t>, std::string> kitc_module_part_bytes(
    std::span<const SourceFile> files, std::span<const ModuleSpec> modules,
    std::string_view emit_module, std::string_view external = {},
    std::vector<std::string>* tests = nullptr) {
  if (auto ok = validate_file_modules(files, modules); !ok) return std::unexpected(ok.error());
  TempDir tmp;
  std::vector<std::string> args;
  std::vector<std::pair<std::string, std::string>> renames;
  fs::path tests_path = tmp.path / "tests.txt";
  append_kitc_inputs(tmp, files, modules, emit_module, external, tests, tests_path, args, renames);

  fs::path kimg_path = tmp.path / "out.kimg";
  args.push_back("--emit-kimg");
  args.push_back(kimg_path.string());
  args.push_back("--part");

  if (auto r = run_kitc_renaming(args, renames); !r) return std::unexpected(r.error());
  std::string kimg_bytes;
  if (!read_file(kimg_path, kimg_bytes)) return std::unexpected("kitc: wrote no .kimg output");
  if (tests) {
    std::string list;
    if (!read_file(tests_path, list)) return std::unexpected("kitc: wrote no test list");
    std::istringstream lines(list);
    for (std::string line; std::getline(lines, line);) tests->push_back(std::move(line));
  }
  return std::vector<uint8_t>(kimg_bytes.begin(), kimg_bytes.end());
}

// std as a module part `.kimg`: loaded from KIT_BINARY_DIR/std.kimg, or
// with KIT_KITC, compiled once by that kitc so the two always match.
const std::vector<uint8_t>& std_part_kimg() {
  static const std::vector<uint8_t> bytes = [] {
    const char* path = std::getenv("KIT_KITC");
    if (path && *path) {
      auto b = kitc_module_part_bytes({}, {}, "std");
      if (!b) fatal(std::format("compiling std failed: {}", b.error()));
      return std::move(*b);
    }
    std::string std_bytes;
    std::string std_path = std::string(KIT_BINARY_DIR) + "/std.kimg";
    if (!read_file(std_path, std_bytes)) fatal(std::format("cannot read '{}'", std_path));
    return std::vector<uint8_t>(std_bytes.begin(), std_bytes.end());
  }();
  return bytes;
}

const Module& std_part() {
  static const Module part = [] {
    const auto& bytes = std_part_kimg();
    auto m = image::load(bytes, image::LoadOptions{.link = false});
    if (!m) fatal(std::format("std.kimg: {}", m.error()));
    return std::move(*m);
  }();
  return part;
}

}  // namespace

const Module& kitc_module() { return *kitc_state().module; }

const Module& std_module_part() { return std_part(); }

const std::vector<uint8_t>& std_module_kimg() { return std_part_kimg(); }

CompileResult compile(std::span<const SourceFile> files) { return compile(files, {}); }

bool is_project_path(const fs::path& path) {
  std::error_code ec;
  if (path.filename() == "kit.toml") return fs::is_regular_file(path, ec);
  return fs::is_directory(path, ec) && fs::is_regular_file(path / "kit.toml", ec);
}

std::expected<ProjectBuild, std::string> compile_project(const std::string& path, bool with_tests) {
  if (!is_valid_utf8(path)) return std::unexpected("error: the project path is not valid UTF-8");
  TempDir tmp;
  fs::path out = tmp.path / "out";
  fs::create_directories(out);
  std::vector<std::string> args;
  for (const fs::path& f : std_files()) {
    args.emplace_back("--std");
    args.push_back(f.string());
  }
  if (with_tests) {
    for (const fs::path& f : std_test_files()) {
      args.emplace_back("--test-lib");
      args.push_back(f.string());
    }
  }
  args.insert(args.end(), {"--project", path, "--out-dir", out.string()});
  if (auto r = run_kitc_renaming(args, {}); !r) return std::unexpected(r.error());

  std::string plan;
  if (!read_file(out / "plan.txt", plan)) return std::unexpected("kitc: wrote no build plan");
  ProjectBuild build;
  build.parts.push_back(std_part());
  build.part_kimgs.push_back(std_part_kimg());
  std::istringstream lines(plan);
  for (std::string line; std::getline(lines, line);) {
    std::size_t tab = line.find('\t');
    if (tab == std::string::npos) return std::unexpected(std::format("kitc: bad build plan line '{}'", line));
    std::string what = line.substr(0, tab);
    std::string rest = line.substr(tab + 1);
    if (what == "kind") {
      build.kind = rest;
    } else if (what == "test") {
      build.tests.push_back(rest);
    } else if (what == "part-kimg") {
      std::string kimg_bytes;
      if (!read_file(out / rest, kimg_bytes)) return std::unexpected(std::format("kitc: wrote no '{}'", rest));
      auto m = image::load(std::span(reinterpret_cast<const uint8_t*>(kimg_bytes.data()), kimg_bytes.size()),
                           image::LoadOptions{.link = false});
      if (!m) return std::unexpected(std::format("internal compiler error: kitc produced corrupt image: {}", m.error()));
      build.parts.push_back(std::move(*m));
      build.part_kimgs.emplace_back(kimg_bytes.begin(), kimg_bytes.end());
    } else if (what == "bundle") {
      std::size_t second = rest.find('\t');
      std::string file = rest.substr(0, second);
      std::string bundle = second == std::string::npos ? std::string() : rest.substr(second + 1);
      std::string bytes;
      if (!read_file(out / file, bytes)) return std::unexpected(std::format("kitc: wrote no '{}'", file));
      auto m = image::load(std::span(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()),
                           image::LoadOptions{.link = false});
      if (!m) return std::unexpected(std::format("{}: error: module.kimg: {}", bundle, m.error()));
      build.parts.push_back(std::move(*m));
      build.part_kimgs.emplace_back(bytes.begin(), bytes.end());
    } else {
      return std::unexpected(std::format("kitc: bad build plan line '{}'", line));
    }
  }
  return build;
}

std::expected<std::vector<uint8_t>, std::string> bundle_project(const std::string& path,
                                                                std::span<const uint8_t> part_image) {
  TempDir tmp;
  fs::path image_path = tmp.path / "part.kimg";
  fs::path out_path = tmp.path / "out.klib";
  if (!write_file(image_path, {reinterpret_cast<const char*>(part_image.data()), part_image.size()}))
    fatal(std::format("cannot write '{}'", image_path.string()));
  std::vector<std::string> args = {"--project", path, "--bundle", image_path.string(), "-o", out_path.string()};
  if (auto r = run_kitc_renaming(args, {}); !r) return std::unexpected(r.error());
  std::string bytes;
  if (!read_file(out_path, bytes)) return std::unexpected("kitc: wrote no bundle");
  return std::vector<uint8_t>(bytes.begin(), bytes.end());
}

std::vector<SourceFile> test_library_files() {
  std::vector<SourceFile> files;
  for (const fs::path& f : std_test_files()) {
    std::string src;
    if (!read_file(f, src)) fatal(std::format("cannot read '{}'", f.string()));
    files.push_back({std::string("std/test/") + f.filename().string(), std::move(src), std::string(kTestModule)});
  }
  return files;
}

CompileResult compile(std::span<const SourceFile> files, std::span<const ModuleSpec> modules,
                      std::vector<std::string>* tests) {
  auto part = kitc_module_part_bytes(files, modules, "", "std", tests);
  if (!part) return CompileResult{std::nullopt, std::move(part.error())};
  std::vector<std::vector<uint8_t>> parts;
  parts.push_back(std_part_kimg());
  parts.push_back(std::move(*part));
  CompileResult r = link_parts(parts);
  if (!r.ok() && !r.verifier_failed) {
    r.verifier_failed = true;
    r.error_text = "internal compiler error: " + r.error_text;
  }
  return r;
}

std::expected<std::string, std::string> compile_module_ir(std::span<const SourceFile> files,
                                                          std::span<const ModuleSpec> modules,
                                                          std::string_view emit_module) {
  if (auto ok = validate_file_modules(files, modules); !ok) return std::unexpected(ok.error());
  TempDir tmp;
  std::vector<std::string> args;
  std::vector<std::pair<std::string, std::string>> renames;
  fs::path tests_path = tmp.path / "tests.txt";
  append_kitc_inputs(tmp, files, modules, emit_module, {}, nullptr, tests_path, args, renames);

  fs::path out_path = tmp.path / "out.kir";
  args.push_back("-o");
  args.push_back(out_path.string());
  if (auto r = run_kitc_renaming(args, renames); !r) return std::unexpected(r.error());
  std::string ir;
  if (!read_file(out_path, ir)) return std::unexpected("kitc: wrote no output");
  return ir;
}

std::expected<std::vector<uint8_t>, std::string> compile_module(std::span<const SourceFile> files,
                                                                std::span<const ModuleSpec> modules,
                                                                std::string_view emit_module,
                                                                std::vector<std::string>* tests) {
  return kitc_module_part_bytes(files, modules, emit_module, {}, tests);
}

CompileResult link_parts(std::span<const std::vector<uint8_t>> parts) {
  CompileResult result;
  TempDir tmp;
  std::vector<std::string> args;
  args.emplace_back("--link");
  for (std::size_t i = 0; i < parts.size(); ++i) {
    fs::path p = tmp.path / std::format("part{}.kimg", i);
    if (!write_file(p, {reinterpret_cast<const char*>(parts[i].data()), parts[i].size()}))
      fatal(std::format("cannot write '{}'", p.string()));
    args.push_back(p.string());
  }
  fs::path out_path = tmp.path / "out.kimg";
  args.push_back("-o");
  args.push_back(out_path.string());
  if (auto r = run_kitc_renaming(args, {}); !r) {
    result.verifier_failed = r.error().find("invalid program:") != std::string::npos;
    result.error_text = r.error();
    return result;
  }
  std::string bytes;
  if (!read_file(out_path, bytes)) {
    result.error_text = "kitc: wrote no .kimg output";
    return result;
  }
  if (auto v = verify_image(out_path); !v) {
    result.verifier_failed = true;
    result.error_text = v.error();
    return result;
  }
  auto m = image::load(std::span(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()));
  if (!m) {
    result.verifier_failed = true;
    result.error_text = std::format("internal compiler error: {}", m.error());
    return result;
  }
  result.module = std::move(*m);
  return result;
}

CompileResult compile(std::string_view source, std::string_view filename) {
  SourceFile sf{std::string(filename), std::string(source)};
  return compile(std::span<const SourceFile>(&sf, 1));
}

std::expected<std::vector<uint8_t>, std::string> compile_kimg(std::span<const SourceFile> files) {
  TempDir tmp;
  std::vector<std::string> args;
  std::vector<std::pair<std::string, std::string>> renames;
  for (const fs::path& sf : std_files()) {
    args.emplace_back("--std");
    args.push_back(sf.string());
  }
  for (std::size_t i = 0; i < files.size(); ++i) {
    fs::path dir = tmp.path / std::format("src{}", i);
    fs::create_directories(dir);
    fs::path p = dir / fs::path(files[i].filename).filename();
    if (p.filename().empty()) p = dir / "input.kit";
    if (!write_file(p, files[i].source)) fatal(std::format("cannot write '{}'", p.string()));
    args.insert(args.end(), {"--source-root", dir.string(), p.string()});
    renames.emplace_back(p.string(), files[i].filename);
  }
  renames.emplace_back((tmp.path / "").string(), "");
  fs::path kimg_path = tmp.path / "out.kimg";
  args.push_back("--emit-kimg");
  args.push_back(kimg_path.string());
  if (auto r = run_kitc_renaming(args, renames); !r) return std::unexpected(r.error());
  std::string bytes;
  if (!read_file(kimg_path, bytes)) return std::unexpected("kitc: wrote no .kimg output");
  if (auto v = verify_image(kimg_path); !v) return std::unexpected(v.error());
  return std::vector<uint8_t>(bytes.begin(), bytes.end());
}

int dump_kimg(std::span<const std::string> args) {
  std::vector<std::string> full;
  full.reserve(args.size() + 1);
  full.emplace_back("--dump-kimg");
  for (const std::string& a : args) full.push_back(a);
  std::string out;
  std::string err;
  int rc = run_kitc(full, out, err);
  if (!out.empty()) std::print("{}", out);
  if (!err.empty()) std::print(stderr, "{}", err);
  return rc;
}

KitcRunResult run_kitc_compile(const std::vector<std::string>& args) {
  KitcRunResult res;
  res.exit_code = run_kitc(args, res.output, res.output);
  return res;
}

}  // namespace kit
