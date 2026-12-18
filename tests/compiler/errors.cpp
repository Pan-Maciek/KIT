// Error values (docs/design/errors.md §2): `error object`, `error class` and
// `error set` declarations, fallible functions, `try` / `catch`, and errors as
// ordinary values. The compile-error cases are in tests/diagnostics/ErrorsTest.kit.

#include "support.h"

TEST(errors_across_files) {
  CHECK_EQ(run_files_int({{"a.kit", "error object Gone\nerror set Fail = { Gone }\nfun f(k: Int): !Int = if (k > 0) k else try g()\n"
                                  "fun g(): Fail!Int = Gone\n"},
                          {"b.kit", "fun main(): Int = try f(0) catch { is Gone -> 7 }\n"}}),
           7);
}
