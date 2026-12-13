#include "ir/string_literal.h"

#include <cstdint>
#include <format>

namespace kit {

std::expected<std::string, std::string> decode_string_literal(std::string_view raw,
                                                              std::size_t* error_offset) {
  auto fail = [&](std::size_t at, std::string msg) -> std::unexpected<std::string> {
    if (error_offset) *error_offset = at;
    return std::unexpected(std::move(msg));
  };
  auto hex = [](char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
  };
  std::string out;
  out.reserve(raw.size());
  for (std::size_t i = 0; i < raw.size(); ++i) {
    char c = raw[i];
    if (c == '\n') return fail(i, "newline in string literal");
    if (c != '\\') {
      out += c;
      continue;
    }
    if (i + 1 >= raw.size()) return fail(i, "unterminated escape sequence");
    char e = raw[++i];
    switch (e) {
      case 'n': out += '\n'; break;
      case 't': out += '\t'; break;
      case '"': out += '"'; break;
      case '\\': out += '\\'; break;
      case 'x': {
        int hi = i + 1 < raw.size() ? hex(raw[i + 1]) : -1;
        int lo = i + 2 < raw.size() ? hex(raw[i + 2]) : -1;
        if (hi < 0 || lo < 0) return fail(i - 1, "\\x must be followed by two hex digits");
        out += static_cast<char>(hi * 16 + lo);
        i += 2;
        break;
      }
      default: return fail(i - 1, std::format("unknown escape sequence '\\{}'", e));
    }
  }
  if (!is_valid_utf8(out)) return fail(0, "string literal is not valid UTF-8");
  return out;
}

}  // namespace kit
