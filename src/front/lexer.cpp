#include "front/lexer.h"

#include <array>
#include <charconv>
#include <format>
#include <string>
#include <utility>

#include "ir/string_literal.h"

namespace kit::front {

namespace {

constexpr std::array<std::pair<std::string_view, Tk>, 28> kKeywords{{
    {"fun", Tk::KwFun},         {"val", Tk::KwVal},       {"var", Tk::KwVar},
    {"if", Tk::KwIf},           {"else", Tk::KwElse},     {"while", Tk::KwWhile},
    {"do", Tk::KwDo},           {"for", Tk::KwFor},       {"in", Tk::KwIn},
    {"return", Tk::KwReturn},   {"break", Tk::KwBreak},   {"continue", Tk::KwContinue},
    {"when", Tk::KwWhen},       {"true", Tk::KwTrue},     {"false", Tk::KwFalse},
    {"is", Tk::KwIs},           {"as", Tk::KwAs},         {"null", Tk::KwNull},
    {"class", Tk::KwClass},     {"object", Tk::KwObject}, {"interface", Tk::KwInterface},
    {"this", Tk::KwThis},       {"super", Tk::KwSuper},   {"throw", Tk::KwThrow},
    {"try", Tk::KwTry},         {"package", Tk::KwPackage}, {"typealias", Tk::KwTypealias},
    {"typeof", Tk::KwTypeof},
}};

bool is_ident_start(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
bool is_digit(char c) { return c >= '0' && c <= '9'; }
bool is_ident_char(char c) { return is_ident_start(c) || is_digit(c); }
bool is_hex(char c) { return is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }

int digit_value(char c) {
  if (is_digit(c)) return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return c - 'A' + 10;
}

class Lexer {
 public:
  Lexer(std::string_view src, Diagnostics& diags, uint32_t file_id)
      : src_(src), diags_(diags), file_id_(file_id) {}

  std::vector<Token> run() {
    std::vector<Token> out;
    for (;;) {
      skip_trivia();
      Token t = next();
      t.nl_before = nl_before_;
      nl_before_ = false;
      out.push_back(t);
      if (t.kind == Tk::Eof) break;
    }
    return out;
  }

 private:
  char peek(std::size_t ahead = 0) const {
    return pos_ + ahead < src_.size() ? src_[pos_ + ahead] : '\0';
  }
  bool at_end() const { return pos_ >= src_.size(); }

  void advance() {
    if (at_end()) return;
    if (src_[pos_] == '\n') {
      ++line_;
      col_ = 1;
    } else {
      ++col_;
    }
    ++pos_;
  }

  SourceLoc loc() const { return {line_, col_, file_id_}; }

  void skip_trivia() {
    for (;;) {
      char c = peek();
      if (c == '\n') {
        nl_before_ = true;
        advance();
      } else if (c == ' ' || c == '\t' || c == '\r' || c == '\f') {
        advance();
      } else if (c == '/' && peek(1) == '/') {
        while (!at_end() && peek() != '\n') advance();
      } else if (c == '/' && peek(1) == '*') {
        SourceLoc start = loc();
        advance();
        advance();
        int depth = 1;
        while (depth > 0 && !at_end()) {
          if (peek() == '/' && peek(1) == '*') {
            advance();
            advance();
            ++depth;
          } else if (peek() == '*' && peek(1) == '/') {
            advance();
            advance();
            --depth;
          } else {
            if (peek() == '\n') nl_before_ = true;
            advance();
          }
        }
        if (depth > 0) diags_.error(start, "unterminated block comment");
      } else {
        return;
      }
    }
  }

  Token make(Tk kind, std::size_t start, SourceLoc at) const {
    Token t;
    t.kind = kind;
    t.text = src_.substr(start, pos_ - start);
    t.loc = at;
    return t;
  }

  Token error_token(std::size_t start, SourceLoc at, std::string msg) {
    diags_.error(at, std::move(msg));
    if (pos_ == start) advance();
    return make(Tk::Error, start, at);
  }

  Token next() {
    std::size_t start = pos_;
    SourceLoc at = loc();
    if (at_end()) return make(Tk::Eof, start, at);
    char c = peek();

    if (is_ident_start(c)) {
      while (is_ident_char(peek())) advance();
      Token t = make(Tk::Ident, start, at);
      for (const auto& [text, kind] : kKeywords)
        if (text == t.text) t.kind = kind;
      return t;
    }
    if (is_digit(c) || (c == '.' && is_digit(peek(1)))) return number(start, at);

    auto op = [&](Tk kind, int len) {
      for (int i = 0; i < len; ++i) advance();
      return make(kind, start, at);
    };
    char c1 = peek(1), c2 = peek(2);
    switch (c) {
      case '(': return op(Tk::LParen, 1);
      case ')': return op(Tk::RParen, 1);
      case '{': return op(Tk::LBrace, 1);
      case '}': return op(Tk::RBrace, 1);
      case '[': return op(Tk::LBracket, 1);
      case ']': return op(Tk::RBracket, 1);
      case ',': return op(Tk::Comma, 1);
      case ';': return op(Tk::Semi, 1);
      case '@': return op(Tk::At, 1);
      case ':': return c1 == ':' ? op(Tk::ColonColon, 2) : op(Tk::Colon, 1);
      case '.':
        if (c1 == '.') return c2 == '<' ? op(Tk::DotDotLt, 3) : op(Tk::DotDot, 2);
        return op(Tk::Dot, 1);
      case '?':
        if (c1 == '.') return op(Tk::QuestionDot, 2);
        if (c1 == ':') return op(Tk::Elvis, 2);
        return op(Tk::Question, 1);
      case '+':
        if (c1 == '+') return op(Tk::PlusPlus, 2);
        if (c1 == '=') return op(Tk::PlusAssign, 2);
        return op(Tk::Plus, 1);
      case '-':
        if (c1 == '-') return op(Tk::MinusMinus, 2);
        if (c1 == '=') return op(Tk::MinusAssign, 2);
        if (c1 == '>') return op(Tk::Arrow, 2);
        return op(Tk::Minus, 1);
      case '*': return c1 == '=' ? op(Tk::StarAssign, 2) : op(Tk::Star, 1);
      case '/': return c1 == '=' ? op(Tk::SlashAssign, 2) : op(Tk::Slash, 1);
      case '%': return c1 == '=' ? op(Tk::PercentAssign, 2) : op(Tk::Percent, 1);
      case '!':
        if (c1 == '=') return c2 == '=' ? op(Tk::NotEqEq, 3) : op(Tk::NotEq, 2);
        return op(Tk::Bang, 1);
      case '=':
        if (c1 == '=') return c2 == '=' ? op(Tk::EqEqEq, 3) : op(Tk::EqEq, 2);
        return op(Tk::Assign, 1);
      case '<': return c1 == '=' ? op(Tk::Le, 2) : op(Tk::Lt, 1);
      case '>': return c1 == '=' ? op(Tk::Ge, 2) : op(Tk::Gt, 1);
      case '&':
        if (c1 == '&') return op(Tk::AndAnd, 2);
        advance();
        return error_token(start, at, "unexpected character '&' (did you mean '&&' or 'and'?)");
      case '|':
        if (c1 == '|') return op(Tk::OrOr, 2);
        advance();
        return error_token(start, at, "unexpected character '|' (did you mean '||' or 'or'?)");
      case '"': return string_literal(start, at);
      case '\'': return char_literal(start, at);
      case '`':
        return error_token(start, at, "backtick identifiers are not supported");
      default:
        break;
    }
    if (static_cast<unsigned char>(c) >= 0x80) {
      advance();
      while (!at_end() && (static_cast<unsigned char>(peek()) & 0xC0) == 0x80) advance();
      return error_token(start, at, "unexpected non-ASCII character");
    }
    if (static_cast<unsigned char>(c) < 0x20 || c == 0x7f)
      return error_token(start, at, std::format("unexpected character (code {})", static_cast<int>(c)));
    return error_token(start, at, std::format("unexpected character '{}'", c));
  }

  // Appends code point `cp` as UTF-8.
  static void append_utf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
      out += static_cast<char>(cp);
    } else if (cp < 0x800) {
      out += static_cast<char>(0xC0 | (cp >> 6));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
      out += static_cast<char>(0xE0 | (cp >> 12));
      out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
      out += static_cast<char>(0xF0 | (cp >> 18));
      out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
      out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    }
  }

  // Reads the 4 hex digits of a `\uXXXX` escape (the `\u` is consumed).
  // Returns -1 if they are missing.
  int32_t unicode_escape() {
    int32_t cp = 0;
    for (int i = 0; i < 4; ++i) {
      if (!is_hex(peek())) return -1;
      cp = cp * 16 + digit_value(peek());
      advance();
    }
    return cp;
  }

  // "..." with Kotlin's escapes: \t \b \n \r \' \" \\ \$ and \uXXXX (a
  // surrogate pair of \u escapes is one code point). The bytes must be valid
  // UTF-8. String templates (`$name`, `${...}`) and raw strings are not
  // supported yet.
  Token string_literal(std::size_t start, SourceLoc at) {
    if (peek(1) == '"' && peek(2) == '"') {
      for (int i = 0; i < 3; ++i) advance();
      while (!at_end() && !(peek() == '"' && peek(1) == '"' && peek(2) == '"')) advance();
      for (int i = 0; i < 3 && !at_end(); ++i) advance();
      return error_token(start, at, "raw strings (\"\"\"...\"\"\") are not supported yet");
    }
    advance();
    std::string value;
    bool ok = true;
    auto bad = [&](SourceLoc where, std::string msg) {
      if (ok) diags_.error(where, std::move(msg));
      ok = false;
    };
    for (;;) {
      if (at_end() || peek() == '\n') {
        diags_.error(at, "unterminated string literal");
        return make(Tk::Error, start, at);
      }
      char c = peek();
      SourceLoc here = loc();
      if (c == '"') {
        advance();
        break;
      }
      if (c == '\\') {
        advance();
        char e = peek();
        switch (e) {
          case 'n': value += '\n'; break;
          case 't': value += '\t'; break;
          case 'r': value += '\r'; break;
          case 'b': value += '\b'; break;
          case '\'': value += '\''; break;
          case '"': value += '"'; break;
          case '\\': value += '\\'; break;
          case '$': value += '$'; break;
          case 'u': {
            advance();
            int32_t cp = unicode_escape();
            if (cp < 0) {
              bad(here, "invalid \\u escape: expected 4 hex digits");
              continue;
            }
            if (cp >= 0xD800 && cp <= 0xDBFF && peek() == '\\' && peek(1) == 'u') {
              std::size_t save_pos = pos_;
              uint32_t save_col = col_;
              advance();
              advance();
              int32_t lo = unicode_escape();
              if (lo >= 0xDC00 && lo <= 0xDFFF) {
                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
              } else {
                pos_ = save_pos;  // no line break can be in between
                col_ = save_col;
              }
            }
            if (cp >= 0xD800 && cp <= 0xDFFF) {
              bad(here, "invalid \\u escape: unpaired surrogate");
              continue;
            }
            append_utf8(value, static_cast<uint32_t>(cp));
            continue;
          }
          default:
            if (e == '\n' || at_end()) continue;  // reported as unterminated
            bad(here, std::format("invalid escape '\\{}' in string literal", e));
            break;
        }
        advance();
        continue;
      }
      if (c == '$' && (is_ident_start(peek(1)) || peek(1) == '{')) {
        bad(here, "string templates are not supported yet (write \\$ for a literal '$')");
        advance();
        continue;
      }
      value += c;
      advance();
    }
    if (ok && !is_valid_utf8(value)) bad(at, "string literal is not valid UTF-8");
    if (!ok) return make(Tk::Error, start, at);
    Token t = make(Tk::StringLit, start, at);
    t.str_value = std::move(value);
    return t;
  }

  // 'c' with Kotlin's character escapes (\n \t \r \b \' \" \\ \$ \uXXXX) or a
  // single UTF-8 scalar value.
  Token char_literal(std::size_t start, SourceLoc at) {
    advance();  // opening '\''
    if (at_end() || peek() == '\n') {
      diags_.error(at, "unterminated character literal");
      return make(Tk::Error, start, at);
    }
    if (peek() == '\'') {
      advance();
      return error_token(start, at, "empty character literal");
    }
    auto skip_to_close = [&] {
      while (!at_end() && peek() != '\'' && peek() != '\n') {
        if (peek() == '\\' && peek(1) != '\n' && !at_end()) advance();
        advance();
      }
      if (peek() == '\'') advance();
    };
    uint32_t cp = 0;
    if (peek() == '\\') {
      SourceLoc here = loc();
      advance();
      char e = peek();
      switch (e) {
        case 'n': cp = '\n'; advance(); break;
        case 't': cp = '\t'; advance(); break;
        case 'r': cp = '\r'; advance(); break;
        case 'b': cp = '\b'; advance(); break;
        case '\'': cp = '\''; advance(); break;
        case '"': cp = '"'; advance(); break;
        case '\\': cp = '\\'; advance(); break;
        case '$': cp = '$'; advance(); break;
        case 'u': {
          advance();
          int32_t u = unicode_escape();
          if (u < 0) {
            skip_to_close();
            return error_token(start, here, "invalid \\u escape: expected 4 hex digits");
          }
          if (u >= 0xD800 && u <= 0xDFFF) {
            skip_to_close();
            return error_token(start, here, "invalid \\u escape: unpaired surrogate");
          }
          cp = static_cast<uint32_t>(u);
          break;
        }
        default:
          skip_to_close();
          return error_token(start, here, std::format("invalid escape '\\{}' in character literal", e));
      }
    } else {
      unsigned char b0 = static_cast<unsigned char>(peek());
      std::size_t seq_start = pos_;
      advance();
      if (b0 < 0x80) {
        cp = b0;
      } else {
        int extra = (b0 & 0xE0) == 0xC0 ? 1 : (b0 & 0xF0) == 0xE0 ? 2 : (b0 & 0xF8) == 0xF0 ? 3 : -1;
        if (extra < 0) {
          skip_to_close();
          return error_token(start, at, "character literal is not valid UTF-8");
        }
        cp = b0 & ((1u << (6 - extra)) - 1u);
        for (int i = 0; i < extra; ++i) {
          unsigned char bx = static_cast<unsigned char>(peek());
          if ((bx & 0xC0) != 0x80) {
            skip_to_close();
            return error_token(start, at, "character literal is not valid UTF-8");
          }
          cp = (cp << 6) | (bx & 0x3Fu);
          advance();
        }
        if (!is_valid_utf8(src_.substr(seq_start, pos_ - seq_start))) {
          skip_to_close();
          return error_token(start, at, "character literal is not valid UTF-8");
        }
      }
    }
    if (peek() != '\'') {
      bool nl_hit = at_end() || peek() == '\n';
      skip_to_close();
      return error_token(start, at, nl_hit ? "unterminated character literal" : "too many characters in a character literal");
    }
    advance();
    Token t = make(Tk::CharLit, start, at);
    t.char_value = cp;
    return t;
  }

  // Reads a run of digits (in `base`) and underscores into `digits`.
  // Returns false if an underscore is misplaced (leading/trailing).
  bool digit_run(std::string& digits, int base) {
    bool ok = true;
    bool any = false;
    char last = '\0';
    for (;;) {
      char c = peek();
      bool digit = base == 16 ? is_hex(c) : base == 2 ? (c == '0' || c == '1') : is_digit(c);
      if (digit) {
        digits += c;
        any = true;
      } else if (c == '_') {
        if (!any) ok = false;
      } else {
        break;
      }
      last = c;
      advance();
    }
    if (last == '_') ok = false;
    return ok;
  }

  Token number(std::size_t start, SourceLoc at) {
    std::string digits;
    bool ok = true;
    int base = 10;
    bool is_double = false;
    if (peek() == '0' && (peek(1) == 'x' || peek(1) == 'X' || peek(1) == 'b' || peek(1) == 'B')) {
      base = (peek(1) == 'x' || peek(1) == 'X') ? 16 : 2;
      advance();
      advance();
      ok = digit_run(digits, base) && !digits.empty();
    } else {
      if (peek() != '.') ok = digit_run(digits, 10);
      if (peek() == '.' && is_digit(peek(1))) {
        is_double = true;
        digits += '.';
        advance();
        ok = digit_run(digits, 10) && ok;
      }
      if (peek() == 'e' || peek() == 'E') {
        char s = peek(1);
        if (is_digit(s) || ((s == '+' || s == '-') && is_digit(peek(2)))) {
          is_double = true;
          digits += 'e';
          advance();
          if (peek() == '+' || peek() == '-') {
            digits += peek();
            advance();
          }
          ok = digit_run(digits, 10) && ok;
        }
      }
    }

    bool long_suffix = false;
    if (peek() == 'L') {
      long_suffix = true;
      advance();
    }
    if (is_ident_char(peek()) || (peek() == '.' && is_digit(peek(1)))) {
      while (is_ident_char(peek()) || (peek() == '.' && is_digit(peek(1)))) advance();
      return error_token(start, at,
                         std::format("invalid number literal '{}'", src_.substr(start, pos_ - start)));
    }
    if (!ok) return error_token(start, at, std::format("malformed number literal '{}'",
                                                       src_.substr(start, pos_ - start)));

    Token t = make(Tk::IntLit, start, at);
    if (is_double) {
      if (long_suffix) return error_token(start, at, "a floating-point literal cannot have an 'L' suffix");
      double v = 0.0;
      auto [ptr, ec] = std::from_chars(digits.data(), digits.data() + digits.size(), v);
      if (ec == std::errc::result_out_of_range) {
        // Underflow to zero is fine (negative exponent); overflow is not.
        auto epos = digits.find('e');
        if (epos != std::string::npos && digits[epos + 1] == '-') {
          v = 0.0;
        } else {
          return error_token(start, at, "floating-point literal is out of range");
        }
      } else if (ec != std::errc() || ptr != digits.data() + digits.size()) {
        return error_token(start, at, "malformed number literal");
      }
      t.kind = Tk::DoubleLit;
      t.double_value = v;
      return t;
    }
    uint64_t v = 0;
    for (char d : digits) {
      uint64_t dv = static_cast<uint64_t>(digit_value(d));
      if (v > (UINT64_MAX - dv) / static_cast<uint64_t>(base))
        return error_token(start, at, "integer literal is too large");
      v = v * static_cast<uint64_t>(base) + dv;
    }
    t.int_value = v;
    t.long_suffix = long_suffix;
    return t;
  }

  std::string_view src_;
  Diagnostics& diags_;
  uint32_t file_id_ = 0;
  std::size_t pos_ = 0;
  uint32_t line_ = 1;
  uint32_t col_ = 1;
  bool nl_before_ = false;
};

}  // namespace

std::vector<Token> lex(std::string_view src, Diagnostics& diags, uint32_t file_id) {
  return Lexer(src, diags, file_id).run();
}

std::string_view tk_name(Tk k) {
  switch (k) {
    case Tk::Eof: return "end of file";
    case Tk::Error: return "invalid token";
    case Tk::Ident: return "identifier";
    case Tk::IntLit: return "integer literal";
    case Tk::DoubleLit: return "floating-point literal";
    case Tk::StringLit: return "string literal";
    case Tk::CharLit: return "character literal";
    case Tk::KwFun: return "'fun'";
    case Tk::KwVal: return "'val'";
    case Tk::KwVar: return "'var'";
    case Tk::KwIf: return "'if'";
    case Tk::KwElse: return "'else'";
    case Tk::KwWhile: return "'while'";
    case Tk::KwDo: return "'do'";
    case Tk::KwFor: return "'for'";
    case Tk::KwIn: return "'in'";
    case Tk::KwReturn: return "'return'";
    case Tk::KwBreak: return "'break'";
    case Tk::KwContinue: return "'continue'";
    case Tk::KwWhen: return "'when'";
    case Tk::KwTrue: return "'true'";
    case Tk::KwFalse: return "'false'";
    case Tk::KwIs: return "'is'";
    case Tk::KwAs: return "'as'";
    case Tk::KwNull: return "'null'";
    case Tk::KwClass: return "'class'";
    case Tk::KwObject: return "'object'";
    case Tk::KwInterface: return "'interface'";
    case Tk::KwThis: return "'this'";
    case Tk::KwSuper: return "'super'";
    case Tk::KwThrow: return "'throw'";
    case Tk::KwTry: return "'try'";
    case Tk::KwPackage: return "'package'";
    case Tk::KwTypealias: return "'typealias'";
    case Tk::KwTypeof: return "'typeof'";
    case Tk::LParen: return "'('";
    case Tk::RParen: return "')'";
    case Tk::LBrace: return "'{'";
    case Tk::RBrace: return "'}'";
    case Tk::LBracket: return "'['";
    case Tk::RBracket: return "']'";
    case Tk::Comma: return "','";
    case Tk::Semi: return "';'";
    case Tk::Colon: return "':'";
    case Tk::ColonColon: return "'::'";
    case Tk::Dot: return "'.'";
    case Tk::DotDot: return "'..'";
    case Tk::DotDotLt: return "'..<'";
    case Tk::Arrow: return "'->'";
    case Tk::Question: return "'?'";
    case Tk::QuestionDot: return "'?.'";
    case Tk::Elvis: return "'?:'";
    case Tk::At: return "'@'";
    case Tk::Plus: return "'+'";
    case Tk::Minus: return "'-'";
    case Tk::Star: return "'*'";
    case Tk::Slash: return "'/'";
    case Tk::Percent: return "'%'";
    case Tk::PlusPlus: return "'++'";
    case Tk::MinusMinus: return "'--'";
    case Tk::Bang: return "'!'";
    case Tk::AndAnd: return "'&&'";
    case Tk::OrOr: return "'||'";
    case Tk::Assign: return "'='";
    case Tk::PlusAssign: return "'+='";
    case Tk::MinusAssign: return "'-='";
    case Tk::StarAssign: return "'*='";
    case Tk::SlashAssign: return "'/='";
    case Tk::PercentAssign: return "'%='";
    case Tk::EqEq: return "'=='";
    case Tk::NotEq: return "'!='";
    case Tk::EqEqEq: return "'==='";
    case Tk::NotEqEq: return "'!=='";
    case Tk::Lt: return "'<'";
    case Tk::Gt: return "'>'";
    case Tk::Le: return "'<='";
    case Tk::Ge: return "'>='";
  }
  return "token";
}

}  // namespace kit::front
