#include "front/compile.h"

#include <format>

#include "front/lexer.h"
#include "front/lower.h"
#include "front/parser.h"
#include "front/sema.h"
#include "ir/verifier.h"

namespace kit::front {

CompileResult compile(std::span<const SourceFile> files) {
  CompileResult result;
  Diagnostics diags;
  auto finish = [&] {
    result.diagnostics = diags.all();
    result.error_text = diags.format_all();
    return std::move(result);
  };

  Program program;
  program.file = std::make_unique<File>();
  for (const SourceFile& sf : files) {
    uint32_t fid = diags.add_file(sf.filename);
    std::vector<Token> tokens = lex(sf.source, diags, fid);
    std::unique_ptr<File> parsed = parse(tokens, diags);
    for (auto& g : parsed->globals) program.file->globals.push_back(std::move(g));
    for (auto& c : parsed->classes) program.file->classes.push_back(std::move(c));
    for (auto& f : parsed->funs) program.file->funs.push_back(std::move(f));
  }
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

CompileResult compile(std::string_view source, std::string_view filename) {
  SourceFile sf{std::string(filename), std::string(source)};
  return compile(std::span<const SourceFile>(&sf, 1));
}

}  // namespace kit::front
