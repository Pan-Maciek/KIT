#pragma once

// Lexer for .k source (Kotlin-like syntax).

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "front/diag.h"

namespace kit::front {

enum class Tk : uint8_t {
  Eof,
  Error,  // a lexical error that has already been reported
  Ident,
  IntLit,     // value in Token::int_value (magnitude); Token::long_suffix for `L`
  DoubleLit,  // value in Token::double_value
  StringLit,  // decoded bytes in Token::str_value
  CharLit,    // Unicode code point in Token::char_value

  // Hard keywords (Kotlin's list; the unsupported ones are reported by the parser).
  KwFun, KwVal, KwVar, KwIf, KwElse, KwWhile, KwDo, KwFor, KwIn, KwReturn, KwBreak,
  KwContinue, KwWhen, KwTrue, KwFalse, KwIs, KwAs, KwNull, KwClass, KwObject, KwInterface,
  KwThis, KwSuper, KwThrow, KwTry, KwPackage, KwTypealias, KwTypeof,

  // Punctuation and operators.
  LParen, RParen, LBrace, RBrace, LBracket, RBracket, Comma, Semi, Colon, ColonColon, Dot,
  DotDot, DotDotLt, Arrow, Question, QuestionDot, Elvis, At,
  Plus, Minus, Star, Slash, Percent, PlusPlus, MinusMinus, Bang, AndAnd, OrOr,
  Assign, PlusAssign, MinusAssign, StarAssign, SlashAssign, PercentAssign,
  EqEq, NotEq, EqEqEq, NotEqEq, Lt, Gt, Le, Ge,
};

struct Token {
  Tk kind = Tk::Eof;
  std::string_view text;  // the source spelling
  SourceLoc loc;
  bool nl_before = false;     // a line break separates this token from the previous one
  bool long_suffix = false;   // IntLit with `L`
  uint64_t int_value = 0;     // IntLit magnitude (literals are never negative)
  double double_value = 0.0;  // DoubleLit
  uint32_t char_value = 0;    // CharLit: Unicode scalar value
  std::string str_value;      // StringLit: decoded UTF-8 bytes
};

// Tokenizes the whole input; the result always ends with Tk::Eof.
// Lexical errors are reported to `diags` and appear as Tk::Error tokens.
std::vector<Token> lex(std::string_view src, Diagnostics& diags, uint32_t file_id = 0);

// Human-readable token kind for messages, e.g. "'('" or "identifier".
std::string_view tk_name(Tk k);

}  // namespace kit::front
