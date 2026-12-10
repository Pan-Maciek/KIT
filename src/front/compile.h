#pragma once

// Entry point of the .k front end: source text -> verified IR module.
//
//   lex -> parse -> check (names + types) -> lower -> verify
//
// FROZEN: the self-hosted compiler (compiler/*.k) replaces this front end;
// new language features go there. With KIT_KITC set, compile() runs kitc
// instead (front/kitc.h).

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "front/diag.h"
#include "ir/ir.h"

namespace kit::front {

struct SourceFile {
  std::string filename;
  std::string source;
};

struct CompileResult {
  std::optional<Module> module;          // set on success
  std::vector<Diagnostic> diagnostics;   // errors, in the order reported
  std::string error_text;                // formatted diagnostics ("file:line:col: error: ...")
  // The IR verifier rejected the lowered module. This is a front-end bug;
  // the verifier messages are in error_text.
  bool verifier_failed = false;

  bool ok() const { return module.has_value(); }
};

CompileResult compile(std::string_view source, std::string_view filename = "<input>");
CompileResult compile(std::span<const SourceFile> files);

}  // namespace kit::front
