// Error values (docs/design/errors.md §2): `error object`, `error class` and
// `error set` declarations, fallible functions, `try` / `catch`, and errors as
// ordinary values.

#include "support.h"

namespace {

constexpr std::string_view kDecls = R"(import kit.collection.*; import kit.core.*;
error object Missing
error object Denied
error class Timeout(val ms: Int)
error set FsError = { Missing, Denied }
error set NetError = { FsError, Timeout }

fun read(k: Int): FsError!Int {
  if (k == 1) return Missing
  if (k == 2) return Denied
  return k * 10
}

fun net(k: Int): NetError!Int {
  if (k == 3) return Timeout(250)
  return try read(k)
}

fun name(e: NetError): String = when (e) {
  is Timeout -> "timeout ${e.ms}"
  is Missing -> "notfound"
  is Denied -> "denied"
}
)";

std::string program(std::string_view rest) { return std::string(kDecls) + std::string(rest); }

bool rejects(std::string_view rest, std::string_view message) { return contains(compile_err(program(rest)), message); }

}  // namespace

TEST(errors_across_files) {
  CHECK_EQ(run_files_int({{"a.k", "error object Gone\nerror set Fail = { Gone }\nfun f(k: Int): !Int = if (k > 0) k else try g()\n"
                                  "fun g(): Fail!Int = Gone\n"},
                          {"b.k", "fun main(): Int = try f(0) catch { is Gone -> 7 }\n"}}),
           7);
}

TEST(errors_missing_try_is_an_error) {
  CHECK(rejects("fun main() { val x = read(1) }", "'read' can fail; handle the error with 'try'"));
  CHECK(rejects("fun main() { println(\"${read(1)}\") }", "'read' can fail"));
  CHECK(rejects("val g = read(1)\nfun main() {}", "'read' can fail"));
  CHECK(rejects("fun main() { val f: (Int) -> FsError!Int = { k -> k }\n val x = f(1) }",
                "this function value can fail"));
  CHECK(rejects("class C { var p: Int = 0 }\nfun main() { C().p = read(1) }", "'read' can fail"));
}

TEST(errors_try_needs_a_fallible_context_and_call) {
  CHECK(rejects("fun main() { val x = try read(1) }", "'try' cannot propagate an error out of 'main'"));
  CHECK(rejects("fun main() { val f: (Int) -> Int = { k -> try read(k) } }",
                "'try' cannot propagate an error out of this lambda"));
  CHECK(rejects("class C { val x = try read(1) }\nfun main() {}", "'try' cannot propagate"));
  CHECK(rejects("fun main() { val y = 1\n val x = try? y }", "'try' must be applied to a call"));
  CHECK(rejects("fun g(): Int = 1\nfun main() { val x = try? g() }", "'try' needs a call that can fail"));
  CHECK(rejects("fun main() { try { } }", "needs at least one 'catch (e: SomeException)' clause"));
}

TEST(errors_catch_and_when_are_exhaustive) {
  CHECK(rejects("fun main() { val x = try read(1) catch { is Missing -> 1 } }", "'catch' does not handle Denied"));
  CHECK(rejects("fun main() { val x = try net(1) catch { is FsError -> 1 } }", "'catch' does not handle Timeout"));
  CHECK(rejects("fun f(e: FsError): Int = when (e) { is Missing -> 1 }\nfun main() {}", "must be exhaustive"));
  CHECK(rejects("fun main() { val x = try read(1) catch { is Int -> 1\n else -> 2 } }",
                "'catch' branches test error types, not Int"));
  CHECK(rejects("fun main() { val x = try read(1) catch { is Timeout -> 1\n else -> 2 } }",
                "Timeout is not in the error set of this call"));
  CHECK(rejects("fun main() { val x: Int = try read(1) catch { else -> \"a\" } }", "type mismatch"));
}

// What `catch` cannot tell the errors of gets one diagnostic.
TEST(errors_catch_on_an_infallible_call) {
  auto err = compile_err("import kit.core.*; fun f(): !Int = 1\nfun main() { val x = try f() catch { is Error -> 2 } }");
  CHECK(contains(err, "'catch' needs a call that can fail, and 'f' cannot"));
  CHECK_EQ(count_of(err, "error:"), 1u);
}

TEST(errors_declarations_are_checked) {
  CHECK(rejects("class X : Error()\nfun main() {}", "cannot inherit from error type 'kit.core.Error'"));
  CHECK(rejects("class X : Missing\nfun main() {}", "cannot inherit from error type 'Missing'"));
  CHECK(rejects("error class X(val a: Int) : Error\nfun main() {}", "errors cannot implement traits"));
  CHECK(rejects("error object X : Error\nfun main() {}", "errors cannot implement traits"));
  CHECK(rejects("open error class X(val a: Int)\nfun main() {}", "'open' is not supported"));
  CHECK(rejects("error set A = { B }\nerror set B = { A, Missing }\nfun main() {}", "error set 'A' refers to itself"));
  CHECK(rejects("error set A = { Int }\nfun main() {}", "'Int' is not an error type"));
  CHECK(rejects("error set A = { }\nfun main() {}", "at least one member"));
  CHECK(rejects("fun main() { val x = Missing() }", "'Missing' is an error object"));
  CHECK(rejects("fun main() { val a: Any = 1\n val x = a as? FsError }", "cannot cast to an error set"));
  CHECK(rejects("operator fun Int.plus(o: Int): !Int = 1\nfun main() {}", "expected"));
  CHECK(rejects("@Test\nfun t(): !Unit {}\nfun main() {}", "a '@Test' function cannot be fallible"));
}

TEST(errors_sets_of_returns_and_overrides_are_checked) {
  CHECK(rejects("fun f(): Missing!Int = Denied\nfun main() {}", "cannot return Denied"));
  CHECK(rejects("fun f(): Missing!Int = try read(1)\nfun main() {}", "'try' can propagate Denied"));
  CHECK(rejects("fun g(k: Int): !Int = try read(k)\nfun f(): Missing!Int = try g(1)\nfun main() {}",
                "can propagate Denied"));
  CHECK(rejects("trait S { fun f(): Missing!Int }\nclass C : S { override fun f(): FsError!Int = 1 }\nfun main() {}",
                "can fail with Denied"));
  CHECK(rejects("trait S { fun f(): Missing!Int }\nclass C : S { override fun f(): !Int = Denied }\nfun main() {}",
                "can fail with Denied"));
  CHECK(rejects("trait S { fun f(): Int }\nclass C : S { override fun f(): FsError!Int = 1 }\nfun main() {}",
                "which cannot fail"));
  CHECK(rejects("trait B { fun f(): FsError!Int = 1 }\nclass D : B { override fun f(): Int = 7 }\nfun main() {}",
                "it must be fallible too"));
  CHECK(rejects("trait B { fun f(): Int = 7 }\ntrait I { fun f(): FsError!Int }\nclass D : B, I\nfun main() {}",
                "it must be fallible too"));
  CHECK(rejects("trait S { fun f(): !Int }\nfun main() {}", "cannot infer its errors"));
  CHECK(rejects("fun run(f: () -> !Int) {}\nfun main() {}", "needs a declared error set"));
  CHECK(rejects("fun a(k: Int): !Int { val x = try a(k) catch { else -> 1 }\n return x }\nfun main() {}",
                "inside the recursion that infers them"));
}
