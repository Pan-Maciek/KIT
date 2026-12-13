#pragma once

#include "../../src/ir/lexer.h"

#include <string_view>
#include <vector>

namespace kit {

enum class Tok {
  Ident,
  Reg,
  Number,
  Colon,
  Comma,
  LParen,
  RParen,
  Equals,
  Bang,
  Less,
  Greater,
  Question,
  Dot,
  Arrow,
  LBracket,
  RBracket,
  String,
  Newline,
  Eof,
  Error,
};

struct Token {
  Tok kind;
  std::string_view text;
  int line;
  int col;
};

// Tokenizes IR source. Lex errors produce a final `Tok::Error` token whose `text` is the message.
std::vector<Token> tokenize(std::string_view src);
std::string_view tok_name(Tok t);

}  // namespace kit
