// The runtime of executables built by `kit build`: this binary with a module
// image appended (image/exe.h). It runs the image's entry function with
// argv[1..]. GC options come from the environment only (KIT_GC_STRESS=1,
// KIT_GC_STATS=1, KIT_LOG=gc,jit, KIT_HEAP_SIZE, KIT_MAX_HEAP), so every argument belongs to
// the program.
//
// The image carries the code `kit build` compiled, and anything else is compiled
// on its first call. KIT_JIT_DUMP and GC stress compile everything afresh.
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
#include "runtime/log.h"
#include "vm/run.h"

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
  kit::log::init();
  std::string prog = argc > 0 ? std::filesystem::path(argv[0]).filename().string() : "kitrt";
  std::vector<uint8_t> image_bytes;
  bool verify_checksum = false;
  int arg_start = 1;

  const char* env_image = std::getenv("KIT_IMAGE");
  if (env_image && *env_image) {
    auto file_bytes = kit::image::read_file_bytes(env_image);
    if (!file_bytes) {
      std::println(stderr, "{}: {}", prog, file_bytes.error());
      return 1;
    }
    image_bytes = std::move(*file_bytes);
    verify_checksum = true;
  } else {
    auto bytes = kit::image::read_embedded_image(kit::image::self_exe_path());
    if (!bytes) {
      std::println(stderr, "{}: {}", prog, bytes.error());
      return 1;
    }
    if (*bytes) {
      // read_embedded_image() has checked these bytes against the footer's checksum.
      image_bytes = std::move(**bytes);
    } else if (argc >= 3 && std::string_view(argv[1]) == "--image") {
      auto file_bytes = kit::image::read_file_bytes(argv[2]);
      if (!file_bytes) {
        std::println(stderr, "{}: {}", prog, file_bytes.error());
        return 1;
      }
      image_bytes = std::move(*file_bytes);
      verify_checksum = true;
      arg_start = (argc >= 4 && std::string_view(argv[3]) == "--") ? 4 : 3;
    } else {
      std::println(stderr, "{}: no embedded image (this is the bare runtime; use `kit build`)", prog);
      return 1;
    }
  }

  auto m = kit::image::load(image_bytes, {.verify_checksum = verify_checksum});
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
  std::vector<std::string> args(argc > arg_start ? argv + arg_start : argv + argc, argv + argc);
  kit::JitOptions jit_options = kit::JitOptions::from_env();
  jit_options.precompiled = kit::image::code_section(image_bytes);
  return kit::run_module(*m, entry, args, heap_options, gc_stats, prog, jit_options);
}
