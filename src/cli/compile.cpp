// .k front end backed by the self-hosted compiler (compiler/sources.txt, "kitc"):
//
//   sources + bundled std/*.k -> temp dir -> kitc main(args) -> .kir -> parse + verify
//
// Runs kitc inside a cached Vm whose heap and JIT
// options are isolated from the user's environment (KIT_KITC overrides the
// embedded kitc.kimg module).

#include "cli/compile.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <print>
#include <sstream>
#include <unistd.h>
#include <utility>
#include <vector>

#include "image/image.h"
#include "ir/parser.h"
#include "ir/string_literal.h"
#include "ir/verifier.h"
#include "runtime/heap.h"
#include "runtime/object.h"
#include "stdlib_embedded.h"
#include "testlib_embedded.h"
#include "vm/vm.h"

extern "C" {
extern const uint8_t kit_embedded_kitc_kimg[];
extern const uint8_t kit_embedded_kitc_kimg_end[];
extern const uint8_t kit_embedded_std_kimg[];
extern const uint8_t kit_embedded_std_kimg_end[];
}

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
  std::println(stderr, "kit: kitc: {}", msg);
  std::exit(2);
}

thread_local bool g_verify_kimg = false;

bool native_kimg_enabled() {
  const char* v = std::getenv("KIT_NATIVE_KIMG");
  return v && std::string_view(v) == "1";
}

bool verify_kimg_enabled() {
  if (g_verify_kimg) return true;
  const char* v = std::getenv("KIT_VERIFY_KIMG");
  return v && std::string_view(v) == "1";
}

uint32_t read_u32_le(std::span<const uint8_t> b, std::size_t at) {
  uint32_t v = 0;
  for (int i = 0; i < 4; ++i) v |= uint32_t{b[at + static_cast<std::size_t>(i)]} << (8 * i);
  return v;
}

uint64_t read_u64_le(std::span<const uint8_t> b, std::size_t at) {
  uint64_t v = 0;
  for (int i = 0; i < 8; ++i) v |= uint64_t{b[at + static_cast<std::size_t>(i)]} << (8 * i);
  return v;
}

std::string section_name_at(std::span<const uint8_t> img, std::size_t at) {
  static constexpr std::string_view kNames[] = {"", "Strings", "Types", "Classes", "Functions",
                                                "Globals", "Code", "Structs", "Modules", "Refs"};
  if (at < image::kHeaderSize || img.size() < image::kHeaderSize) return "header";
  const uint32_t count = read_u32_le(img, 16);
  const std::size_t table_end = image::kHeaderSize + static_cast<std::size_t>(count) * image::kSectionEntrySize;
  if (table_end > img.size() || at < table_end) return "section table";
  for (uint32_t i = 0; i < count; ++i) {
    const std::size_t entry = image::kHeaderSize + static_cast<std::size_t>(i) * image::kSectionEntrySize;
    const uint32_t kind = read_u32_le(img, entry);
    const auto offset = static_cast<std::size_t>(read_u64_le(img, entry + 8));
    const auto size = static_cast<std::size_t>(read_u64_le(img, entry + 16));
    if (at >= offset && at < offset + size)
      return kind < std::size(kNames) ? std::string(kNames[kind]) : std::format("kind {}", kind);
  }
  return "padding";
}

void verify_kimg_bytes(std::string_view kit_bytes_str, const Module& native_mod, image::SaveOptions opts,
                       std::string_view label) {
  std::span<const uint8_t> kit_bytes(reinterpret_cast<const uint8_t*>(kit_bytes_str.data()), kit_bytes_str.size());
  std::vector<uint8_t> native = image::save(native_mod, opts);
  if (kit_bytes.size() == native.size() &&
      (native.empty() || std::memcmp(kit_bytes.data(), native.data(), native.size()) == 0)) {
    return;
  }
  const std::size_t limit = std::min(kit_bytes.size(), native.size());
  // Skip the header checksum field first so a body mismatch names its section.
  std::size_t at = 0;
  while (at < limit) {
    if (at >= image::kChecksumOffset && at < image::kChecksumOffset + 8) {
      ++at;
      continue;
    }
    if (kit_bytes[at] != native[at]) break;
    ++at;
  }
  if (at == limit && kit_bytes.size() == native.size()) {
    at = image::kChecksumOffset;
    while (at < image::kChecksumOffset + 8 && kit_bytes[at] == native[at]) ++at;
  }
  const std::string sec = at < native.size() ? section_name_at(native, at) : std::string("end");
  fatal(std::format("KIT_VERIFY_KIMG mismatch ({}): first diff at byte {} ({}: kit {}, native {}), kit {} bytes, native {} bytes",
                    label, at, sec, at < kit_bytes.size() ? std::to_string(kit_bytes[at]) : "end",
                    at < native.size() ? std::to_string(native[at]) : "end", kit_bytes.size(), native.size()));
}

std::unique_ptr<Module> load_kitc_file(const char* path) {
  std::string bytes;
  if (!read_file(path, bytes)) fatal(std::format("KIT_KITC: cannot read '{}'", path));
  if (fs::path(path).extension() == ".kimg") {
    auto m = image::load_verified(std::span(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()));
    if (!m) fatal(std::format("{}: {}", path, m.error()));
    return std::make_unique<Module>(std::move(*m));
  }
  auto m = parse_module(bytes, path);
  if (!m) fatal(m.error());
  if (auto errors = verify(*m); !errors.empty()) fatal(std::format("{}: verify error: {}", path, errors[0]));
  return std::make_unique<Module>(std::move(*m));
}

std::unique_ptr<Module> load_embedded_kitc() {
  auto size = static_cast<std::size_t>(kit_embedded_kitc_kimg_end - kit_embedded_kitc_kimg);
  auto m = image::load(std::span(kit_embedded_kitc_kimg, size));
  if (!m) fatal(std::format("embedded kitc image corrupt: {}", m.error()));
  return std::make_unique<Module>(std::move(*m));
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

// Module is declared before Vm so ~Vm() runs before ~Module().
struct KitcState {
  std::unique_ptr<Module> module;
  std::unique_ptr<Vm> vm;
};

KitcState& kitc_state() {
  static KitcState state = [] {
    KitcState s;
    const char* path = std::getenv("KIT_KITC");
    s.module = (path && *path) ? load_kitc_file(path) : load_embedded_kitc();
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
    jit_options.log = false;  // KIT_LOG is for the user's program
    auto vm = std::make_unique<Vm>(*s.module, heap_options, std::move(jit_options));
    if (auto r = vm->init_globals(); !r) fatal(std::format("init_globals failed: {}", r.error()));
    s.vm = std::move(vm);
  }
  return *s.vm;
}

// Runs kitc's main(args); returns its exit code and writes stdout/stderr.
int run_kitc(const std::vector<std::string>& args, std::string& out, std::string& err) {
  KitcState& state = kitc_state();
  const Module& kitc = *state.module;
  const Function* fn = kitc.find("main");
  if (!fn || fn->num_params != 1 || fn->regs[0].type.non_null() != Type::ref_array(Type::ref_string())) {
    err += "kitc: module has no main(args: Array<String>)\n";
    return 1;
  }
  Vm& vm = kitc_vm(state);
  vm.clear_exit_code();
  std::expected<Value, std::string> result;
  {
    CaptureGuard capture(vm, &out, &err);
    HandleScope scope(vm.heap());
    ArrayObject* raw =
        vm.heap().alloc_array(vm.types().string_array_mt(), static_cast<uint32_t>(args.size()));
    if (!raw) fatal("out of memory allocating kitc arguments");
    Handle<ArrayObject> arr(vm.heap(), raw);
    for (std::size_t i = 0; i < args.size(); ++i) {
      StringObject* str = vm.heap().alloc_string(vm.types().string_mt(), args[i]);
      if (!str) fatal("out of memory allocating kitc arguments");
      vm.heap().store_ref(arr.get(), arr->data() + 8 * i, str);
    }
    Value v{fn->regs[0].type, reinterpret_cast<uint64_t>(arr.get())};
    result = vm.call("main", std::span(&v, 1));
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

}  // namespace

const Module& kitc_module() { return *kitc_state().module; }

CompileResult compile(std::span<const SourceFile> files) { return compile(files, {}); }

namespace {

void write_embedded(const TempDir& tmp, const EmbeddedStdFile& file, std::string_view flag,
                    std::vector<std::string>& args) {
  fs::path p = tmp.path / file.filename;
  fs::create_directories(p.parent_path());
  if (!write_file(p, file.source)) fatal(std::format("cannot write '{}'", p.string()));
  args.emplace_back(flag);
  args.push_back(p.string());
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

// Appends bundled std, `--module`, `--emit-module`, `--external`, `--list-tests` args.
void append_kitc_inputs(const TempDir& tmp, std::span<const SourceFile> files, std::span<const ModuleSpec> modules,
                        std::string_view emit_module, std::string_view external, std::vector<std::string>* tests,
                        const fs::path& tests_path, std::vector<std::string>& args,
                        std::vector<std::pair<std::string, std::string>>& renames) {
  for (const EmbeddedStdFile& sf : kStdlibFiles) write_embedded(tmp, sf, "--std", args);
  auto add_file = [&](std::size_t i) {
    fs::path dir = tmp.path / std::format("src{}", i);
    fs::create_directories(dir);
    fs::path p = dir / fs::path(files[i].filename).filename();
    if (p.filename().empty()) p = dir / "input.k";
    if (!write_file(p, files[i].source)) fatal(std::format("cannot write '{}'", p.string()));
    args.push_back(p.string());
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
      return std::unexpected(std::format("error: file '{}' is in module '{}', which is not declared", f.filename, f.module));
  }
  return {};
}

// Runs kitc on the sources (plus the bundled std) and returns the IR text, or
// the diagnostics.
std::expected<std::string, std::string> kitc_ir(std::span<const SourceFile> files, std::span<const ModuleSpec> modules,
                                                std::string_view emit_module, std::string_view external = {},
                                                std::vector<std::string>* tests = nullptr) {
  if (auto ok = validate_file_modules(files, modules); !ok) return std::unexpected(ok.error());
  TempDir tmp;
  std::vector<std::string> args;
  std::vector<std::pair<std::string, std::string>> renames;
  fs::path tests_path = tmp.path / "tests.txt";
  append_kitc_inputs(tmp, files, modules, emit_module, external, tests, tests_path, args, renames);

  fs::path out_path = tmp.path / "out.kir";
  args.push_back("-o");
  args.push_back(out_path.string());
  const bool verify_kimg = verify_kimg_enabled();
  const bool is_part = !emit_module.empty() || !external.empty();
  fs::path kimg_path = tmp.path / "out.kimg";
  if (verify_kimg) {
    args.push_back("--emit-kimg");
    args.push_back(kimg_path.string());
    if (is_part) args.push_back("--part");
  }

  if (auto r = run_kitc_renaming(args, renames); !r) return std::unexpected(r.error());
  std::string ir;
  if (!read_file(out_path, ir)) return std::unexpected("kitc: wrote no output");
  if (verify_kimg) {
    std::string kimg_bytes;
    if (!read_file(kimg_path, kimg_bytes)) fatal("KIT_VERIFY_KIMG: kitc wrote no .kimg");
    auto parsed = parse_module(ir, "<kitc output>", ParseOptions{.resolve = !is_part});
    if (!parsed) fatal(std::format("KIT_VERIFY_KIMG: unparsable IR: {}", parsed.error()));
    verify_kimg_bytes(kimg_bytes, *parsed, image::SaveOptions{.part = is_part},
                      is_part ? (emit_module.empty() ? "part" : emit_module) : "whole");
  }
  if (tests) {
    std::string list;
    if (!read_file(tests_path, list)) return std::unexpected("kitc: wrote no test list");
    std::istringstream lines(list);
    for (std::string line; std::getline(lines, line);) tests->push_back(std::move(line));
  }
  return ir;
}

// Runs kitc to emit a binary `.kimg` part directly (skipping `.kir` text),
// loading it via `image::load` unless KIT_NATIVE_KIMG=1 or KIT_VERIFY_KIMG=1.
std::expected<Module, std::string> kitc_module_part(std::span<const SourceFile> files,
                                                    std::span<const ModuleSpec> modules,
                                                    std::string_view emit_module, std::string_view external = {},
                                                    std::vector<std::string>* tests = nullptr) {
  if (native_kimg_enabled() || verify_kimg_enabled()) {
    auto ir = kitc_ir(files, modules, emit_module, external, tests);
    if (!ir) return std::unexpected(std::move(ir.error()));
    auto m = parse_module(*ir, "<kitc output>", ParseOptions{.resolve = false});
    if (!m) return std::unexpected(std::format("internal compiler error: kitc produced unparsable IR: {}", m.error()));
    return std::move(*m);
  }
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
  auto m = image::load(std::span(reinterpret_cast<const uint8_t*>(kimg_bytes.data()), kimg_bytes.size()),
                       image::LoadOptions{.link = false});
  if (!m) return std::unexpected(std::format("internal compiler error: kitc produced corrupt image: {}", m.error()));
  return std::move(*m);
}

// std as a module part (unlinked): the embedded image built with the embedded
// kitc, or, with KIT_KITC, compiled once by that kitc so the two always match.
const Module& std_part() {
  static const Module part = [] {
    const char* path = std::getenv("KIT_KITC");
    if (path && *path) {
      auto ir = kitc_ir({}, {}, "std");
      if (!ir) fatal(std::format("compiling std failed: {}", ir.error()));
      auto m = parse_module(*ir, "<std>", ParseOptions{.resolve = false});
      if (!m) fatal(std::format("kitc produced unparsable IR for std: {}", m.error()));
      return std::move(*m);
    }
    auto size = static_cast<std::size_t>(kit_embedded_std_kimg_end - kit_embedded_std_kimg);
    auto m = image::load(std::span(kit_embedded_std_kimg, size), image::LoadOptions{.link = false});
    if (!m) fatal(std::format("embedded std image corrupt: {}", m.error()));
    return std::move(*m);
  }();
  return part;
}

}  // namespace

const Module& std_module_part() { return std_part(); }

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
  for (const EmbeddedStdFile& f : kStdlibFiles) write_embedded(tmp, f, "--std", args);
  if (with_tests)
    for (const EmbeddedStdFile& f : kTestLibFiles) write_embedded(tmp, f, "--test-lib", args);
  args.insert(args.end(), {"--project", path, "--out-dir", out.string()});
  const bool verify_kimg = verify_kimg_enabled();
  const bool use_kit_kimg = !native_kimg_enabled();
  if (verify_kimg || !use_kit_kimg) args.push_back("--emit-kir");
  if (verify_kimg && use_kit_kimg) args.push_back("--emit-part-kimg");
  const std::pair<std::string, std::string> rename{(tmp.path / "").string(), ""};
  if (auto r = run_kitc_renaming(args, std::span(&rename, 1)); !r) return std::unexpected(r.error());

  // The plan kitc wrote (compiler/entry/ProjectBuild.k).
  std::string plan;
  if (!read_file(out / "plan.txt", plan)) return std::unexpected("kitc: wrote no build plan");
  ProjectBuild build;
  build.parts.push_back(std_part());
  build.part_kimgs.emplace_back();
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
    } else if (what == "part") {
      std::string ir;
      if (!read_file(out / rest, ir)) return std::unexpected(std::format("kitc: wrote no '{}'", rest));
      auto m = parse_module(ir, "<kitc output>", ParseOptions{.resolve = false});
      if (!m) return std::unexpected(std::format("internal compiler error: kitc produced unparsable IR: {}", m.error()));
      std::vector<uint8_t> kimg_vec;
      if (verify_kimg || use_kit_kimg) {
        fs::path kimg_path = out / rest;
        kimg_path.replace_extension(".kimg");
        std::string kimg_bytes;
        if (!read_file(kimg_path, kimg_bytes)) fatal(std::format("kitc wrote no '{}'", kimg_path.string()));
        if (verify_kimg) verify_kimg_bytes(kimg_bytes, *m, image::SaveOptions{.part = true}, rest);
        if (use_kit_kimg) kimg_vec.assign(kimg_bytes.begin(), kimg_bytes.end());
      }
      build.parts.push_back(std::move(*m));
      build.part_kimgs.push_back(std::move(kimg_vec));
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
  for (const EmbeddedStdFile& f : kTestLibFiles)
    files.push_back({std::string(f.filename), std::string(f.source), std::string(kTestModule)});
  return files;
}

CompileResult compile(std::span<const SourceFile> files, std::span<const ModuleSpec> modules,
                      std::vector<std::string>* tests) {
  // The program minus std, linked with the prebuilt std part.
  auto part = kitc_module_part(files, modules, "", "std", tests);
  if (!part) return CompileResult{std::nullopt, std::move(part.error())};
  std::vector<Module> parts;
  parts.push_back(std_part());
  parts.push_back(std::move(*part));
  CompileResult r = link_parts(std::move(parts));
  if (!r.ok() && !r.verifier_failed) {
    // kitc checked the whole program, so a link error is a compiler bug.
    r.verifier_failed = true;
    r.error_text = "internal compiler error: " + r.error_text;
  }
  return r;
}

std::expected<std::string, std::string> compile_module_ir(std::span<const SourceFile> files,
                                                          std::span<const ModuleSpec> modules,
                                                          std::string_view emit_module) {
  return kitc_ir(files, modules, emit_module);
}

std::expected<Module, std::string> compile_module(std::span<const SourceFile> files,
                                                  std::span<const ModuleSpec> modules, std::string_view emit_module, std::vector<std::string>* tests) {
  return kitc_module_part(files, modules, emit_module, {}, tests);
}

CompileResult link_parts(std::vector<Module> parts) {
  CompileResult result;
  auto m = link_modules(std::move(parts));
  if (!m) {
    result.error_text = "error: link: " + m.error();
    return result;
  }
  if (auto errors = verify(*m); !errors.empty()) {
    // Parts compiled together are consistent; a bundle built against another
    // version of a dependency may not be.
    result.verifier_failed = true;
    for (const auto& e : errors) {
      if (!result.error_text.empty()) result.error_text += '\n';
      result.error_text += std::format("error: link: invalid program: {}", e);
    }
    return result;
  }
  result.module = std::move(*m);
  return result;
}

CompileResult link_ir(std::span<const std::string> parts) {
  std::vector<Module> modules;
  for (std::size_t i = 0; i < parts.size(); ++i) {
    auto m = parse_module(parts[i], std::format("<part {}>", i), ParseOptions{.resolve = false});
    if (!m) return CompileResult{std::nullopt, std::format("error: link: {}", m.error()), true};
    modules.push_back(std::move(*m));
  }
  return link_parts(std::move(modules));
}

CompileResult compile(std::string_view source, std::string_view filename) {
  SourceFile sf{std::string(filename), std::string(source)};
  return compile(std::span<const SourceFile>(&sf, 1));
}

std::expected<std::vector<uint8_t>, std::string> compile_kimg(std::span<const SourceFile> files) {
  if (native_kimg_enabled()) {
    auto r = compile(files);
    if (!r.ok()) return std::unexpected(std::move(r.error_text));
    return image::save(*r.module);
  }
  TempDir tmp;
  std::vector<std::string> args;
  std::vector<std::pair<std::string, std::string>> renames;
  for (const EmbeddedStdFile& sf : kStdlibFiles) write_embedded(tmp, sf, "--std", args);
  for (std::size_t i = 0; i < files.size(); ++i) {
    fs::path dir = tmp.path / std::format("src{}", i);
    fs::create_directories(dir);
    fs::path p = dir / fs::path(files[i].filename).filename();
    if (p.filename().empty()) p = dir / "input.k";
    if (!write_file(p, files[i].source)) fatal(std::format("cannot write '{}'", p.string()));
    args.push_back(p.string());
    renames.emplace_back(p.string(), files[i].filename);
  }
  renames.emplace_back((tmp.path / "").string(), "");
  fs::path kimg_path = tmp.path / "out.kimg";
  args.push_back("--emit-kimg");
  args.push_back(kimg_path.string());
  fs::path kir_path = tmp.path / "out.kir";
  const bool verify_kimg = verify_kimg_enabled();
  if (verify_kimg) {
    args.push_back("-o");
    args.push_back(kir_path.string());
  }
  if (auto r = run_kitc_renaming(args, renames); !r) return std::unexpected(r.error());
  std::string bytes;
  if (!read_file(kimg_path, bytes)) return std::unexpected("kitc: wrote no .kimg output");
  std::vector<uint8_t> out(bytes.begin(), bytes.end());
  if (verify_kimg) {
    std::string ir;
    if (!read_file(kir_path, ir)) fatal("KIT_VERIFY_KIMG: kitc wrote no .kir");
    auto parsed = parse_module(ir, "<kitc output>");
    if (!parsed) fatal(std::format("KIT_VERIFY_KIMG: unparsable IR: {}", parsed.error()));
    verify_kimg_bytes(bytes, *parsed, image::SaveOptions{.part = false}, "whole");
  }
  auto verified = image::load_verified(out);
  if (!verified) return std::unexpected(std::format("internal compiler error: {}", verified.error()));
  return out;
}

ScopedVerifyKimg::ScopedVerifyKimg(bool enable) : prev(g_verify_kimg) { g_verify_kimg = enable; }
ScopedVerifyKimg::~ScopedVerifyKimg() { g_verify_kimg = prev; }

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

}  // namespace kit
