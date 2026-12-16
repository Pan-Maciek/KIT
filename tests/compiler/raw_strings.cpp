#include "compiler/support.h"

TEST(front_raw_string_errors) {
  auto err = [](std::string_view body) { return compile_err("fun f() = " + std::string(body)); };
  const char* indent = "must start with the same whitespace";
  std::string text = err("\"\"\"\n    ok\n  left\n    \"\"\"");
  CHECK(contains(text, "t.k:3:1: error"));
  CHECK(contains(text, indent));
  // Tabs and spaces do not match, and a line that starts with a hole counts.
  CHECK(contains(err("\"\"\"\n\ta\n  \"\"\""), indent));
  CHECK(contains(err("\"\"\"\n\t\n  \"\"\""), indent));
  CHECK(contains(err("$\"\"\"\n${1}\n  \"\"\""), indent));
  text = err("$\"\"\"\n  ${1} a\n b\n  \"\"\"");
  CHECK(contains(text, "t.k:3:1: error"));

  CHECK(contains(err("\"\"\"text"), "unterminated raw string"));
  CHECK(contains(err("\"\"\"text\n\"\"\""), "unterminated raw string"));
  CHECK(contains(err("\"\"\"\ntext\n"), "unterminated raw string"));
  CHECK(contains(err("\"\"\"\n  text\"\"\""), "must be on their own line"));
  CHECK(contains(err("\"\"\"\n  a \"\"\" b\n  \"\"\""), "must be on their own line"));
  CHECK(contains(err("\"\"\"a\"\"\"\""), "too many quotes"));
  CHECK(contains(err("\"\"\"\n  a\n  \"\"\"\""), "too many quotes"));
  CHECK(contains(err("$\"hi\""), "needs three or more quotes"));
  CHECK(contains(err("$x"), "unexpected character '$'"));
  CHECK(contains(err("$\"\"\"$x\"\"\""), "unresolved reference 'x'"));
  CHECK(contains(err("$\"\"\"${1\n"), "unterminated"));
  CHECK(contains(err("\"\"\"\xff\"\"\""), "not valid UTF-8"));
}
