#include "compiler/support.h"

TEST(front_array_view_errors) {
  std::string e = compile_err(R"(
fun main() {
    val i = ImmutableArray<Int>(3)
    val v: ReadOnlyArray<Int> = i
    i[0] = 1
    v[0] += 1
    val m: Array<Int> = v
    val n: ImmutableArray<Int> = Array<Int>(1)
    i.unsafeFreeze()
    val r = ReadOnlyArray<Int>(1)
}
)");
  CHECK(contains(e, "cannot assign to an element of ImmutableArray<Int>"));
  CHECK(contains(e, "cannot assign to an element of ReadOnlyArray<Int>"));
  CHECK(contains(e, "expected Array<Int>, found ReadOnlyArray<Int>"));
  CHECK(contains(e, "expected ImmutableArray<Int>, found Array<Int>"));
  CHECK(contains(e, "'unsafeFreeze' needs an Array"));
  CHECK(contains(e, "'ReadOnlyArray' cannot be constructed"));
}
