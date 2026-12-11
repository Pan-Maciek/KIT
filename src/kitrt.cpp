// The runtime of executables built by `kit build`: this binary with a module
// image appended (image/exe.h). It runs the image's entry function with
// argv[1..]. GC options come from the environment only (KIT_GC_STRESS=1,
// KIT_GC_STATS=1, KIT_HEAP_SIZE, KIT_MAX_HEAP), so every argument belongs to
// the program.
//
// There is no interpreter: the image carries the code `kit build` compiled, and
// anything else is compiled on its first call. KIT_JIT and the thresholds have
// no effect; KIT_JIT_DUMP and GC stress compile everything afresh.
//
// The image is not verified here: `kit build` verified it. Nothing in this
// binary may reference the verifier or the compiler, so that the linker
// leaves them out.

#include <cstdlib>
#include <filesystem>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <vector>

#include "image/exe.h"
#include "image/image.h"
#include "vm/run.h"

// In place of vm/switch_loop.cpp. Unreachable: with a threshold of 0 the JIT
// compiles every body before it runs.
std::expected<kit::Value, std::string> kit::Interpreter::execute() {
  return std::unexpected("internal error: this runtime has no interpreter");
}

namespace {

std::optional<std::size_t> env_size(const char* name) {
  const char* v = std::getenv(name);
  if (!v || !*v) return std::nullopt;
  try {
    return std::stoull(v);
  } catch (const std::exception&) {
    return std::nullopt;
  }
}

}  // namespace

int main(int argc, char** argv) {
  std::string prog = argc > 0 ? std::filesystem::path(argv[0]).filename().string() : "kitrt";
  auto bytes = kit::image::read_embedded_image("/proc/self/exe");
  if (!bytes) {
    std::println(stderr, "{}: {}", prog, bytes.error());
    return 1;
  }
  if (!*bytes) {
    std::println(stderr, "{}: no embedded image (this is the bare runtime; use `kit build`)", prog);
    return 1;
  }
  // read_embedded_image() has checked these bytes against the footer's checksum.
  auto m = kit::image::load(**bytes, {.verify_checksum = false});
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
  kit::JitOptions jit_options = kit::JitOptions::from_env();
  jit_options.enabled = true;
  jit_options.threshold = 0;
  jit_options.precompiled = kit::image::code_section(**bytes);
  return kit::run_module(*m, entry, args, heap_options, gc_stats, prog, jit_options);
}
