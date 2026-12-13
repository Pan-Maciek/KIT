#pragma once

// .k front end: invokes the embedded self-hosted compiler (compiler/sources.txt, "kitc")
// in an isolated JIT-enabled Vm, or a module supplied via KIT_KITC.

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

// The assertion library (std-test/*.k) as the module `kTestModule`: add the
// files and the module to a test build's inputs.
inline constexpr std::string_view kTestModule = "std-test";
std::vector<SourceFile> test_library_files();

// Returns the active kitc module (from KIT_KITC if set, otherwise embedded).
const Module& kitc_module();

// std compiled as a module part (unlinked, see link_modules()); every .k
// program is linked with it.
const Module& std_module_part();

CompileResult compile(std::string_view source, std::string_view filename = "<input>");
CompileResult compile(std::span<const SourceFile> files);
// `tests`, if given, receives the IR names of the lowered `@Test` functions.
CompileResult compile(std::span<const SourceFile> files, std::span<const ModuleSpec> modules,
                      std::vector<std::string>* tests = nullptr);

// Separate compilation (docs/design/modules.md, M5): checks every module given but
// returns the IR text of `emit_module` only (every declaration of it; "std"
// for the standard library alone, with no files). The parts are combined by
// `link_ir`.
std::expected<std::string, std::string> compile_module_ir(std::span<const SourceFile> files,
                                                          std::span<const ModuleSpec> modules,
                                                          std::string_view emit_module);

// A kit.toml project, compiled with its dependencies.
struct ProjectBuild {
  std::string kind;                             // the root module's: "app" or "library"
  std::vector<Module> parts;                    // unlinked: std, then dependencies first, the root last
  std::vector<std::vector<uint8_t>> part_kimgs; // Kit-encoded part bytes parallel to `parts` (empty when KIT_NATIVE_KIMG=1)
  std::vector<std::string> tests;               // the IR names of the root module's `@Test` functions
};

// Whether `path` names a project: a directory with a kit.toml, or a kit.toml file.
bool is_project_path(const std::filesystem::path& path);

// Loads and compiles the project at `path`. The work is kitc's (driver/ and
// compiler/entry/ProjectBuild.k). `with_tests`: also compile the root module's test
// directories into it.
std::expected<ProjectBuild, std::string> compile_project(const std::string& path, bool with_tests);

// The `.klib` bytes of the root module of the project at `path`, given the
// image of its compiled part.
std::expected<std::vector<uint8_t>, std::string> bundle_project(const std::string& path,
                                                                std::span<const uint8_t> part_image);

// Like compile_module_ir, but returns the part as an unlinked Module (names
// unresolved; see link_modules()), ready to be saved as a part image.
std::expected<Module, std::string> compile_module(std::span<const SourceFile> files,
                                                  std::span<const ModuleSpec> modules, std::string_view emit_module, std::vector<std::string>* tests = nullptr);

// Links module parts into one program and verifies it: names are
// module-qualified, so a name defined twice is a link error, as is an unknown
// name; at most one part names an entry.
CompileResult link_parts(std::vector<Module> parts);

// link_parts() for parts given as IR text.
CompileResult link_ir(std::span<const std::string> parts);

// Compiles `.k` files directly to a whole-program `.kimg` using the Kit encoder
// (or C++ `parse+save` when KIT_NATIVE_KIMG=1).
std::expected<std::vector<uint8_t>, std::string> compile_kimg(std::span<const SourceFile> files);

// Enables KIT_VERIFY_KIMG cross-checking on the current thread (for tests).
struct ScopedVerifyKimg {
  bool prev;
  explicit ScopedVerifyKimg(bool enable = true);
  ~ScopedVerifyKimg();
  ScopedVerifyKimg(const ScopedVerifyKimg&) = delete;
  ScopedVerifyKimg& operator=(const ScopedVerifyKimg&) = delete;
};

// Runs `kitc --dump-kimg` (`kit javap` / `kit fmt --image-info`), printing to stdout/stderr.
int dump_kimg(std::span<const std::string> args);

}  // namespace kit
