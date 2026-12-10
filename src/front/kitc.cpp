// Alternative .k front end: the self-hosted compiler (compiler/*.k, "kitc").
//
// When the environment variable KIT_KITC names a kitc module (.kimg image or
// .kir text, e.g. build/kitc.kimg), front::compile() runs that module in the
// interpreter instead of the C++ front end:
//
//   sources + bundled std/*.k -> temp dir -> kitc main(args) -> .kir -> parse + verify
//
// This exists to check that kitc matches the C++ front end (run the test suite
// with KIT_KITC set) until the C++ front end is removed.

#include "front/kitc.h"

#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <print>
#include <sstream>
#include <unistd.h>

#include "image/image.h"
#include "ir/parser.h"
#include "ir/verifier.h"
#include "runtime/heap.h"
#include "runtime/object.h"
#include "stdlib_embedded.h"
#include "vm/interpreter.h"

namespace fs = std::filesystem;

namespace kit::front {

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
  for (std::size_t pos = 0; (pos = s.find(from, pos)) != std::string::npos; pos += to.size())
    s.replace(pos, from.size(), to);
}

[[noreturn]] void fatal(std::string_view msg) {
  std::println(stderr, "kit: KIT_KITC: {}", msg);
  std::exit(2);
}

std::unique_ptr<Module> load_kitc(const char* path) {
  std::string bytes;
  if (!read_file(path, bytes)) fatal(std::format("cannot read '{}'", path));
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
};

// Runs kitc's main(args); returns its exit code and appends its stderr to err.
int run_kitc(const Module& kitc, const std::vector<std::string>& args, std::string& err) {
  // The compiler's own heap is not under test: ignore KIT_GC_STRESS, and start
  // big enough that compiling a small program does not collect at all.
  HeapOptions heap_options;
  heap_options.initial_size = std::size_t{64} << 20;
  heap_options.stress_from_env = false;
  Interpreter interp(kitc, heap_options);
  std::string out;
  interp.capture_output = &out;
  interp.capture_stderr = &err;
  if (auto r = interp.init_globals(); !r) {
    err += std::format("kitc: runtime error: {}\n", r.error());
    return 1;
  }
  const Function* fn = kitc.find("main");
  if (!fn || fn->num_params != 1 || fn->regs[0].type.erased() != Type::ref_array(Type::ref_string()).erased()) {
    err += "kitc: module has no main(args: Array<String>)\n";
    return 1;
  }
  std::expected<Value, std::string> result;
  {
    HandleScope scope(interp.heap());
    ArrayObject* raw = interp.heap().alloc_array(interp.types().string_array_mt(), static_cast<uint32_t>(args.size()));
    if (!raw) fatal("out of memory allocating kitc arguments");
    Handle<ArrayObject> arr(interp.heap(), raw);
    for (std::size_t i = 0; i < args.size(); ++i) {
      StringObject* s = interp.heap().alloc_string(interp.types().string_mt(), args[i]);
      if (!s) fatal("out of memory allocating kitc arguments");
      store_ref(arr.get(), arr->data() + 8 * i, s);
    }
    Value v{fn->regs[0].type, reinterpret_cast<uint64_t>(arr.get())};
    result = interp.call("main", std::span(&v, 1));
  }
  if (!result) {
    err += std::format("kitc: runtime error: {}\n", result.error());
    return 1;
  }
  return interp.exit_code().value_or(0);
}

}  // namespace

const Module* kitc_module() {
  static std::unique_ptr<Module> module = [] {
    const char* path = std::getenv("KIT_KITC");
    return path && *path ? load_kitc(path) : nullptr;
  }();
  return module.get();
}

CompileResult compile_with_kitc(const Module& kitc, std::span<const SourceFile> files) {
  CompileResult result;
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
  fs::path out_path = tmp.path / "out.kir";
  args.push_back("-o");
  args.push_back(out_path.string());

  std::string err;
  int rc = run_kitc(kitc, args, err);
  for (const auto& [from, to] : renames) replace_all(err, from, to);
  while (!err.empty() && err.back() == '\n') err.pop_back();

  std::string ir;
  if (rc != 0 || !read_file(out_path, ir)) {
    result.error_text = err.empty() ? std::format("kitc: failed with exit code {}", rc) : err;
    return result;
  }
  auto m = parse_module(ir, "<kitc output>");
  if (!m) {
    result.verifier_failed = true;
    result.error_text = std::format("internal compiler error: kitc produced unparsable IR: {}", m.error());
    return result;
  }
  if (auto errors = verify(*m); !errors.empty()) {
    result.verifier_failed = true;
    for (const auto& e : errors) {
      if (!result.error_text.empty()) result.error_text += '\n';
      result.error_text += std::format("error: internal compiler error: invalid IR: {}", e);
    }
    return result;
  }
  result.module = std::move(*m);
  return result;
}

}  // namespace kit::front
