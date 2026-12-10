#pragma once

// .k front end: invokes the embedded self-hosted compiler (compiler/*.k, "kitc")
// in an isolated JIT-enabled Interpreter, or a module supplied via KIT_KITC.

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

// Returns the active kitc module (from KIT_KITC if set, otherwise embedded).
const Module& kitc_module();

CompileResult compile(std::string_view source, std::string_view filename = "<input>");
CompileResult compile(std::span<const SourceFile> files);
CompileResult compile(std::span<const SourceFile> files, std::span<const ModuleSpec> modules);

}  // namespace kit
