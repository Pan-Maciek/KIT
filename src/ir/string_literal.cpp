#include "ir/string_literal.h"

#include <cstdint>
#include <format>

namespace kit {

bool is_valid_utf8(std::string_view s) {
  std::size_t i = 0, n = s.size();
  auto byte = [&](std::size_t k) { return static_cast<uint8_t>(s[k]); };
  auto cont = [&](std::size_t k) { return k < n && (byte(k) & 0xC0) == 0x80; };
  while (i < n) {
    uint8_t b = byte(i);
    if (b < 0x80) {
      ++i;
    } else if (b >= 0xC2 && b <= 0xDF) {
      if (!cont(i + 1)) return false;
      i += 2;
    } else if (b >= 0xE0 && b <= 0xEF) {
      if (!cont(i + 1) || !cont(i + 2)) return false;
      uint8_t b1 = byte(i + 1);
      if (b == 0xE0 && b1 < 0xA0) return false;  // overlong
      if (b == 0xED && b1 > 0x9F) return false;  // surrogates
      i += 3;
    } else if (b >= 0xF0 && b <= 0xF4) {
      if (!cont(i + 1) || !cont(i + 2) || !cont(i + 3)) return false;
      uint8_t b1 = byte(i + 1);
      if (b == 0xF0 && b1 < 0x90) return false;  // overlong
      if (b == 0xF4 && b1 > 0x8F) return false;  // > U+10FFFF
      i += 4;
    } else {
      return false;
    }
  }
  return true;
}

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

std::string encode_string_literal(std::string_view bytes) {
  std::string s = "\"";
  for (char c : bytes) {
    auto u = static_cast<uint8_t>(c);
    switch (c) {
      case '"': s += "\\\""; break;
      case '\\': s += "\\\\"; break;
      case '\n': s += "\\n"; break;
      case '\t': s += "\\t"; break;
      default:
        if (u < 0x20 || u == 0x7f) s += std::format("\\x{:02x}", u);
        else s += c;
    }
  }
  s += '"';
  return s;
}

}  // namespace kit
