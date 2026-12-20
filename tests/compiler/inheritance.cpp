#include "compiler/support.h"

// The inheritance, cast and type-test inference diagnostics are in
// tests/diagnostics/InheritanceDiagnosticsTest.kit.

TEST(front_type_test_generic_sealed_exhaustive) {
  // A generic implementor counts as the instance its supertype fixes, even when
  // no branch names that instance yet; an implementor whose type argument the
  // subject does not fix needs an `else`.
  const char* src = R"kit(
    sealed trait Outcome<T> {
      fun isOk(): Boolean = this is Ok
      fun tag(): Int = when (this) {
        is Ok -> 1
        is Mid -> 2
        is Fail -> 3
      }
    }
    class Ok<T>(val value: T) : Outcome<T>
    class Fail<T>(val message: String) : Outcome<T>
    sealed trait Mid<T> : Outcome<T>
    class Leaf<T>(val v: T) : Mid<T>

    fun probe(o: Outcome<Int>): Int = when (o) {
      is Ok -> o.value
      is Leaf -> o.v + 100
      is Fail -> -1
    }
    fun probeAll(o: Outcome<Int>): Int = when (o) {
      is Ok -> 1
      is Mid -> 2
      is Fail -> 3
    }
    fun main(): Int {
      val l: Outcome<Int> = Leaf(5)
      return probe(l) + probeAll(l) * 1000 + (if (l.isOk()) 1 else 0) + Ok(2).tag() * 0
    }
  )kit";
  CHECK_EQ(run_int(src), 2105);
}

TEST(front_type_test_infers_parameter_inside_struct) {
  const char* src = R"kit(
    struct Wrapped<T>(val value: T)
    sealed trait Result<T>
    class Hit<T>(val value: T) : Result<Wrapped<T>>
    class Miss<T> : Result<T>

    fun read(x: Result<Wrapped<Int>>): Int = when (x) {
      is Hit -> x.value
      is Miss -> -1
    }
    fun main(): Int = read(Hit(42))
  )kit";
  CHECK_EQ(run_int(src), 42);
}
