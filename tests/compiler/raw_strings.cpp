#include "compiler/support.h"

// Raw-string diagnostics live in tests/diagnostics/RawStringsDiagnosticsTest.kit; a Kit
// String cannot hold the invalid UTF-8 this case needs.
TEST(front_raw_string_invalid_utf8) {
  CHECK(contains(compile_err("fun f() = \"\"\"\xff\"\"\""), "not valid UTF-8"));
}
