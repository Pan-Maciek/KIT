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
// Executables made by `kit build` are not this binary but the runtime embedded in it
// (src/cli/kitrt.cpp) with the module image appended.

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <print>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#ifndef KIT_BOOT
#include "cli/compile.h"
#endif
#include "image/exe.h"
#include "image/image.h"
#include "ir/parser.h"
#include "ir/printer.h"
#include "ir/string_literal.h"
#include "ir/verifier.h"
#include "runtime/log.h"
#include "vm/vm.h"
#include "vm/run.h"

#ifndef KIT_BOOT
// The bare runtime (src/cli/kitrt.cpp), embedded by cmake/kitrt_embedded.S.in.
extern "C" const uint8_t kit_embedded_kitrt[];
extern "C" const uint8_t kit_embedded_kitrt_end[];
#endif

namespace {

constexpr std::string_view kUsage =
    "usage:\n"
    "  kit run   <file...> [--entry NAME] [GC options] [--] [args...]   run a function (default: main)\n"
    "            GC options: --gc-stress (collect at every allocation; also KIT_GC_STRESS=1),\n"
    "            --gc-stats (print GC statistics to stderr), --heap-size BYTES, --max-heap BYTES,\n"
    "            --log gc,jit (log collections and compilations to stderr; also KIT_LOG)\n"
    "            KIT_JIT_DUMP=fn|* prints the machine code compiled for a function\n"
    "  kit test  [<file.k...>|project] [--filter TEXT] [--gc-stress]\n"
    "            run the @Test functions of .k files or of a project (default: .)\n"
    "  kit check [--module] <file>...                  parse and verify\n"
    "  kit fmt   [--image-info] <file.kir|file.kimg> print normalized IR (or image pools/disassembly)\n"
    "  kit javap [-c] [-v] [-s] <file.kimg> [NAME]     inspect a binary .kimg module\n"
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
    // Binary module image (`kit build --image-only`); verified like any file.
    auto m = kit::image::load_verified(std::span(reinterpret_cast<const uint8_t*>(src.data()), src.size()));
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
bool g_with_tests = false;  // --with-tests: compile the root module's tests into it

std::optional<kit::Module> link_program(std::vector<kit::Module> parts) {
  auto r = kit::link_parts(std::move(parts));  // always verified
  if (!r.ok()) {
    std::println(stderr, "{}", r.error_text);
    return std::nullopt;
  }
  return std::move(*r.module);
}

// Compiles a kit.toml project (a directory or its kit.toml) with its dependencies.
std::optional<kit::ProjectBuild> compile_project(const std::string& path) {
  auto p = kit::compile_project(path, g_with_tests);
  if (!p) {
    std::println(stderr, "{}", p.error());
    return std::nullopt;
  }
  return std::move(*p);
}

// `kit build` of a library project: checks that the module links with its
// dependencies, then writes its bundle.
int build_bundle(const std::string& path, const kit::ProjectBuild& project, const std::string& out) {
  if (!link_program(project.parts)) return 1;
  const std::vector<uint8_t> part_bytes =
      !project.part_kimgs.empty() && !project.part_kimgs.back().empty()
          ? project.part_kimgs.back()
          : kit::image::save(project.parts.back(), kit::image::SaveOptions{.part = true});
  auto bytes = kit::bundle_project(path, part_bytes);
  if (!bytes) {
    std::println(stderr, "{}", bytes.error());
    return 1;
  }
  if (auto w = kit::image::write_file_atomic(out, *bytes, 0644); !w) {
    std::println(stderr, "kit: {}", w.error());
    return 1;
  }
  return 0;
}
#endif

std::optional<kit::Module> load_inputs(std::span<const std::string> paths, bool verify) {
#ifndef KIT_BOOT
  if (paths.size() == 1 && kit::is_project_path(paths[0])) {
    auto project = compile_project(paths[0]);
    if (!project) return std::nullopt;
    return link_program(std::move(project->parts));
  }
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

int cmd_run(const std::vector<std::string>& args) {
  std::vector<std::string> files;
  std::string entry;  // default: the module's entry function
  std::vector<std::string> fn_args;
  kit::HeapOptions heap_options;
  bool gc_stats = false;
  bool taking_args = false;
  kit::log::init();
  kit::JitOptions jit_options = kit::JitOptions::from_env();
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
    } else if ((args[i] == "--log" || args[i].starts_with("--log=")) && (args[i] != "--log" || i + 1 < args.size())) {
      std::string spec = args[i] == "--log" ? args[++i] : args[i].substr(6);
      kit::log::Tags tags;
      std::string bad;
      if (!kit::log::parse(spec, tags, bad)) {
        std::println(stderr, "kit: --log: unknown tag '{}' (tags: gc, jit, all)", bad);
        return 2;
      }
      heap_options.log |= tags.gc;
      jit_options.log |= tags.jit;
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
  return kit::run_module(*m, resolved, fn_args, heap_options, gc_stats, "kit", std::move(jit_options));
}

#ifndef KIT_BOOT
// Compiles .k files or a project with its tests; `tests` receives their names.
std::optional<kit::Module> load_tests(const std::vector<std::string>& paths, std::vector<std::string>& tests) {
  if (paths.size() == 1 && kit::is_project_path(paths[0])) {
    g_with_tests = true;
    auto project = compile_project(paths[0]);
    if (!project) return std::nullopt;
    tests = std::move(project->tests);
    return link_program(std::move(project->parts));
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

// Runs every test in its own Vm, so a failure (a runtime error) or the
// state of globals does not carry over to the next one.
int cmd_test(const std::vector<std::string>& args) {
  std::vector<std::string> paths;
  std::string filter;
  kit::HeapOptions heap_options;
  for (std::size_t i = 0; i < args.size(); ++i) {
    if (args[i] == "--filter" && i + 1 < args.size()) {
      filter = args[++i];
    } else if (args[i] == "--gc-stress") {
      heap_options.stress = true;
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
    name = kit::split_fn_ref(name).first;  // the open signature of an overload
    if (name.find(filter) == std::string_view::npos) continue;
    kit::Vm vm(*m, heap_options);
    auto result = vm.call(test, {});
    std::string error;
    if (!result) error = result.error();
    else if (vm.exit_code()) error = std::format("called exitProcess({})", *vm.exit_code());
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
  if (args[0] == "--image-info") {
#ifdef KIT_BOOT
    std::println(stderr, "kit_boot: --image-info is not supported in bootstrap mode");
    return 2;
#else
    return kit::dump_kimg(std::span(args).subspan(1));
#endif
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
  if (image_only && std::ranges::all_of(files, [](const std::string& p) { return p.ends_with(".k"); })) {
#ifdef KIT_BOOT
    std::println(stderr, "kit_boot: .k sources are not supported in bootstrap mode");
    return 1;
#else
    std::vector<kit::SourceFile> sources;
    sources.reserve(files.size());
    for (const std::string& p : files) {
      std::string src;
      if (!read_file(p, src)) {
        std::println(stderr, "kit: cannot read '{}'", p);
        return 1;
      }
      sources.push_back({p, std::move(src)});
    }
    auto kimg = kit::compile_kimg(sources);
    if (!kimg) {
      std::println(stderr, "{}", kimg.error());
      return 1;
    }
    auto written = kit::image::write_file_atomic(out, *kimg, 0644);
    if (!written) {
      std::println(stderr, "kit: {}", written.error());
      return 1;
    }
    return 0;
#endif
  }
  std::optional<kit::Module> m;
#ifndef KIT_BOOT
  if (files.size() == 1 && kit::is_project_path(files[0])) {
    auto project = compile_project(files[0]);
    if (!project) return 1;
    if (project->kind == "library") {
      if (image_only) {
        std::println(stderr, "kit: --image-only does not apply to a library (it builds a .klib bundle)");
        return 2;
      }
      return build_bundle(files[0], *project, out);
    }
    m = link_program(std::move(project->parts));
  } else
#endif
    m = load_inputs(files, true);
  if (!m) return 1;
  if (!image_only && !m->find(m->entry_name())) {
    std::println(stderr, "kit: {} has no function 'main' (the entry point of an executable)", files[0]);
    return 1;
  }
  std::expected<void, std::string> written;
  if (image_only) {
    written = kit::image::write_file_atomic(out, kit::image::save(*m), 0644);
  } else {
#ifdef KIT_BOOT
    std::println(stderr, "kit_boot: only --image-only and --part builds are supported");
    return 2;
#else
    // The executable starts in precompiled code.
    kit::Vm vm(*m);
    const std::vector<uint8_t> code = vm.jit().precompile();
    written = kit::image::write_executable(std::span(kit_embedded_kitrt, kit_embedded_kitrt_end),
                                           kit::image::save(*m, kit::image::SaveOptions{.code = code}), out);
#endif
  }
  if (!written) {
    std::println(stderr, "kit: {}", written.error());
    return 1;
  }
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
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
  if (cmd == "javap") {
#ifdef KIT_BOOT
    std::println(stderr, "kit_boot: javap is not supported in bootstrap mode");
    return 2;
#else
    return kit::dump_kimg(args);
#endif
  }
  if (cmd == "build") return cmd_build(args);
  if (cmd == "-h" || cmd == "--help" || cmd == "help") {
    std::print("{}", kUsage);
    return 0;
  }
  std::println(stderr, "kit: unknown command '{}'", cmd);
  std::print(stderr, "{}", kUsage);
  return 2;
}
