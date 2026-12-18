#pragma once

// Test-only .kit front end: invokes the built self-hosted compiler (build/kit.kimg,
// or KIT_KITC if set) in an isolated JIT-enabled Vm, reading std/**/*.kit and
// std/test/*.kit directly from KIT_SOURCE_DIR.

#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "ir/ir.h"

namespace kit {

struct SourceFile {
  std::string filename;
  std::string source;
  // The module this file belongs to (empty: the implicit module `app`, which
  // sees every module). Named modules must be listed in `ModuleSpec`s.
  std::string module = {};
};

// A named module: it sees itself, std and the modules in `deps`.
struct ModuleSpec {
  std::string name;
  std::vector<std::string> deps;
};

struct CompileResult {
  std::optional<Module> module;
  std::string error_text;
  // The IR verifier rejected the lowered module (an internal compiler bug).
  bool verifier_failed = false;

  bool ok() const { return module.has_value(); }
};

// The assertion library (std/test/*.kit) as the module `kTestModule`: add the
// files and the module to a test build's inputs.
inline constexpr std::string_view kTestModule = "std-test";
std::vector<SourceFile> test_library_files();

// Returns the active kitc module (from KIT_KITC if set, otherwise KIT_BINARY_DIR/kit.kimg).
const Module& kitc_module();

// std compiled as a module part (unlinked); every .kit program is linked with it.
const Module& std_module_part();
const std::vector<uint8_t>& std_module_kimg();

CompileResult compile(std::string_view source, std::string_view filename = "<input>");
CompileResult compile(std::span<const SourceFile> files);
// `tests`, if given, receives the IR names of the lowered `@Test` functions.
CompileResult compile(std::span<const SourceFile> files, std::span<const ModuleSpec> modules,
                      std::vector<std::string>* tests = nullptr);

// Separate compilation: checks every module given and returns the lowered IR
// text of `emit_module` only (or the whole program when `emit_module` is empty;
// "std" for the standard library alone).
std::expected<std::string, std::string> compile_module_ir(std::span<const SourceFile> files,
                                                          std::span<const ModuleSpec> modules,
                                                          std::string_view emit_module);

// A kit.toml project, compiled with its dependencies.
struct ProjectBuild {
  std::string kind;                             // the root module's: "app" or "library"
  std::vector<Module> parts;                    // unlinked: std, then dependencies first, the root last
  std::vector<std::vector<uint8_t>> part_kimgs; // Kit-encoded part bytes parallel to `parts`
  std::vector<std::string> tests;               // the IR names of the root module's `@Test` functions
};

// Whether `path` names a project: a directory with a kit.toml, or a kit.toml file.
bool is_project_path(const std::filesystem::path& path);

// Loads and compiles the project at `path`. `with_tests`: also compile the root
// module's test directories into it.
std::expected<ProjectBuild, std::string> compile_project(const std::string& path, bool with_tests);

// The `.klib` bytes of the root module of the project at `path`, given the
// image of its compiled part.
std::expected<std::vector<uint8_t>, std::string> bundle_project(const std::string& path,
                                                                std::span<const uint8_t> part_image);

// Like compile_module_ir, but returns the compiled part as `.kimg` bytes.
std::expected<std::vector<uint8_t>, std::string> compile_module(std::span<const SourceFile> files,
                                                                std::span<const ModuleSpec> modules,
                                                                std::string_view emit_module,
                                                                std::vector<std::string>* tests = nullptr);

// Links module part `.kimg` images via `kitc --link` and loads the resulting program.
CompileResult link_parts(std::span<const std::vector<uint8_t>> parts);

// Compiles `.kit` files directly to a whole-program `.kimg`.
std::expected<std::vector<uint8_t>, std::string> compile_kimg(std::span<const SourceFile> files);

// Runs `kit compile --dump-kimg`, printing to stdout/stderr.
int dump_kimg(std::span<const std::string> args);

struct KitcRunResult {
  int exit_code = 0;
  std::string output;
};

// Runs `kit compile <args...>` in the shared kitc VM, capturing combined stdout/stderr.
KitcRunResult run_kitc_compile(const std::vector<std::string>& args);

}  // namespace kit
