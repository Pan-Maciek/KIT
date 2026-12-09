#pragma once

#include <expected>
#include <string>
#include <string_view>

#include "ir/ir.h"

namespace kit {

// Parses kit IR text into a Module and resolves calls. Performs structural
// checks only (names, labels, operand syntax); run verify() for type checks.
// Errors are formatted as "<filename>:<line>:<col>: error: <message>".
std::expected<Module, std::string> parse_module(std::string_view src,
                                                std::string_view filename = "<input>");

}  // namespace kit
