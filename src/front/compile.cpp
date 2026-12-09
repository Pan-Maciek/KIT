#include "front/compile.h"

#include <format>

#include "front/lexer.h"
#include "front/lower.h"
#include "front/parser.h"
#include "front/sema.h"
#include "ir/verifier.h"

namespace kit::front {

CompileResult compile(std::string_view source, std::string_view filename) {
  CompileResult result;
  Diagnostics diags{std::string(filename)};
  auto finish = [&] {
    result.diagnostics = diags.all();
    result.error_text = diags.format_all();
    return std::move(result);
  };

  std::vector<Token> tokens = lex(source, diags);
  Program program;
  program.file = parse(tokens, diags);
  // Type errors in a file with syntax errors are mostly noise: stop here.
  if (diags.has_errors()) return finish();
  if (!check_program(program, diags)) return finish();

  std::optional<Module> m = lower_program(program, diags);
  if (!m) return finish();

  std::vector<std::string> errors = verify(*m);
  if (!errors.empty()) {
    result.verifier_failed = true;
    for (const auto& e : errors) diags.error({}, std::format("internal compiler error: invalid IR: {}", e));
    return finish();
  }
  result.module = std::move(m);
  return finish();
}

}  // namespace kit::front
