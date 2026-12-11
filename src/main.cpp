// kit command line driver.
//
//   kit run   <file.kir> [--entry NAME] [GC options] [args...]   run a function (default: main)
//   kit test  [<file.k...>|project] [--filter TEXT]  run the @Test functions
//   kit check <file.kir>...                         parse + verify
//   kit fmt   <file.kir>                            print normalized IR to stdout
//   kit ir    <file.k>                              print the IR lowered from a .k file
//   kit build <file> -o OUT [--image-only]          self-contained executable (or a .kimg image)
//
// Files ending in `.k` are compiled by the front end (src/front), files ending in `.kimg` are
// binary module images (src/image); others are read as IR.
//
// If this binary carries an appended module image (built by `kit build`), it runs that image's
// `main` instead of acting as the CLI; see run_embedded().

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <print>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#ifndef KIT_BOOT
#include "project.h"
#include "compile.h"
#endif
#include "image/exe.h"
#include "image/image.h"
#include "ir/parser.h"
#include "ir/printer.h"
#include "ir/string_literal.h"
#include "ir/verifier.h"
#include "vm/interpreter.h"

namespace {

constexpr std::string_view kUsage =
    "usage:\n"
    "  kit run   <file...> [--entry NAME] [GC options] [--] [args...]   run a function (default: main)\n"
    "            GC options: --gc-stress (collect at every allocation; also KIT_GC_STRESS=1),\n"
    "            --gc-stats (print GC statistics to stderr), --heap-size BYTES, --max-heap BYTES\n"
    "            --jit / --no-jit: use the baseline JIT or not (default: KIT_JIT=0|1, on;\n"
    "            KIT_JIT_THRESHOLD=N compiles a function after N interpreted calls,\n"
    "            KIT_JIT_OSR_THRESHOLD=N on-stack compiles loop headers after N jumps, KIT_JIT_DUMP=fn|*)\n"
    "  kit test  [<file.k...>|project] [--filter TEXT] [--jit|--no-jit] [--gc-stress]\n"
    "            run the @Test functions of .k files or of a project (default: .)\n"
    "  kit check [--module] <file>...                  parse and verify\n"
    "  kit fmt   <file.kir|file.kimg>                  print normalized IR\n"
    "  kit ir    <file.k>...                           print the IR lowered from .k source(s)\n"
    "  kit build <file...> -o OUT                      build a self-contained executable OUT\n"
    "            --image-only: write just the module image (run it with `kit run OUT.kimg`)\n"
    "            a library project (kind = \"library\") builds a .klib bundle OUT instead\n"
    "            --part: save one .kir module part (names other parts define) as a part image\n"
    "multiple .k files are compiled together into one module; .kimg files are module images;\n"
    "multiple .kir / .kimg files are module parts, linked into one program;\n"
    "a directory with a kit.toml (or the kit.toml itself) is a project, compiled with its\n"
    "path dependencies, which may name .klib bundles (`run`/`check --with-tests` also compile its\n"
    "test directories into it);\n"
    "others are read as .kir\n";

bool read_file(const std::string& path, std::string& out) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return false;
  std::ostringstream ss;
  ss << f.rdbuf();
  out = ss.str();
  return true;
}

// Reads, parses and (optionally) verifies a file; prints diagnostics.
std::optional<kit::Module> load(const std::string& path, bool verify) {
  std::string src;
  if (!read_file(path, src)) {
    std::println(stderr, "kit: cannot read '{}'", path);
    return std::nullopt;
  }
  if (path.ends_with(".k")) {
#ifdef KIT_BOOT
    std::println(stderr, "kit_boot: .k sources are not supported in bootstrap mode");
    return std::nullopt;
#else
    auto r = kit::compile(src, path);  // always verified
    if (!r.ok()) {
      std::println(stderr, "{}", r.error_text);
      return std::nullopt;
    }
    return std::move(*r.module);
#endif
  }
  if (path.ends_with(".kimg")) {
    // Binary module image (`kit build --image-only`); load() always verifies.
    auto m = kit::image::load(std::span(reinterpret_cast<const uint8_t*>(src.data()), src.size()));
    if (!m) {
      std::println(stderr, "{}: {}", path, m.error());
      return std::nullopt;
    }
    return std::move(*m);
  }
  auto m = kit::parse_module(src, path);
  if (!m) {
    std::println(stderr, "{}", m.error());
    return std::nullopt;
  }
  if (verify) {
    auto errors = kit::verify(*m);
    if (!errors.empty()) {
      for (const auto& e : errors) std::println(stderr, "{}: verify error: {}", path, e);
      return std::nullopt;
    }
  }
  return std::move(*m);
}

bool is_part_file(std::string_view p) { return p.ends_with(".kir") || p.ends_with(".kimg"); }

// Reads a module part for linking: a .kir file (names left unresolved) or a
// .kimg image (a part, or a complete program).
std::optional<kit::Module> load_part(const std::string& path) {
  std::string src;
  if (!read_file(path, src)) {
    std::println(stderr, "kit: cannot read '{}'", path);
    return std::nullopt;
  }
  if (path.ends_with(".kimg")) {
    auto m = kit::image::load(std::span(reinterpret_cast<const uint8_t*>(src.data()), src.size()),
                              kit::image::LoadOptions{.link = false});
    if (!m) {
      std::println(stderr, "{}: {}", path, m.error());
      return std::nullopt;
    }
    return std::move(*m);
  }
  auto m = kit::parse_module(src, path, kit::ParseOptions{.resolve = false});
  if (!m) {
    std::println(stderr, "{}", m.error());
    return std::nullopt;
  }
  return std::move(*m);
}

// Links several .kir / .kimg module parts into one program (always verified).
std::optional<kit::Module> link_files(std::span<const std::string> paths) {
  std::vector<kit::Module> parts;
  for (const std::string& p : paths) {
    auto m = load_part(p);
    if (!m) return std::nullopt;
    parts.push_back(std::move(*m));
  }
  auto m = kit::link_modules(std::move(parts));
  if (!m) {
    std::println(stderr, "kit: link: {}", m.error());
    return std::nullopt;
  }
  if (auto errors = kit::verify(*m); !errors.empty()) {
    for (const auto& e : errors) std::println(stderr, "kit: link: invalid program: {}", e);
    return std::nullopt;
  }
  return std::move(*m);
}

// Reads and compiles multiple .k files together as one module.
std::optional<kit::Module> load_k_files(std::span<const std::string> paths) {
#ifdef KIT_BOOT
  (void)paths;
  std::println(stderr, "kit_boot: .k sources are not supported in bootstrap mode");
  return std::nullopt;
#else
  std::vector<kit::SourceFile> sources;
  sources.reserve(paths.size());
  for (const std::string& p : paths) {
    std::string src;
    if (!read_file(p, src)) {
      std::println(stderr, "kit: cannot read '{}'", p);
      return std::nullopt;
    }
    sources.push_back({p, std::move(src)});
  }
  auto r = kit::compile(sources);  // always verified
  if (!r.ok()) {
    std::println(stderr, "{}", r.error_text);
    return std::nullopt;
  }
  return std::move(*r.module);
#endif
}

#ifndef KIT_BOOT
// Compiles a kit.toml project (a directory or its kit.toml) with its dependencies.
bool g_with_tests = false;  // --with-tests: compile the root module's tests into it

// Separate compilation: std, then each module (dependencies first) is lowered
// on its own (its dependencies' sources are only checked); a module read from
// a bundle brings its precompiled part. Returns the parts, the root's last.
std::optional<std::vector<kit::Module>> project_parts(const kit::Project& p,
                                                      std::vector<std::string>* tests = nullptr) {
  std::vector<kit::Module> parts;
  parts.push_back(kit::std_module_part());
  for (std::size_t mi = 0; mi < p.specs.size(); ++mi) {
    const kit::ModuleSpec& spec = p.specs[mi];
    if (p.modules[mi].from_bundle) {
      parts.push_back(*p.modules[mi].prebuilt);
      continue;
    }
    // The module and everything it depends on, transitively.
    std::set<std::string> needed = {spec.name};
    for (bool grew = true; grew;) {
      grew = false;
      for (const kit::ModuleSpec& s : p.specs)
        if (needed.contains(s.name))
          for (const std::string& d : s.deps) grew |= needed.insert(d).second;
    }
    std::vector<kit::SourceFile> files;
    std::vector<kit::ModuleSpec> specs;
    for (const kit::ModuleSpec& s : p.specs)
      if (needed.contains(s.name)) specs.push_back(s);
    for (const kit::SourceFile& f : p.files)
      if (needed.contains(f.module)) files.push_back(f);
    // Only the root module's tests are listed.
    auto ir = kit::compile_module(files, specs, spec.name, mi + 1 == p.specs.size() ? tests : nullptr);
    if (!ir) {
      std::println(stderr, "{}", ir.error());
      return std::nullopt;
    }
    parts.push_back(std::move(*ir));
  }
  return parts;
}

std::optional<kit::Module> link_program(std::vector<kit::Module> parts) {
  auto r = kit::link_parts(std::move(parts));  // always verified
  if (!r.ok()) {
    std::println(stderr, "{}", r.error_text);
    return std::nullopt;
  }
  return std::move(*r.module);
}

std::optional<kit::Module> load_project_module(const std::string& path, std::vector<std::string>* tests = nullptr) {
  auto p = kit::load_project(path, g_with_tests);
  if (!p) {
    std::println(stderr, "{}", p.error());
    return std::nullopt;
  }
  auto parts = project_parts(*p, tests);
  if (!parts) return std::nullopt;
  return link_program(std::move(*parts));
}

// `kit build` of a library project: checks that the module links with its
// dependencies, then writes its bundle.
int build_bundle(const std::string& path, const std::string& out) {
  auto p = kit::load_project(path, false);
  if (!p) {
    std::println(stderr, "{}", p.error());
    return 1;
  }
  auto parts = project_parts(*p);
  if (!parts || !link_program(*parts)) return 1;
  std::vector<uint8_t> bytes = kit::write_bundle(*p, parts->back());
  if (auto w = kit::image::write_file_atomic(out, bytes, 0644); !w) {
    std::println(stderr, "kit: {}", w.error());
    return 1;
  }
  return 0;
}
#endif

std::optional<kit::Module> load_inputs(std::span<const std::string> paths, bool verify) {
#ifndef KIT_BOOT
  if (paths.size() == 1 && kit::is_project_path(paths[0])) return load_project_module(paths[0]);
#endif
  if (paths.size() == 1) return load(paths[0], verify);
  std::size_t sources = std::ranges::count_if(paths, [](const std::string& p) { return p.ends_with(".k"); });
  if (sources == 0) return link_files(paths);
  if (sources != paths.size()) {
    std::println(stderr, "kit: multiple inputs must be all .k sources or all .kir / .kimg module parts");
    return std::nullopt;
  }
  return load_k_files(paths);
}

int run_module(const kit::Module& m, const std::string& entry, const std::vector<std::string>& fn_args,
               kit::HeapOptions heap_options, bool gc_stats, std::string_view prog,
               kit::JitOptions jit_options = kit::JitOptions::from_env());

int cmd_run(const std::vector<std::string>& args) {
  std::vector<std::string> files;
  std::string entry;  // default: the module's entry function
  std::vector<std::string> fn_args;
  kit::HeapOptions heap_options;
  kit::JitOptions jit_options = kit::JitOptions::from_env();
  bool gc_stats = false;
  bool taking_args = false;
  for (std::size_t i = 0; i < args.size(); ++i) {
    if (taking_args) {
      fn_args.push_back(args[i]);
      continue;
    }
    if (args[i] == "--") {
      taking_args = true;
    } else if (args[i] == "--entry" && i + 1 < args.size()) {
      entry = args[++i];
#ifndef KIT_BOOT
    } else if (args[i] == "--with-tests" && files.empty()) {
      g_with_tests = true;
#endif
    } else if (args[i] == "--gc-stress") {
      heap_options.stress = true;
    } else if (args[i] == "--gc-stats") {
      gc_stats = true;
    } else if (args[i] == "--jit" || args[i] == "--no-jit") {
      jit_options.enabled = args[i] == "--jit";
    } else if ((args[i] == "--heap-size" || args[i] == "--max-heap") && i + 1 < args.size()) {
      std::size_t& target = args[i] == "--heap-size" ? heap_options.initial_size : heap_options.max_size;
      try {
        target = std::stoull(args[++i]);
      } catch (const std::exception&) {
        std::println(stderr, "kit: {} expects a number of bytes", args[i - 1]);
        return 2;
      }
    } else if (files.empty()) {
      files.push_back(args[i]);
    } else if ((files[0].ends_with(".k") && args[i].ends_with(".k")) ||
               (is_part_file(files[0]) && is_part_file(args[i]))) {
      files.push_back(args[i]);
    } else {
      taking_args = true;
      fn_args.push_back(args[i]);
    }
  }
  if (files.empty()) {
    std::print(stderr, "{}", kUsage);
    return 2;
  }
  auto m = load_inputs(files, true);
  if (!m) return 1;
  std::string resolved = m->resolve_entry(entry.empty() ? m->entry_name() : std::string_view(entry));
  if (resolved.empty()) {
    std::println(stderr, "kit: no function '{}' in {}", entry.empty() ? m->entry_name() : entry, files[0]);
    return 1;
  }
  return run_module(*m, resolved, fn_args, heap_options, gc_stats, "kit", std::move(jit_options));
}

// Calls `entry` with the command-line arguments `fn_args` (converted to the
// parameter types), prints a non-void result and returns the exit code.
// Shared by `kit run` and executables built by `kit build`. `prog` prefixes
// error messages.
int run_module(const kit::Module& m, const std::string& entry, const std::vector<std::string>& fn_args,
               kit::HeapOptions heap_options, bool gc_stats, std::string_view prog, kit::JitOptions jit_options) {
  const kit::Function* fn = m.find(entry);
  kit::Interpreter interp(m, heap_options, std::move(jit_options));
  std::vector<kit::Value> values;
  bool takes_argv = fn->num_params == 1 && fn->regs[0].type.erased() == kit::Type::ref_array(kit::Type::ref_string()).erased();
  std::expected<kit::Value, std::string> result;
  if (takes_argv) {
    kit::HandleScope scope(interp.heap());
    kit::ArrayObject* raw =
        interp.heap().alloc_array(interp.types().string_array_mt(), static_cast<uint32_t>(fn_args.size()));
    if (!raw) {
      std::println(stderr, "{}: runtime error: out of memory allocating argument array", prog);
      return 1;
    }
    kit::Handle<kit::ArrayObject> arr(interp.heap(), raw);
    for (std::size_t i = 0; i < fn_args.size(); ++i) {
      if (!kit::is_valid_utf8(fn_args[i])) {
        std::println(stderr, "{}: argument {} is not valid UTF-8", prog, i + 1);
        return 1;
      }
      kit::StringObject* s = interp.heap().alloc_string(interp.types().string_mt(), fn_args[i]);
      if (!s) {
        std::println(stderr, "{}: runtime error: out of memory allocating argument string", prog);
        return 1;
      }
      kit::store_ref(arr.get(), arr->data() + 8 * i, s);
    }
    values.push_back(kit::Value{fn->regs[0].type, reinterpret_cast<uint64_t>(arr.get())});
    result = interp.call(entry, values);
  } else {
    if (fn_args.size() != fn->num_params) {
      std::println(stderr, "{}: '{}' expects {} argument(s), got {}", prog, entry, fn->num_params, fn_args.size());
      return 1;
    }
    for (std::size_t i = 0; i < fn_args.size(); ++i) {
      auto v = kit::parse_value(fn->regs[i].type, fn_args[i]);
      if (!v) {
        std::println(stderr, "{}: argument {} ('{}') is not a valid {}", prog, i + 1, fn_args[i],
                     kit::to_string(fn->regs[i].type));
        return 1;
      }
      values.push_back(*v);
    }
    result = interp.call(entry, values);
  }
  if (result && !interp.exit_code() && !result->type.is_void()) std::println("{}", result->to_string());
  std::fflush(stdout);
  if (gc_stats) {
    const kit::HeapStats& st = interp.heap().stats();
    std::println(stderr, "gc: {} collections, {} bytes copied ({} objects), {} bytes allocated ({} objects), heap {} bytes",
                 st.collections, st.bytes_copied, st.objects_copied, st.bytes_allocated, st.objects_allocated,
                 st.capacity);
  }
  if (!result) {
    std::println(stderr, "{}: runtime error: {}", prog, result.error());
    return 1;
  }
  if (interp.exit_code()) return *interp.exit_code();
  return 0;
}

#ifndef KIT_BOOT
// Compiles .k files or a project with its tests; `tests` receives their names.
std::optional<kit::Module> load_tests(const std::vector<std::string>& paths, std::vector<std::string>& tests) {
  if (paths.size() == 1 && kit::is_project_path(paths[0])) {
    g_with_tests = true;
    return load_project_module(paths[0], &tests);
  }
  std::vector<kit::SourceFile> files;
  for (const std::string& p : paths) {
    std::string src;
    if (!p.ends_with(".k")) {
      std::println(stderr, "kit: test takes .k files or one project, not '{}'", p);
      return std::nullopt;
    }
    if (!read_file(p, src)) {
      std::println(stderr, "kit: cannot read '{}'", p);
      return std::nullopt;
    }
    files.push_back({p, std::move(src)});
  }
  std::ranges::move(kit::test_library_files(), std::back_inserter(files));
  const kit::ModuleSpec lib{std::string(kit::kTestModule), {}};
  auto r = kit::compile(files, std::span(&lib, 1), &tests);
  if (!r.ok()) {
    std::println(stderr, "{}", r.error_text);
    return std::nullopt;
  }
  return std::move(*r.module);
}

// Runs every test in its own Interpreter, so a failure (a runtime error) or the
// state of globals does not carry over to the next one.
int cmd_test(const std::vector<std::string>& args) {
  std::vector<std::string> paths;
  std::string filter;
  kit::HeapOptions heap_options;
  kit::JitOptions jit_options = kit::JitOptions::from_env();
  for (std::size_t i = 0; i < args.size(); ++i) {
    if (args[i] == "--filter" && i + 1 < args.size()) {
      filter = args[++i];
    } else if (args[i] == "--gc-stress") {
      heap_options.stress = true;
    } else if (args[i] == "--jit" || args[i] == "--no-jit") {
      jit_options.enabled = args[i] == "--jit";
    } else if (!args[i].starts_with("-")) {
      paths.push_back(args[i]);
    } else {
      std::print(stderr, "{}", kUsage);
      return 2;
    }
  }
  if (paths.empty()) paths.push_back(".");
  if (paths.size() == 1 && std::filesystem::is_directory(paths[0]) && !kit::is_project_path(paths[0])) {
    std::println(stderr, "kit: no kit.toml in '{}'", paths[0]);
    return 1;
  }
  std::vector<std::string> tests;
  auto m = load_tests(paths, tests);
  if (!m) return 1;

  std::size_t passed = 0, failed = 0;
  for (const std::string& test : tests) {
    // Shown without the `[module]` prefix.
    std::string_view name = test;
    if (name.starts_with('[')) name.remove_prefix(name.find(']') + 1);
    name = name.substr(0, name.find('$'));  // the parameter types of an overload
    if (name.find(filter) == std::string_view::npos) continue;
    kit::Interpreter interp(*m, heap_options, jit_options);
    auto result = interp.call(test, {});
    std::string error;
    if (!result) error = result.error();
    else if (interp.exit_code()) error = std::format("called exitProcess({})", *interp.exit_code());
    std::fflush(stdout);
    if (error.empty()) {
      std::println("PASS {}", name);
      ++passed;
    } else {
      std::println("FAIL {}", name);
      for (std::size_t pos = 0; pos < error.size();) {
        std::size_t end = std::min(error.find('\n', pos), error.size());
        std::println("     {}", std::string_view(error).substr(pos, end - pos));
        pos = end + 1;
      }
      ++failed;
    }
    std::fflush(stdout);
  }
  if (passed + failed == 0) {
    std::println(stderr, "kit: no tests found");
    return 1;
  }
  std::println("{} passed, {} failed", passed, failed);
  return failed == 0 ? 0 : 1;
}
#endif

int cmd_check(const std::vector<std::string>& args) {
  bool as_module = false;
  std::vector<std::string> files;
  for (const auto& a : args) {
    if (a == "--module") as_module = true;
#ifndef KIT_BOOT
    else if (a == "--with-tests") g_with_tests = true;
#endif
    else files.push_back(a);
  }
  if (files.empty()) {
    std::print(stderr, "{}", kUsage);
    return 2;
  }
  if (as_module) {
    if (load_inputs(files, true)) {
      std::println("{}: ok", files[0]);
      return 0;
    }
    return 1;
  }
  int rc = 0;
  for (const auto& file : files) {
    if (load_inputs(std::span(&file, 1), true)) std::println("{}: ok", file);
    else rc = 1;
  }
  return rc;
}

int cmd_fmt(const std::vector<std::string>& args) {
  if (args.empty()) {
    std::print(stderr, "{}", kUsage);
    return 2;
  }
  auto m = load_inputs(args, false);
  if (!m) return 1;
  std::print("{}", kit::print_module(*m));
  return 0;
}

int cmd_build(const std::vector<std::string>& args) {
  std::vector<std::string> files;
  std::string out;
  bool image_only = false;
  bool part = false;
  for (std::size_t i = 0; i < args.size(); ++i) {
    if (args[i] == "-o" && i + 1 < args.size()) {
      out = args[++i];
    } else if (args[i] == "--image-only") {
      image_only = true;
    } else if (args[i] == "--part") {
      part = true;
    } else if (!args[i].starts_with("-")) {
      files.push_back(args[i]);
    } else {
      std::print(stderr, "{}", kUsage);
      return 2;
    }
  }
  if (files.empty() || out.empty()) {
    std::print(stderr, "{}", kUsage);
    return 2;
  }
  if (part) {
    // A module part: one .kir file whose names may refer to other parts.
    if (files.size() != 1 || !files[0].ends_with(".kir")) {
      std::println(stderr, "kit: --part takes one .kir file");
      return 2;
    }
    auto m = load_part(files[0]);
    if (!m) return 1;
    if (auto w = kit::image::write_file_atomic(out, kit::image::save(*m, kit::image::SaveOptions{.part = true}), 0644); !w) {
      std::println(stderr, "kit: {}", w.error());
      return 1;
    }
    return 0;
  }
#ifndef KIT_BOOT
  if (files.size() == 1 && kit::is_project_path(files[0])) {
    auto manifest = kit::read_manifest(files[0].ends_with("kit.toml") ? std::filesystem::path(files[0]).parent_path()
                                                                       : std::filesystem::path(files[0]));
    if (manifest && manifest->kind == "library") {
      if (image_only) {
        std::println(stderr, "kit: --image-only does not apply to a library (it builds a .klib bundle)");
        return 2;
      }
      return build_bundle(files[0], out);
    }
  }
#endif
  auto m = load_inputs(files, true);
  if (!m) return 1;
  if (!image_only && !m->find(m->entry_name())) {
    std::println(stderr, "kit: {} has no function 'main' (the entry point of an executable)", files[0]);
    return 1;
  }
  std::vector<uint8_t> image = kit::image::save(*m);
  std::expected<void, std::string> written;
  if (image_only) {
    written = kit::image::write_file_atomic(out, image, 0644);
  } else {
    auto runtime = kit::image::read_file_bytes("/proc/self/exe");
    if (!runtime) {
      std::println(stderr, "kit: {}", runtime.error());
      return 1;
    }
    written = kit::image::write_executable(*runtime, image, out);
  }
  if (!written) {
    std::println(stderr, "kit: {}", written.error());
    return 1;
  }
  return 0;
}

std::optional<std::size_t> env_size(const char* name) {
  const char* v = std::getenv(name);
  if (!v || !*v) return std::nullopt;
  try {
    return std::stoull(v);
  } catch (const std::exception&) {
    return std::nullopt;
  }
}

// Entry point of an executable built by `kit build`: runs the embedded
// image's `main` with argv[1..]. GC options come from the environment only
// (KIT_GC_STRESS=1, KIT_GC_STATS=1, KIT_HEAP_SIZE, KIT_MAX_HEAP), so every
// argument belongs to the program.
int run_embedded(std::span<const uint8_t> bytes, int argc, char** argv) {
  std::string prog = argc > 0 ? std::filesystem::path(argv[0]).filename().string() : "kit";
  auto m = kit::image::load(bytes);
  if (!m) {
    std::println(stderr, "{}: {}", prog, m.error());
    return 1;
  }
  std::string entry(m->entry_name());
  if (!m->find(entry)) {
    std::println(stderr, "{}: the embedded image has no function '{}'", prog, entry);
    return 1;
  }
  kit::HeapOptions heap_options;
  if (auto v = env_size("KIT_HEAP_SIZE")) heap_options.initial_size = *v;
  if (auto v = env_size("KIT_MAX_HEAP")) heap_options.max_size = *v;
  const char* stats = std::getenv("KIT_GC_STATS");
  bool gc_stats = stats && std::string_view(stats) == "1";
  std::vector<std::string> args(argc > 0 ? argv + 1 : argv, argv + argc);
  return run_module(*m, entry, args, heap_options, gc_stats, prog);
}

}  // namespace

int main(int argc, char** argv) {
  // An executable built by `kit build` is this binary plus an appended image.
  auto embedded = kit::image::read_embedded_image("/proc/self/exe");
  if (!embedded) {
    std::println(stderr, "kit: {}", embedded.error());
    return 1;
  }
  if (*embedded) return run_embedded(**embedded, argc, argv);

  if (argc < 2) {
    std::print(stderr, "{}", kUsage);
    return 2;
  }
  std::string_view cmd = argv[1];
  std::vector<std::string> args(argv + 2, argv + argc);
  if (cmd == "run") return cmd_run(args);
#ifndef KIT_BOOT
  if (cmd == "test") return cmd_test(args);
#endif
  if (cmd == "check") return cmd_check(args);
  if (cmd == "fmt" || cmd == "ir") return cmd_fmt(args);
  if (cmd == "build") return cmd_build(args);
  if (cmd == "-h" || cmd == "--help" || cmd == "help") {
    std::print("{}", kUsage);
    return 0;
  }
  std::println(stderr, "kit: unknown command '{}'", cmd);
  std::print(stderr, "{}", kUsage);
  return 2;
}
