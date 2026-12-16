#include "compiler/support.h"

TEST(front_type_test_inference_errors) {
  // Where the subject's type does not determine every type argument, or
  // there is no subject at all, the test is an error: nothing is guessed.
  const char* decls = R"kit(import kit.core.*;
    sealed trait Outcome<T>
    class Ok<T>(val value: T) : Outcome<T>
    class Fail<T>(val message: String) : Outcome<T>
    class Other
  )kit";
  auto with = [&](std::string_view body) { return std::string(decls) + std::string(body); };
  // A supertype argument the subject does not fix.
  CHECK(contains(compile_err(with(R"kit(
    class Ext<A, B> : Outcome<B>
    fun f(o: Outcome<String>): Int = if (o is Ext) 1 else 0
  )kit")), "cannot infer type argument 'A' of 'Ext' from 'Outcome<String>'"));
  // A parameter the subject fixes two ways (Clash<T> : Two<T, T>).
  CHECK(contains(compile_err(with(R"kit(
    trait Two<X, Y> { val x: X; val y: Y }
    class Clash<T>(val x: T, val y: T) : Two<T, T>
    fun f(o: Two<Int, String>): Int = if (o is Clash) 1 else 0
  )kit")), "the type arguments of 'Clash' do not fit 'Two<Int, String>'"));
  // A fixed supertype argument that the subject contradicts.
  CHECK(contains(compile_err(with(R"kit(
    trait Two<X, Y> { val x: X; val y: Y }
    class IntFirst<T>(val y: T) : Two<Int, T> { override val x: Int = 1 }
    fun f(o: Two<String, String>): Int = if (o is IntFirst) 1 else 0
  )kit")), "the type arguments of 'IntFirst' do not fit 'Two<String, String>'"));
  // Unrelated classes, and `Any`, which every class is a subtype of.
  CHECK(contains(compile_err(with(R"kit(
    fun f(o: Other): Int = if (o is Ok) 1 else 0
  )kit")), "'Ok' is not related to 'Other'"));
  CHECK(contains(compile_err(with(R"kit(
    fun f(o: Any): Int = if (o is Ok) 1 else 0
  )kit")), "cannot infer the type arguments of 'Ok' from 'Any'"));
  // A primitive subject, and a subject-less `when`.
  CHECK(contains(compile_err(with(R"kit(
    fun f(o: Int): Int = if (o is Ok) 1 else 0
  )kit")), "cannot infer the type arguments of 'Ok' from 'Int'"));
  CHECK(contains(compile_err(with(R"kit(
    fun f(): Int = when { is Ok -> 1; else -> 0 }
  )kit")), "there is no subject to take them from"));
  // `as` follows the same rule.
  CHECK(contains(compile_err(with(R"kit(
    fun f(o: Any): Int = if ((o as Fail).message.length > 0) 1 else 0
  )kit")), "cannot infer the type arguments of 'Fail' from 'Any'"));
  // Nothing about the inference changes a sealed `when` that misses a branch.
  CHECK(contains(compile_err(with(R"kit(
    fun f(o: Outcome<Int>): Int = when (o) { is Ok -> 1 }
  )kit")), "'when' expression must be exhaustive"));
  // An explicit list still has to be the right length.
  CHECK(contains(compile_err(with(R"kit(
    fun f(o: Outcome<Int>): Boolean = o is Ok<Int, Int>
  )kit")), "expects 1 type argument, got 2"));
}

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
  CHECK(contains(compile_err(R"kit(
    sealed trait S<T>
    class G<A, B> : S<B>
    class H : S<Int>
    fun f(s: S<Int>): Int = when (s) { is H -> 1 }
  )kit"), "'when' expression must be exhaustive"));
}

TEST(front_inheritance_and_cast_errors) {
  // Only traits may appear in supertype lists; classes are final.
  CHECK(contains(compile_err("class A\nclass B : A"), "cannot inherit from class 'A'; classes are final, use a 'trait'"));
  // Old inheritance syntax and `super` are rejected with clear diagnostics.
  CHECK(contains(compile_err("open class A"), "'open' is not supported"));
  CHECK(contains(compile_err("class A { open fun f() = 1 }"), "'open' is not supported"));
  CHECK(contains(compile_err("abstract class A"), "'abstract' is not supported"));
  CHECK(contains(compile_err("class A { abstract fun f(): Int }"), "'abstract' is not supported"));
  CHECK(contains(compile_err("sealed class A"), "sealed classes are not supported: use 'sealed trait'"));
  CHECK(contains(compile_err("interface I"), "use 'trait' instead of 'interface'"));
  CHECK(contains(compile_err("class A { fun f() = super.missing() }"), "'super' is not supported"));
  CHECK(contains(compile_err("trait A { fun f() = 1 }\nclass B : A { override fun f() = super.f() }"),
                 "'super' is not supported"));
  // Trait methods need `override` to replace a default.
  CHECK(contains(compile_err("trait A { fun f() = 1 }\nclass B : A { fun f() = 2 }"),
                 "implements trait method and needs 'override'"));
  // Override nothing.
  CHECK(contains(compile_err("class A { override fun f() = 1 }"), "'f' overrides nothing"));
  // Return type mismatch on override (including inferred).
  CHECK(contains(compile_err("trait A { fun f() = 1 }\nclass B : A { override fun f() = \"no\" }"),
                 "return type of 'f' is String, expected Int"));
  // Concrete class missing a trait implementation.
  CHECK(contains(compile_err("trait A { fun f(): Int }\nclass B : A"),
                 "does not implement 'A.f'"));
  CHECK(contains(compile_err("trait I { fun f(): Int }\nclass B : I"),
                 "does not implement 'I.f'"));
  // Direct instantiation of a trait.
  CHECK(contains(compile_err("trait I\nfun f() = I()"), "trait 'I' cannot be instantiated"));
  CHECK(contains(compile_err("sealed trait A\nfun f() = A()"), "trait 'A' cannot be instantiated"));
  // Non-exhaustive when on sealed trait (and nullable sealed trait missing null).
  CHECK(contains(compile_err("sealed trait E\nclass A : E\nclass B : E\nfun f(e: E): Int = when (e) { is A -> 1 }"),
                 "must be exhaustive"));
  CHECK(contains(compile_err("sealed trait E\nclass A : E\nfun f(e: E?): Int = when (e) { is A -> 1 }"),
                 "must be exhaustive"));
  // Cycles between traits.
  CHECK(contains(compile_err("trait A : B\ntrait B : A"), "inheritance cycle"));
  // Trait property conflicts and mismatched types.
  CHECK(contains(compile_err("trait A { val x: Int }\nclass B(val x: String) : A"),
                 "property 'x' has type String, but 'A' needs Int"));
  // `is`/`as` on primitives.
  CHECK(contains(compile_err("class A\nfun f(x: Int) = x is A"), "requires a reference operand"));
  CHECK(contains(compile_err("class A\nfun f(x: A) = x as Int"), "A is never Int"));
}
