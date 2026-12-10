#pragma once

// .k front end: invokes the embedded self-hosted compiler (compiler/*.k, "kitc")
// in an isolated JIT-enabled Interpreter, or a module supplied via KIT_KITC.

#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "ir/ir.h"

namespace kit {

struct SourceFile {
  std::string filename;
  std::string source;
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

}  // namespace kit
