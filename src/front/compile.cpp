#include "front/compile.h"

#include <format>

#include "front/kitc.h"
#include "front/lexer.h"
#include "front/lower.h"
#include "front/parser.h"
#include "front/sema.h"
#include "ir/verifier.h"
#include "stdlib_embedded.h"

namespace kit::front {

CompileResult compile(std::span<const SourceFile> files) {
  if (const Module* kitc = kitc_module()) return compile_with_kitc(*kitc, files);
  CompileResult result;
  Diagnostics diags;
  auto finish = [&] {
    result.diagnostics = diags.all();
    result.error_text = diags.format_all();
    return std::move(result);
  };

  Program program;
  program.file = std::make_unique<File>();
  auto add_source = [&](std::string_view filename, std::string_view source) {
    uint32_t fid = diags.add_file(std::string(filename));
    std::vector<Token> tokens = lex(source, diags, fid);
    std::unique_ptr<File> parsed = parse(tokens, diags);
    for (auto& g : parsed->globals) program.file->globals.push_back(std::move(g));
    for (auto& c : parsed->classes) program.file->classes.push_back(std::move(c));
    for (auto& f : parsed->funs) program.file->funs.push_back(std::move(f));
  };
  for (const EmbeddedStdFile& sf : kStdlibFiles) add_source(sf.filename, sf.source);
  program.num_stdlib_files = static_cast<uint32_t>(std::size(kStdlibFiles));
  for (const SourceFile& sf : files) add_source(sf.filename, sf.source);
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
