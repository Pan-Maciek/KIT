#pragma once

// kit.toml projects (docs/modules.md §3): reading manifests, following local
// `path` dependencies, and collecting each module's sources for `compile`.

#include <expected>
#include <filesystem>
#include <map>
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

struct Manifest {
  std::filesystem::path dir;  // the directory holding kit.toml
  std::string name;
  std::string version = "0.0.0";
  std::string edition;
  std::string kind = "app";  // "app" or "library"
  std::vector<std::string> sources = {"src"};
  std::vector<std::string> tests = {"test"};
  std::vector<std::pair<std::string, std::filesystem::path>> deps;  // name -> directory
};

std::expected<Manifest, std::string> read_manifest(const std::filesystem::path& dir);

struct Project {
  Manifest root;
  std::vector<Manifest> modules;  // dependencies first, the root last
  std::vector<SourceFile> files;
  std::vector<ModuleSpec> specs;
};

// Whether `path` names a project: a directory with a kit.toml, or a kit.toml file.
bool is_project_path(const std::filesystem::path& path);

// Loads the project at `path` and every module it depends on (transitively).
// Rejects unknown fields' types, renamed dependencies, two modules with one
// name, and dependency cycles. `with_tests`: also compile the root module's
// test directories into it.
std::expected<Project, std::string> load_project(const std::filesystem::path& path, bool with_tests);

}  // namespace kit
