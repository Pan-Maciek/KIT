#pragma once

#include <memory>
#include <vector>

#include "front/ast.h"
#include "front/diag.h"
#include "front/lexer.h"

namespace kit::front {

// Parses a token stream (from lex()) into an AST. Syntax errors are reported
// to `diags`; the parser recovers at statement and declaration boundaries,
// so the returned File may be partial. It is never null.
std::unique_ptr<File> parse(const std::vector<Token>& tokens, Diagnostics& diags);

}  // namespace kit::front
