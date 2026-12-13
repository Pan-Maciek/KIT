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
