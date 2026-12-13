#pragma once

// String literal UTF-8 check and escaping for IR diagnostics/printing.

#include <string>
#include <string_view>

namespace kit {

// Strict UTF-8 check (no overlongs, no surrogates, max U+10FFFF).
bool is_valid_utf8(std::string_view bytes);

// Canonical quoted spelling: escapes `"`, `\`, newline, tab; other control
// bytes (< 0x20, 0x7f) become \xNN; everything else (including UTF-8
// sequences) is copied verbatim.
std::string encode_string_literal(std::string_view bytes);

}  // namespace kit
