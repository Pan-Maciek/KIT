// Front-end tests: lexer, parser, checker diagnostics, and .kit programs run
// end to end (compile -> verify -> run). Every successful compile also
// asserts that the IR verifier accepted the lowered module.

#pragma once

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <unistd.h>
#include <vector>

#include "support/compile_helper.h"
#include "image/image.h"
#include "ir/printer.h"
#include "test.h"
#include "vm/vm.h"
#include <algorithm>

using namespace kit;

namespace compiler_tests {

// Compiles and requires success (and a verifier-clean module).
inline Module compile_ok(std::string_view src) {
  auto r = compile(src, "t.kit");
  if (!r.ok()) std::println(stderr, "  {}", r.error_text);
  CHECK(!r.verifier_failed);
  REQUIRE(r.ok());
  return std::move(*r.module);
}

// Compiles and requires failure; returns the formatted diagnostics.
inline std::string compile_err(std::string_view src) {
  auto r = compile(src, "t.kit");
  CHECK(!r.verifier_failed);
  if (r.ok()) std::println(stderr, "  expected a compile error, but this compiled:\n{}", src);
  REQUIRE(!r.ok());
  return r.error_text;
}

inline bool contains(std::string_view hay, std::string_view needle) {
  bool ok = hay.find(needle) != std::string_view::npos;
  if (!ok) std::println(stderr, "  '{}' not found in:\n{}", needle, hay);
  return ok;
}

inline std::size_t count_of(std::string_view hay, std::string_view needle) {
  std::size_t n = 0;
  for (std::size_t at = hay.find(needle); at != std::string_view::npos; at = hay.find(needle, at + 1)) ++n;
  return n;
}

inline Value run(std::string_view src, std::string_view fn = "main", std::vector<Value> args = {}) {
  Module m = compile_ok(src);
  Vm vm(m);
  auto r = vm.call(fn, args);
  if (!r) std::println(stderr, "  runtime error: {}", r.error());
  REQUIRE(r.has_value());
  return *r;
}

inline int32_t run_int(std::string_view src, std::vector<Value> args = {}) {
  Value v = run(src, "main", std::move(args));
  CHECK(v.type == Type::i32());
  return v.as_i32();
}

inline int64_t run_long(std::string_view src) {
  Value v = run(src);
  CHECK(v.type == Type::i64());
  return v.as_i64();
}

inline double run_double(std::string_view src) {
  Value v = run(src);
  CHECK(v.type == Type::f64());
  return v.as_f64();
}

inline bool run_bool(std::string_view src) {
  Value v = run(src);
  CHECK(v.type == Type::bool_());
  return v.as_bool();
}

inline std::string run_output(std::string_view src, std::string_view fn = "main", std::vector<Value> args = {}) {
  Module m = compile_ok(src);
  Vm vm(m);
  std::string out;
  vm.capture_output = &out;
  auto r = vm.call(fn, args);
  if (!r) std::println(stderr, "  runtime error: {}", r.error());
  REQUIRE(r.has_value());
  return out;
}

inline std::string runtime_error(std::string_view src) {
  Module m = compile_ok(src);
  Vm vm(m);
  auto r = vm.call("main", {});
  REQUIRE(!r.has_value());
  return r.error();
}

inline std::string read_program(const std::string& path) {
  std::FILE* fp = std::fopen(path.c_str(), "rb");
  if (!fp) std::println(stderr, "  cannot open {}", path);
  REQUIRE(fp != nullptr);
  std::string src;
  char buf[4096];
  std::size_t n;
  while ((n = std::fread(buf, 1, sizeof buf, fp)) > 0) src.append(buf, n);
  std::fclose(fp);
  return src;
}

inline std::string read_example(const char* name) {
  return read_program(std::string(KIT_EXAMPLES_DIR) + "/" + name);
}

inline std::string read_fixture(const char* name) {
  return read_program(std::string(KIT_SOURCE_DIR) + "/tests/data/programs/" + name);
}

inline Module without_std(Module m) {
  const Module& s = std_module_part();
  std::erase_if(m.functions, [&](const Function& f) { return s.find(f.name + f.sig()) != nullptr; });
  std::erase_if(m.classes, [&](const ClassInfo& c) { return s.find_class(c.name) != nullptr; });
  std::erase_if(m.globals, [&](const GlobalInfo& g) { return s.find_global(g.name) != nullptr; });
  return m;
}

inline CompileResult compile_files(std::vector<SourceFile> files) { return compile(std::span<const SourceFile>(files)); }

inline int32_t run_files_int(std::vector<SourceFile> files) {
  auto r = compile_files(std::move(files));
  if (!r.ok()) std::println(stderr, "  {}", r.error_text);
  CHECK(!r.verifier_failed);
  REQUIRE(r.ok());
  Vm vm(*r.module);
  auto v = vm.call("main", {});
  if (!v) std::println(stderr, "  runtime error: {}", v.error());
  REQUIRE(v.has_value());
  return v->as_i32();
}

inline std::string files_err(std::vector<SourceFile> files) {
  auto r = compile_files(std::move(files));
  CHECK(!r.verifier_failed);
  REQUIRE(!r.ok());
  return r.error_text;
}

inline CompileResult compile_mods(std::vector<SourceFile> files, std::vector<ModuleSpec> mods) {
  return compile(std::span<const SourceFile>(files), std::span<const ModuleSpec>(mods));
}

}  // namespace compiler_tests

using namespace compiler_tests;
