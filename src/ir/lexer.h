#pragma once

#include <string_view>
#include <vector>

namespace kit {

enum class Tok {
  Ident,    // fun, end, regs, labels, opcode mnemonics (may contain '.'), true/false/inf/nan
  Reg,      // %name   (text excludes the '%')
  Number,   // -12, 3.5, 1e-9, -inf  (interpreted by the parser per expected type)
  Colon,
  Comma,
  LParen,
  RParen,
  Equals,
  Bang,
  Less,     // '<'  (in types: ref<Node>)
  Greater,  // '>'
  LBracket, // '['  (in types: ref<i32[]>)
  RBracket, // ']'
  Question, // '?'  (in types: ref<Node?>, ref?)
  Dot,      // '.'  after type arguments: Box<T>.value, List<T>.get (elsewhere '.' is part of an identifier)
  Arrow,    // '->' (in function types: fn<(i32) -> i32>)
  String,   // "..."  text = the raw characters between the quotes, escapes not decoded
  Newline,  // one or more line breaks; instructions are line-oriented
  Eof,
  Error,    // text holds the message
};

struct Token {
  Tok kind;
  std::string_view text;
  int line;
  int col;
};

// Tokenizes the whole input. `;` starts a comment to end of line.
// On a lexical error the last token is a Tok::Error.
std::vector<Token> tokenize(std::string_view src);

// Whether `s` is exactly one IR identifier: `[module]a.b.Name::member`, where
// the `[module]` prefix and the `::` parts are optional.
bool is_ir_identifier(std::string_view s);

std::string_view tok_name(Tok t);

}  // namespace kit
