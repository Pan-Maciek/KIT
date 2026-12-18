// Error-set polymorphism (docs/design/errors.md §2.4): `error E` type
// parameters, `{}` and the collapse of `{}!T` to `T`, inferring E from lambdas
// and function values, and `Result<T, E>`. Diagnostics live in
// tests/diagnostics/ErrorPolyDiagnosticsTest.kit.

#include "support.h"

namespace {

constexpr std::string_view kDecls = R"(import kit.collection.*; import kit.core.*; import kit.io.*; import kit.text.*;
error object Missing
error object Denied
error class Timeout(val ms: Int)
error set FsError = { Missing, Denied }

fun read(k: Int): FsError!Int {
  if (k == 1) return Missing
  if (k == 2) return Denied
  return k * 10
}

fun list(a: Int, b: Int): ArrayList<Int> {
  val xs = ArrayList<Int>()
  xs.add(a)
  xs.add(b)
  return xs
}

fun show(xs: List<Int>): String {
  var s = ""
  for (i in 0..<xs.size()) s = s + " " + xs.get(i).toString()
  return s
}

fun show(xs: List<String>): String {
  var s = ""
  for (i in 0..<xs.size()) s = s + " " + xs.get(i)
  return s
}

fun name(e: FsError): String = when (e) {
  is Missing -> "notfound"
  is Denied -> "denied"
}
)";

std::string program(std::string_view rest) { return std::string(kDecls) + std::string(rest); }

}  // namespace

// Error arguments are erased: one body serves all, with no IR type parameter.
TEST(errors_poly_error_parameters_are_erased) {
  Module m = compile_ok(program(R"(
struct Box<T, error E>(val value: T?, val err: E?)
fun <T, error E = {}> boxed(f: () -> E!T): E!Box<T, E> = Box<T, E>(try f(), null)
fun main() { println(boxed<Int, {}> { 1 }.value) }
)"));
  const Function* boxed = m.find("boxed");
  REQUIRE(boxed);
  REQUIRE(boxed->type_params.size() == 1);
  CHECK_EQ(boxed->type_params.front().name, "T");
  const StructInfo* box = m.find_struct("Box");
  REQUIRE(box);
  REQUIRE(box->type_params.size() == 1);
  CHECK_EQ(box->type_params.front().name, "T");
}
