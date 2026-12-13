#pragma once

#include "../../src/ir/string_literal.h"

#include <cstddef>
#include <expected>
#include <string>
#include <string_view>

namespace kit {

// Decodes the body of a string literal (between the quotes), validating UTF-8.
// On failure returns the message and writes the byte offset within `raw` to `error_offset`.
std::expected<std::string, std::string> decode_string_literal(std::string_view raw,
                                                              std::size_t* error_offset = nullptr);

}  // namespace kit
