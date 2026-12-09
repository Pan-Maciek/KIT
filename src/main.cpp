// kit command line driver.
//
//   kit run   <file.kir> [--entry NAME] [GC options] [args...]   run a function (default: main)
//   kit check <file.kir>...                         parse + verify
//   kit fmt   <file.kir>                            print normalized IR to stdout
//   kit ir    <file.k>                              print the IR lowered from a .k file
//
// Files ending in `.k` are compiled by the front end (src/front); others are read as IR.

#include <cstdio>
#include <fstream>
#include <optional>
#include <print>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "front/compile.h"
#include "ir/parser.h"
#include "ir/printer.h"
#include "ir/verifier.h"
#include "vm/interpreter.h"

namespace {

constexpr std::string_view kUsage =
    "usage:\n"
    "  kit run   <file.kir> [--entry NAME] [args...]   run a function (default entry: main)\n"
    "            GC options: --gc-stress (collect at every allocation; also KIT_GC_STRESS=1),\n"
    "            --gc-stats (print GC statistics to stderr), --heap-size BYTES, --max-heap BYTES\n"
    "  kit check <file.kir>...                         parse and verify\n"
    "  kit fmt   <file.kir>                            print normalized IR\n"
    "  kit ir    <file.k>                              print the IR lowered from .k source\n"
    "files ending in .k are compiled from source; others are read as .kir\n";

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
    auto r = kit::front::compile(src, path);  // always verified
    if (!r.ok()) {
      std::println(stderr, "{}", r.error_text);
      return std::nullopt;
    }
    return std::move(*r.module);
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

int cmd_run(const std::vector<std::string>& args) {
  std::string file, entry = "main";
  std::vector<std::string> fn_args;
  kit::HeapOptions heap_options;
  bool gc_stats = false;
  for (std::size_t i = 0; i < args.size(); ++i) {
    if (args[i] == "--entry" && i + 1 < args.size()) {
      entry = args[++i];
    } else if (args[i] == "--gc-stress") {
      heap_options.stress = true;
    } else if (args[i] == "--gc-stats") {
      gc_stats = true;
    } else if ((args[i] == "--heap-size" || args[i] == "--max-heap") && i + 1 < args.size()) {
      std::size_t& target = args[i] == "--heap-size" ? heap_options.initial_size : heap_options.max_size;
      try {
        target = std::stoull(args[++i]);
      } catch (const std::exception&) {
        std::println(stderr, "kit: {} expects a number of bytes", args[i - 1]);
        return 2;
      }
    } else if (file.empty()) {
      file = args[i];
    } else {
      fn_args.push_back(args[i]);
    }
  }
  if (file.empty()) {
    std::print(stderr, "{}", kUsage);
    return 2;
  }
  auto m = load(file, true);
  if (!m) return 1;
  const kit::Function* fn = m->find(entry);
  if (!fn) {
    std::println(stderr, "kit: no function '{}' in {}", entry, file);
    return 1;
  }
  if (fn_args.size() != fn->num_params) {
    std::println(stderr, "kit: '{}' expects {} argument(s), got {}", entry, fn->num_params, fn_args.size());
    return 1;
  }
  std::vector<kit::Value> values;
  for (std::size_t i = 0; i < fn_args.size(); ++i) {
    auto v = kit::parse_value(fn->regs[i].type, fn_args[i]);
    if (!v) {
      std::println(stderr, "kit: argument {} ('{}') is not a valid {}", i + 1, fn_args[i],
                   kit::to_string(fn->regs[i].type));
      return 1;
    }
    values.push_back(*v);
  }
  kit::Interpreter interp(*m, heap_options);
  auto result = interp.call(entry, values);
  if (result && !result->type.is_void()) std::println("{}", result->to_string());
  std::fflush(stdout);
  if (gc_stats) {
    const kit::HeapStats& st = interp.heap().stats();
    std::println(stderr, "gc: {} collections, {} bytes copied ({} objects), {} bytes allocated ({} objects), heap {} bytes",
                 st.collections, st.bytes_copied, st.objects_copied, st.bytes_allocated, st.objects_allocated,
                 st.capacity);
  }
  if (!result) {
    std::println(stderr, "kit: runtime error: {}", result.error());
    return 1;
  }
  return 0;
}

int cmd_check(const std::vector<std::string>& args) {
  if (args.empty()) {
    std::print(stderr, "{}", kUsage);
    return 2;
  }
  int rc = 0;
  for (const auto& file : args) {
    if (load(file, true)) std::println("{}: ok", file);
    else rc = 1;
  }
  return rc;
}

int cmd_fmt(const std::vector<std::string>& args) {
  if (args.size() != 1) {
    std::print(stderr, "{}", kUsage);
    return 2;
  }
  auto m = load(args[0], false);
  if (!m) return 1;
  std::print("{}", kit::print_module(*m));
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
  if (cmd == "check") return cmd_check(args);
  if (cmd == "fmt" || cmd == "ir") return cmd_fmt(args);
  if (cmd == "-h" || cmd == "--help" || cmd == "help") {
    std::print("{}", kUsage);
    return 0;
  }
  std::println(stderr, "kit: unknown command '{}'", cmd);
  std::print(stderr, "{}", kUsage);
  return 2;
}
