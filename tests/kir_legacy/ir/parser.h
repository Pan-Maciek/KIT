#pragma once

#include <expected>
#include <string>
#include <string_view>

#include "ir/ir.h"

namespace kit {

// Parses kit IR text into a Module and resolves calls. Performs structural
// checks only (names, labels, operand syntax); run verify() for type checks.
// Errors are formatted as "<filename>:<line>:<col>: error: <message>".
struct ParseOptions {
  // false: parse a module part, which may refer to functions, classes and
  // globals defined in other parts; names are left unresolved for
  // link_modules(). Duplicates within the part are still errors.
  bool resolve = true;
};

std::expected<Module, std::string> parse_module(std::string_view src,
                                                std::string_view filename = "<input>",
                                                ParseOptions options = {});

}  // namespace kit
