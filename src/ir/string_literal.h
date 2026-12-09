#pragma once

// String literals in the text format: `"..."` with the escapes
//   \n  \t  \"  \\  \xNN (two hex digits, any byte)
// The decoded bytes must be valid UTF-8. Other bytes appear as is.

#include <expected>
#include <string>
#include <string_view>

namespace kit {

// Strict UTF-8 check (no overlongs, no surrogates, max U+10FFFF).
bool is_valid_utf8(std::string_view bytes);

// Decodes the characters between the quotes. On error returns a message and
// sets `error_offset` to the offending position within `raw` (if non-null).
std::expected<std::string, std::string> decode_string_literal(std::string_view raw,
                                                              std::size_t* error_offset = nullptr);

// Canonical quoted spelling: escapes `"`, `\`, newline, tab; other control
// bytes (< 0x20, 0x7f) become \xNN; everything else (including UTF-8
// sequences) is copied verbatim.
std::string encode_string_literal(std::string_view bytes);

}  // namespace kit
