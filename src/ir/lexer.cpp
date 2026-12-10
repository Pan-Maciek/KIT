#include "ir/lexer.h"

namespace kit {

namespace {

bool is_ident_start(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}
bool is_digit(char c) { return c >= '0' && c <= '9'; }
bool is_ident_char(char c) { return is_ident_start(c) || is_digit(c) || c == '.'; }

}  // namespace

std::string_view tok_name(Tok t) {
  switch (t) {
    case Tok::Ident: return "identifier";
    case Tok::Reg: return "register";
    case Tok::Number: return "number";
    case Tok::Colon: return "':'";
    case Tok::Comma: return "','";
    case Tok::LParen: return "'('";
    case Tok::RParen: return "')'";
    case Tok::Equals: return "'='";
    case Tok::Bang: return "'!'";
    case Tok::Less: return "'<'";
    case Tok::Greater: return "'>'";
    case Tok::Question: return "'?'";
    case Tok::Dot: return "'.'";
    case Tok::Arrow: return "'->'";
    case Tok::LBracket: return "'['";
    case Tok::RBracket: return "']'";
    case Tok::String: return "string literal";
    case Tok::Newline: return "end of line";
    case Tok::Eof: return "end of file";
    case Tok::Error: return "error";
  }
  return "?";
}

std::vector<Token> tokenize(std::string_view src) {
  std::vector<Token> out;
  std::size_t i = 0;
  int line = 1, col = 1;

  auto advance = [&](std::size_t n = 1) {
    for (std::size_t k = 0; k < n && i < src.size(); ++k, ++i) {
      if (src[i] == '\n') {
        ++line;
        col = 1;
      } else {
        ++col;
      }
    }
  };
  auto push = [&](Tok kind, std::size_t start, std::size_t len, int l, int c) {
    out.push_back({kind, src.substr(start, len), l, c});
  };

  while (i < src.size()) {
    char ch = src[i];
    int l = line, c = col;
    if (ch == ' ' || ch == '\t' || ch == '\r') {
      advance();
    } else if (ch == ';') {
      while (i < src.size() && src[i] != '\n') advance();
    } else if (ch == '\n') {
      if (out.empty() || out.back().kind != Tok::Newline) push(Tok::Newline, i, 1, l, c);
      advance();
    } else if (ch == '%') {
      std::size_t start = i + 1;
      advance();
      while (i < src.size() && is_ident_char(src[i])) advance();
      if (i == start) {
        out.push_back({Tok::Error, "expected register name after '%'", l, c});
        return out;
      }
      push(Tok::Reg, start, i - start, l, c);
    } else if (ch == '"') {
      // String literal: escapes are validated and decoded by the parser;
      // here a backslash only protects the next character.
      std::size_t start = i + 1;
      advance();
      while (i < src.size() && src[i] != '"' && src[i] != '\n') {
        if (src[i] == '\\' && i + 1 < src.size() && src[i + 1] != '\n') advance();
        advance();
      }
      if (i >= src.size() || src[i] != '"') {
        out.push_back({Tok::Error, "unterminated string literal", l, c});
        return out;
      }
      push(Tok::String, start, i - start, l, c);
      advance();
    } else if (is_ident_start(ch)) {
      std::size_t start = i;
      while (i < src.size() && is_ident_char(src[i])) advance();
      push(Tok::Ident, start, i - start, l, c);
    } else if (ch == '-' && i + 1 < src.size() && src[i + 1] == '>') {
      push(Tok::Arrow, i, 2, l, c);
      advance(2);
    } else if (is_digit(ch) || (ch == '-' && i + 1 < src.size() &&
                                (is_digit(src[i + 1]) || src[i + 1] == '.' ||
                                 src[i + 1] == 'i' || src[i + 1] == 'n'))) {
      // Numbers: [-] then digits/letters/'.', with a sign allowed right after
      // an exponent 'e'/'E'. Validated by the parser for the expected type.
      std::size_t start = i;
      advance();
      while (i < src.size()) {
        char d = src[i];
        char prev = src[i - 1];
        if (is_ident_char(d) || ((d == '+' || d == '-') && (prev == 'e' || prev == 'E'))) {
          advance();
        } else {
          break;
        }
      }
      push(Tok::Number, start, i - start, l, c);
    } else {
      Tok k;
      switch (ch) {
        case ':': k = Tok::Colon; break;
        case ',': k = Tok::Comma; break;
        case '(': k = Tok::LParen; break;
        case ')': k = Tok::RParen; break;
        case '=': k = Tok::Equals; break;
        case '!': k = Tok::Bang; break;
        case '<': k = Tok::Less; break;
        case '>': k = Tok::Greater; break;
        case '[': k = Tok::LBracket; break;
        case ']': k = Tok::RBracket; break;
        case '?': k = Tok::Question; break;
        case '.': k = Tok::Dot; break;
        default:
          out.push_back({Tok::Error, "unexpected character", l, c});
          return out;
      }
      push(k, i, 1, l, c);
      advance();
    }
  }
  out.push_back({Tok::Eof, {}, line, col});
  return out;
}

}  // namespace kit
