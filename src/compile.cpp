// .k front end backed by the self-hosted compiler (compiler/*.k, "kitc"):
//
//   sources + bundled std/*.k -> temp dir -> kitc main(args) -> .kir -> parse + verify
//
// Runs kitc inside a cached, JIT-enabled Interpreter whose heap and JIT
// options are isolated from the user's environment (KIT_KITC overrides the
// embedded kitc.kimg module).

#include "compile.h"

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

#include "image/image.h"
#include "ir/parser.h"
#include "ir/verifier.h"
#include "runtime/heap.h"
#include "runtime/object.h"
#include "stdlib_embedded.h"
#include "testlib_embedded.h"
#include "vm/interpreter.h"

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

std::unique_ptr<Module> load_kitc_file(const char* path) {
  std::string bytes;
  if (!read_file(path, bytes)) fatal(std::format("KIT_KITC: cannot read '{}'", path));
  if (fs::path(path).extension() == ".kimg") {
    auto m = image::load(std::span(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()));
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
  Interpreter& interp;
  CaptureGuard(Interpreter& in, std::string* out, std::string* err) : interp(in) {
    interp.capture_output = out;
    interp.capture_stderr = err;
  }
  ~CaptureGuard() {
    interp.capture_output = nullptr;
    interp.capture_stderr = nullptr;
  }
};

// Module is declared before Interpreter so ~Interpreter() runs before ~Module().
struct KitcState {
  std::unique_ptr<Module> module;
  std::unique_ptr<Interpreter> interp;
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

Interpreter& kitc_interp(KitcState& s) {
  if (!s.interp) {
    // Isolate kitc's own VM from user env flags (KIT_GC_STRESS, KIT_JIT=0, KIT_JIT_DUMP).
    HeapOptions heap_options;
    heap_options.initial_size = std::size_t{64} << 20;
    heap_options.stress_from_env = false;
    JitOptions jit_options;
    jit_options.enabled = true;
    auto vm = std::make_unique<Interpreter>(*s.module, heap_options, jit_options);
    if (auto r = vm->init_globals(); !r) fatal(std::format("init_globals failed: {}", r.error()));
    s.interp = std::move(vm);
  }
  return *s.interp;
}

// Runs kitc's main(args); returns its exit code and appends its stderr to err.
int run_kitc(const std::vector<std::string>& args, std::string& err) {
  KitcState& state = kitc_state();
  const Module& kitc = *state.module;
  const Function* fn = kitc.find("main");
  if (!fn || fn->num_params != 1 || fn->regs[0].type.erased() != Type::ref_array(Type::ref_string()).erased()) {
    err += "kitc: module has no main(args: Array<String>)\n";
    return 1;
  }
  Interpreter& interp = kitc_interp(state);
  interp.clear_exit_code();
  std::string out;
  std::expected<Value, std::string> result;
  {
    CaptureGuard capture(interp, &out, &err);
    HandleScope scope(interp.heap());
    ArrayObject* raw =
        interp.heap().alloc_array(interp.types().string_array_mt(), static_cast<uint32_t>(args.size()));
    if (!raw) fatal("out of memory allocating kitc arguments");
    Handle<ArrayObject> arr(interp.heap(), raw);
    for (std::size_t i = 0; i < args.size(); ++i) {
      StringObject* str = interp.heap().alloc_string(interp.types().string_mt(), args[i]);
      if (!str) fatal("out of memory allocating kitc arguments");
      store_ref(arr.get(), arr->data() + 8 * i, str);
    }
    Value v{fn->regs[0].type, reinterpret_cast<uint64_t>(arr.get())};
    result = interp.call("main", std::span(&v, 1));
  }
  if (!result) {
    err += std::format("kitc: runtime error: {}\n", result.error());
    state.interp.reset();
    return 1;
  }
  int rc = interp.exit_code().value_or(0);
  interp.clear_exit_code();
  return rc;
}

}  // namespace

const Module& kitc_module() { return *kitc_state().module; }

CompileResult compile(std::span<const SourceFile> files) { return compile(files, {}); }

namespace {

// Runs kitc on the sources (plus the bundled std) and returns the IR text, or
// the diagnostics. `emit_module`: lower only that module (`--emit-module`);
// `external`: lower everything but that module (`--external`).
std::expected<std::string, std::string> kitc_ir(std::span<const SourceFile> files, std::span<const ModuleSpec> modules,
                                                std::string_view emit_module, std::string_view external = {},
                                                std::vector<std::string>* tests = nullptr) {
  TempDir tmp;
  std::vector<std::string> args;
  // (temp path, name to show in diagnostics), most specific first.
  std::vector<std::pair<std::string, std::string>> renames;

  fs::create_directories(tmp.path / "std");
  for (const EmbeddedStdFile& sf : kStdlibFiles) {
    fs::path p = tmp.path / sf.filename;
    if (!write_file(p, sf.source)) fatal(std::format("cannot write '{}'", p.string()));
    args.push_back("--std");
    args.push_back(p.string());
  }
  auto add_file = [&](std::size_t i) {
    fs::path dir = tmp.path / std::format("src{}", i);
    fs::create_directories(dir);
    fs::path p = dir / fs::path(files[i].filename).filename();
    if (p.filename().empty()) p = dir / "input.k";
    if (!write_file(p, files[i].source)) fatal(std::format("cannot write '{}'", p.string()));
    args.push_back(p.string());
    renames.emplace_back(p.string(), files[i].filename);
  };
  // Files of the implicit module first, then each named module after its
  // `--module NAME --deps A,B` header.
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
  for (const SourceFile& f : files) {
    bool known = f.module.empty();
    for (const ModuleSpec& ms : modules) known = known || ms.name == f.module;
    if (!known)
      return std::unexpected(std::format("error: file '{}' is in module '{}', which is not declared", f.filename, f.module));
  }
  if (!emit_module.empty()) {
    args.push_back("--emit-module");
    args.push_back(std::string(emit_module));
  }
  if (!external.empty()) {
    args.push_back("--external");
    args.push_back(std::string(external));
  }
  fs::path tests_path = tmp.path / "tests.txt";
  if (tests) {
    args.push_back("--list-tests");
    args.push_back(tests_path.string());
  }
  renames.emplace_back((tmp.path / "").string(), "");
  fs::path out_path = tmp.path / "out.kir";
  args.push_back("-o");
  args.push_back(out_path.string());

  std::string err;
  int rc = run_kitc(args, err);
  for (const auto& [from, to] : renames) replace_all(err, from, to);
  while (!err.empty() && err.back() == '\n') err.pop_back();

  std::string ir;
  if (rc != 0 || !read_file(out_path, ir))
    return std::unexpected(err.empty() ? std::format("kitc: failed with exit code {}", rc) : err);
  if (tests) {
    std::string list;
    if (!read_file(tests_path, list)) return std::unexpected("kitc: wrote no test list");
    std::istringstream lines(list);
    for (std::string line; std::getline(lines, line);) tests->push_back(std::move(line));
  }
  return ir;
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

std::vector<SourceFile> test_library_files() {
  std::vector<SourceFile> files;
  for (const EmbeddedStdFile& f : kTestLibFiles)
    files.push_back({std::string(f.filename), std::string(f.source), std::string(kTestModule)});
  return files;
}

CompileResult compile(std::span<const SourceFile> files, std::span<const ModuleSpec> modules,
                      std::vector<std::string>* tests) {
  // The program minus std, linked with the prebuilt std part.
  auto ir = kitc_ir(files, modules, "", "std", tests);
  if (!ir) return CompileResult{std::nullopt, std::move(ir.error())};
  auto part = parse_module(*ir, "<kitc output>", ParseOptions{.resolve = false});
  if (!part) {
    return CompileResult{std::nullopt,
                         std::format("internal compiler error: kitc produced unparsable IR: {}", part.error()), true};
  }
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
  auto ir = kitc_ir(files, modules, emit_module, {}, tests);
  if (!ir) return std::unexpected(std::move(ir.error()));
  auto m = parse_module(*ir, std::format("<kitc output for module {}>", emit_module), ParseOptions{.resolve = false});
  if (!m) return std::unexpected(std::format("internal compiler error: kitc produced unparsable IR: {}", m.error()));
  return std::move(*m);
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

}  // namespace kit
