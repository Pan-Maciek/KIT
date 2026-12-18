// Helpers shared by the binary-encoder tests: loading the compiler's own
// sources so a test driver can use the real IrModule/Tables/ImageWriter, and
// comparing a Kit-written image (hex from the driver) with the native writer.
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "compiler/support.h"

namespace image_test {

inline bool gc_stress_env() {
  const char* e = std::getenv("KIT_GC_STRESS");
  return e && std::string_view(e) == "1";
}

inline std::string read_source(const std::string& rel) {
  std::ifstream in(std::string(KIT_SOURCE_DIR) + "/" + rel);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

// Shared Kit hex formatter for the image_* comparison drivers.
inline constexpr const char* kHexDriver = R"(import kit.collection.*; import kit.core.*; import kit.io.*;
fun imageHex(b: ImmutableArray<UByte>): String {
    val digits = "0123456789abcdef"
    val sb = StringBuilder()
    for (i in 0..<b.size) {
        val v = b[i].toInt()
        sb.append(digits.substring(v shr 4, (v shr 4) + 1))
        sb.append(digits.substring(v and 15, (v and 15) + 1))
    }
    return sb.toString()
}
)";

// The sources of the compiler and driver projects: a driver compiled with them
// can build real IrModules.
inline std::vector<SourceFile> compiler_sources() {
  const std::filesystem::path root(KIT_SOURCE_DIR);
  std::vector<std::string> names;
  for (const char* dir : {"compiler", "driver/src"}) {
    for (const auto& entry : std::filesystem::recursive_directory_iterator(root / dir)) {
      if (entry.path().extension() == ".kit") names.push_back(entry.path().lexically_relative(root).generic_string());
    }
  }
  std::sort(names.begin(), names.end());
  std::vector<SourceFile> files;
  for (const std::string& name : names) files.push_back({name, read_source(name)});
  return files;
}

// Compiles `compiler_sources()` plus `driver_files` once and hosts it in a single
// reusable VM (module declared before vm so ~Vm() runs before ~Module()).
struct DriverVm {
  std::unique_ptr<Module> module;
  std::unique_ptr<Vm> vm;

  explicit DriverVm(std::vector<SourceFile> driver_files) {
    std::vector<SourceFile> files = compiler_sources();
    files.push_back({"test_std_paths.kit", read_source("tests/compiler/fixtures/StdPaths.kit")});
    for (auto& f : driver_files) files.push_back(std::move(f));
    auto r = compiler_tests::compile_files(std::move(files));
    if (!r.ok()) std::println(stderr, "  {}", r.error_text);
    REQUIRE(r.ok());
    module = std::make_unique<Module>(std::move(*r.module));
    HeapOptions heap;
    heap.initial_size = std::size_t{64} << 20;
    heap.stress_from_env = false;
    vm = std::make_unique<Vm>(*module, heap);
    auto init = vm->init_globals();
    if (!init) std::println(stderr, "  init_globals: {}", init.error());
    REQUIRE(init.has_value());
  }
};

struct OutputCaptureGuard {
  Vm& vm;
  explicit OutputCaptureGuard(Vm& in, std::string* out) : vm(in) { vm.capture_output = out; }
  ~OutputCaptureGuard() { vm.capture_output = nullptr; }
};

inline uint32_t read_u32(const std::vector<uint8_t>& b, std::size_t at) {
  REQUIRE(at + 4 <= b.size());
  uint32_t v = 0;
  for (int i = 0; i < 4; ++i) v |= uint32_t{b[at + static_cast<std::size_t>(i)]} << (8 * i);
  return v;
}

inline uint64_t read_u64(const std::vector<uint8_t>& b, std::size_t at) {
  REQUIRE(at + 8 <= b.size());
  uint64_t v = 0;
  for (int i = 0; i < 8; ++i) v |= uint64_t{b[at + static_cast<std::size_t>(i)]} << (8 * i);
  return v;
}

// One section of an image, located through its section table.
inline std::vector<uint8_t> section_bytes(const std::vector<uint8_t>& image, uint32_t kind) {
  const uint32_t count = read_u32(image, 16);
  for (uint32_t i = 0; i < count; ++i) {
    const std::size_t entry = 32 + static_cast<std::size_t>(i) * 24;
    if (read_u32(image, entry) != kind) continue;
    const auto offset = static_cast<std::size_t>(read_u64(image, entry + 8));
    const auto size = static_cast<std::size_t>(read_u64(image, entry + 16));
    REQUIRE(offset + size <= image.size());
    return std::vector<uint8_t>(image.begin() + static_cast<std::ptrdiff_t>(offset),
                                image.begin() + static_cast<std::ptrdiff_t>(offset + size));
  }
  CHECK(false);
  return {};
}

inline std::vector<uint8_t> from_hex(std::string_view hex) {
  auto digit = [](char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
  };
  REQUIRE(hex.size() % 2 == 0);
  std::vector<uint8_t> out;
  out.reserve(hex.size() / 2);
  for (std::size_t i = 0; i < hex.size(); i += 2) {
    int hi = digit(hex[i]), lo = digit(hex[i + 1]);
    REQUIRE(hi >= 0 && lo >= 0);
    out.push_back(static_cast<uint8_t>(hi * 16 + lo));
  }
  return out;
}

// The section kind containing byte `at`, for a mismatch report.
inline std::string section_at(const std::vector<uint8_t>& image, std::size_t at) {
  static constexpr std::string_view kNames[] = {"", "Strings", "Types", "Classes", "Functions",
                                                "Globals", "Code", "Structs", "Modules", "Refs"};
  if (at < 32) return "header";
  const uint32_t count = read_u32(image, 16);
  for (uint32_t i = 0; i < count; ++i) {
    const std::size_t entry = 32 + static_cast<std::size_t>(i) * 24;
    const auto kind = read_u32(image, entry);
    const auto offset = static_cast<std::size_t>(read_u64(image, entry + 8));
    const auto size = static_cast<std::size_t>(read_u64(image, entry + 16));
    if (at >= offset && at < offset + size)
      return kind < std::size(kNames) ? std::string(kNames[kind]) : "kind " + std::to_string(kind);
  }
  return "section table";
}

inline void check_same_bytes(const std::string& kit_hex, const std::vector<uint8_t>& native, const char* what) {
  const std::vector<uint8_t> kit = from_hex(kit_hex);
  if (kit == native) return;
  std::size_t at = 0;
  while (at < kit.size() && at < native.size() && kit[at] == native[at]) ++at;
  std::println(stderr, "  {}: first difference at byte {} ({}): kit {}", what, at,
               at < native.size() ? section_at(native, at) : std::string("end"),
               at < kit.size() ? std::to_string(kit[at]) : std::string("end of image"));
  std::println(stderr, "  native {} bytes, kit {} bytes", native.size(), kit.size());
  CHECK(kit == native);
}

}  // namespace image_test
