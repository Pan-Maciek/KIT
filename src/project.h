#pragma once

// kit.toml projects (docs/modules.md §3): reading manifests, following local
// `path` dependencies, and collecting each module's sources for `compile`.

#include <cstdint>
#include <expected>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "compile.h"

namespace kit {

// The subset of TOML that kit.toml uses: `[table]` headers, `key = value`
// with string, integer, boolean, string-array and inline-table values, and
// `#` comments. Values are kept as text; arrays and inline tables as parts.
struct TomlValue {
  enum class Kind { String, Integer, Boolean, Array, Table } kind = Kind::String;
  std::string text;                           // String, Integer, Boolean
  std::vector<std::string> items;             // Array (of strings)
  std::map<std::string, std::string> fields;  // Table (string values)
};

// table name ("" for keys before any header) -> key -> value.
using TomlDocument = std::map<std::string, std::map<std::string, TomlValue>>;

std::expected<TomlDocument, std::string> parse_toml(std::string_view src, std::string_view filename);

// Version of the `.klib` layout ([bundle] format in META/module.toml).
inline constexpr int kBundleFormat = 2;  // 2: module.kimg (a part image) instead of module.kir

struct Manifest {
  std::filesystem::path dir;  // the directory holding kit.toml, or the .klib file
  std::string name;
  std::string version = "0.0.0";
  std::string edition;
  std::string kind = "app";  // "app" or "library"
  std::vector<std::string> sources = {"src"};
  std::vector<std::string> tests = {"test"};
  std::vector<std::pair<std::string, std::filesystem::path>> deps;  // name -> directory (or .klib)

  // A module read from a bundle: its dependencies are named only (another
  // module of the project provides each), its IR is precompiled and its
  // sources are only type-checked against.
  bool from_bundle = false;
  std::vector<std::pair<std::string, std::string>> bundle_deps;  // name -> version
  std::optional<Module> prebuilt;  // the part, unlinked
  std::vector<SourceFile> bundle_sources;
};

std::expected<Manifest, std::string> read_manifest(const std::filesystem::path& dir);

struct Project {
  Manifest root;
  std::vector<Manifest> modules;  // dependencies first, the root last
  std::vector<SourceFile> files;
  // Parallel to `files`: for the root module's (non-test) sources the source
  // directory the file was found in, else empty. Used to lay out bundles.
  std::vector<std::string> file_dirs;
  std::vector<ModuleSpec> specs;  // parallel to `modules`
};

// Whether `path` is a `.klib` file.
bool is_bundle_path(const std::filesystem::path& path);

// Reads a `.klib` bundle (docs/modules.md §4) as a dependency.
std::expected<Manifest, std::string> read_bundle(const std::filesystem::path& path);

// The `.klib` bytes for `project.root`, given its compiled part.
std::vector<uint8_t> write_bundle(const Project& project, const Module& part);

// Whether `path` names a project: a directory with a kit.toml, or a kit.toml file.
bool is_project_path(const std::filesystem::path& path);

// Loads the project at `path` and every module it depends on (transitively).
// Rejects unknown fields' types, renamed dependencies, two modules with one
// name, and dependency cycles. `with_tests`: also compile the root module's
// test directories into it.
std::expected<Project, std::string> load_project(const std::filesystem::path& path, bool with_tests);

}  // namespace kit
