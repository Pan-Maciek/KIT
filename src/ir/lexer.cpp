#include "ir/lexer.h"

namespace kit {

namespace {

bool is_ident_start(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}
bool is_digit(char c) { return c >= '0' && c <= '9'; }
// `$` separates the parameter types in an overloaded function's name (docs/language/overloading.md).
bool is_ident_char(char c) { return is_ident_start(c) || is_digit(c) || c == '.' || c == '$'; }
bool is_module_char(char c) { return is_ident_start(c) || is_digit(c) || c == '.' || c == '-'; }

// Length of a `[module]` prefix at `i` (docs/design/modules.md: `[module]pkg.Name::member`):
// '[' module-name ']' directly followed by an identifier start; 0 if none.
std::size_t module_prefix_len(std::string_view src, std::size_t i) {
  if (src[i] != '[') return 0;
  std::size_t j = i + 1;
  if (j >= src.size() || !is_ident_start(src[j])) return 0;
  while (j < src.size() && is_module_char(src[j])) ++j;
  if (j + 1 >= src.size() || src[j] != ']' || !is_ident_start(src[j + 1])) return 0;
  return j + 1 - i;
}

// Whether `::` followed by an identifier start begins at `i` (a member separator).
bool at_member_sep(std::string_view src, std::size_t i) {
  return i + 2 < src.size() && src[i] == ':' && src[i + 1] == ':' && is_ident_start(src[i + 2]);
}

}  // namespace

bool is_ir_identifier(std::string_view s) {
  if (s.empty()) return false;
  std::size_t i = 0;
  if (s[0] == '[') {
    i = module_prefix_len(s, 0);
    if (i == 0) return false;
  }
  if (i >= s.size() || !is_ident_start(s[i])) return false;
  while (i < s.size()) {
    if (is_ident_char(s[i])) {
      ++i;
    } else if (at_member_sep(s, i)) {
      i += 2;
    } else {
      return false;
    }
  }
  return true;
}

}  // namespace kit
