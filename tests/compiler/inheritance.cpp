#include "compiler/support.h"

TEST(front_traits_dispatch_and_init_order) {
  const char* src = R"kit(
    var log = ""

    trait Animal {
      val name: String
      init {
        log = log + "A:" + name + ";"
      }
      fun speak(): String = "..."
      fun intro(): String = name + ":" + speak()
    }

    class Cat(val name: String) : Animal

    trait Dog : Animal {
      val breed: String
      init {
        log = log + "D:" + breed + ";"
      }
      override fun speak(): String = "woof(...)"
    }

    class Rex(val name: String, val breed: String) : Dog

    trait Puppy : Dog {
      val age: Int
      init {
        log = log + "P;"
      }
    }

    class Pip(val name: String, val breed: String, val age: Int) : Puppy {
      override fun speak(): String = "yip+woof(...)"
    }

    trait Shape {
      val id: Int
      fun area(): Int
      fun tag(): Int = id * 10
    }

    class Rect(val id: Int, val w: Int, val h: Int) : Shape {
      override fun area(): Int = w * h
      override fun tag(): Int = id * 10 + 1
    }

    class Square(val id: Int, val side: Int) : Shape {
      override fun area(): Int = side * side
    }

    fun totalArea(shapes: Array<Shape>): Int {
      var s = 0
      for (sh in shapes) s += sh.area() + sh.tag()
      return s
    }

    fun main(): Int {
      val a: Animal = Cat("Cat")
      val d: Animal = Rex("Rex", "Lab")
      val p: Animal = Pip("Pip", "Pug", 1)
      var ok = 0
      if (a.intro() == "Cat:...") ok += 1
      if (d.intro() == "Rex:woof(...)") ok += 2
      if (p.intro() == "Pip:yip+woof(...)") ok += 4
      if (log == "A:Cat;A:Rex;D:Lab;A:Pip;D:Pug;P;") ok += 8

      val shapes = arrayOf<Shape>(Rect(1, 3, 4), Square(2, 5))
      // Rect: area=12, tag=11; Square: area=25, tag=20 -> 68
      if (totalArea(shapes) == 68) ok += 16

      // Join of sibling implementors yields their common trait.
      val chosen: Shape = if (ok > 0) Rect(3, 2, 2) else Square(4, 3)
      if (chosen.area() == 4) ok += 32

      // Allocate garbage to ensure subclass ref runs survive GC.
      var i = 0
      while (i < 150) {
        val junk = Array<Int>(64)
        junk[0] = i
        i++
      }
      if (p.intro() == "Pip:yip+woof(...)" && d.name == "Rex" && (d as Rex).breed == "Lab" && (p as Pip).age == 1) ok += 64
      return ok
    }
  )kit";
  CHECK_EQ(run_int(src), 127);
}

TEST(front_interfaces_default_methods_and_enums) {
  const char* src = R"kit(
    trait Named {
      fun label(): String
      fun doubled(): String = label() + label()
    }

    trait Weighted : Named {
      fun weight(): Int
    }

    class Item(val title: String, val w: Int) : Weighted {
      override fun label(): String = title
      override fun weight(): Int = w
    }

    enum class Priority(val w: Int) : Weighted {
      Low(1),
      High(10);

      override fun label(): String = name
      override fun weight(): Int = w
    }

    fun sumNamed(xs: Array<Named>): Int {
      var total = 0
      for (x in xs) total += x.doubled().length
      return total
    }

    fun sumWeighted(xs: Array<Weighted>): Int {
      var total = 0
      for (x in xs) total += x.weight() + x.label().length
      return total
    }

    fun main(): Int {
      val item = Item("box", 5)
      val named = arrayOf<Named>(item, Priority.Low, Priority.High)
      val weighted = arrayOf<Weighted>(item, Priority.Low, Priority.High)
      // doubled lengths: "boxbox"=6, "LowLow"=6, "HighHigh"=8 -> 20
      // weighted: (5+3) + (1+3) + (10+4) = 26
      return sumNamed(named) * 100 + sumWeighted(weighted)
    }
  )kit";
  CHECK_EQ(run_int(src), 2026);
}

TEST(front_sealed_classes_exhaustive_when_and_smart_casts) {
  const char* src = R"kit(
    sealed trait Expr
    class Num(val v: Int) : Expr
    sealed trait BinOp : Expr {
      val lhs: Expr
      val rhs: Expr
    }
    class Add(val lhs: Expr, val rhs: Expr) : BinOp
    class Mul(val lhs: Expr, val rhs: Expr) : BinOp

    fun eval(e: Expr): Int = when (e) {
      is Num -> e.v
      is Add -> eval(e.lhs) + eval(e.rhs)
      is Mul -> eval(e.lhs) * eval(e.rhs)
    }

    fun evalOpt(e: Expr?): Int = when (e) {
      null -> -1
      is Num -> e.v
      is BinOp -> eval(e.lhs) + eval(e.rhs)
    }

    sealed trait Outcome
    class Ok(val value: Int) : Outcome
    class Err(val code: Int) : Outcome

    fun unwrap(r: Outcome): Int = when (r) {
      is Ok -> r.value
      is Err -> -r.code
    }

    fun main(): Int {
      val tree: Expr = Mul(Add(Num(2), Num(3)), Num(4))  // (2 + 3) * 4 = 20
      val r1 = eval(tree)
      val r2 = evalOpt(null)                             // -1
      val r3 = evalOpt(Add(Num(7), Num(8)))              // 15
      val r4 = unwrap(Ok(100)) + unwrap(Err(7))          // 93
      return r1 * 10000 + (r2 + 10) * 1000 + r3 * 100 + r4
    }
  )kit";
  CHECK_EQ(run_int(src), 20 * 10000 + 9 * 1000 + 15 * 100 + 93);
}

TEST(front_is_and_as_casts_and_smart_casts) {
  const char* src = R"kit(
    trait Tag
    trait Base { val x: Int }
    class SubA(val x: Int, val a: Int) : Base, Tag
    class SubB(val x: Int, val b: Int) : Base

    fun probe(v: Base?): Int {
      if (v !is SubA) {
        val sb = v as? SubB ?: return -1
        return sb.x + sb.b
      }
      // Smart-cast to non-null SubA after `if (v !is SubA) return`!
      return v.x + v.a
    }

    fun checkAndOr(v: Base?): Int {
      if (v is SubA && v.a > 5) return v.a * 10
      val nullableA: SubA? = v as SubA?
      return nullableA?.a ?: 0
    }

    fun main(): Int {
      val a: Base = SubA(10, 7)
      val b: Base = SubB(20, 3)
      var ok = 0
      if (a is SubA && a is Base && a is Tag && a !is SubB) ok += 1
      if (b is SubB && b !is Tag) ok += 2
      val n: Base? = null
      if (!(n is SubA) && (n is SubA?) && (n as SubA?) == null && (n as? SubA) == null) ok += 4
      if (probe(a) == 17 && probe(b) == 23 && probe(null) == -1) ok += 8
      if (checkAndOr(a) == 70 && checkAndOr(null) == 0) ok += 16
      val castBack = a as SubA
      if (castBack.a == 7) ok += 32
      return ok
    }
  )kit";
  CHECK_EQ(run_int(src), 63);
  CHECK(contains(runtime_error(R"(
    trait A
    class B : A
    class C : A
    fun main(): Int {
      val x: A = B()
      val c = x as C
      return 0
    }
  )"), "cannot cast B to C"));
  CHECK(contains(runtime_error(R"(
    class A
    fun main(): Int {
      val x: A? = null
      val a = x as A
      return 0
    }
  )"), "null reference"));
}

TEST(front_type_test_infers_type_arguments) {
  // `is`, `!is`, `as`, `as?` and `when` take the type arguments of a generic
  // target from the subject's type (Kotlin's rule), including through
  // supertypes that reorder or fix arguments, and nullable subjects.
  const char* src = R"kit(
    sealed trait Outcome<T>
    class Ok<T>(val value: T) : Outcome<T>
    class Fail<T>(val message: String) : Outcome<T>

    trait Shape<T> { fun get(): T }
    class Box<T>(val v: T) : Shape<T> { override fun get(): T = v }
    trait Two<X, Y> { val x: X; val y: Y }
    class Swap<A, B>(b: B, a: A) : Two<B, A> {
      override val x: B = b
      override val y: A = a
    }
    class IntFirst<T>(val y: T) : Two<Int, T> {
      override val x: Int = 1
    }
    sealed trait Res<T>
    class Good<T>(val v: T) : Res<T>
    class Bad<T>(val code: Int) : Res<T>

    fun pick(o: Outcome<Int>?): Int {
      if (o is Fail) return -1
      if (o !is Ok) return -2
      return o.value
    }
    fun viaWhen(o: Outcome<Int>): Int = when (o) {
      is Ok -> o.value
      is Fail -> -3
    }
    fun viaCast(o: Outcome<Int>): Int {
      val f = o as? Fail ?: return 7
      return 9
    }
    fun viaSubjectVar(o: Outcome<Int>): Int = when (val r = o) {
      is Ok -> r.value * 2
      else -> -4
    }
    fun asShape(s: Shape<Int>): Int = if (s is Box) s.v + 1 else 0
    fun asShapeOf(b: Box<Int>): Int = if (b is Shape) b.get() * 2 else 0
    fun swapped(t: Two<Int, String>): Int = if (t is Swap) t.x * 100 + t.y.length else 0
    fun fixedFirst(t: Two<Int, String>): Int = if (t is IntFirst) t.y.length else 0
    fun nullable(r: Res<Int>?): Int = when (r) {
      null -> 0
      is Good -> r.v
      is Bad -> -r.code
    }
    fun notIs(r: Res<Int>): Int {
      if (r !is Good) return -5
      return r.v
    }
    fun cast(s: Res<Int>): Int = (s as Good).v
    fun exhaustive(r: Res<Int>): Int = when (r) {
      is Good -> 1
      is Bad -> 2
    }

    fun main(): Int {
      val a: Outcome<Int> = Ok(40)
      val b: Outcome<Int> = Fail("x")
      val t: Two<Int, String> = Swap(3, "hi")
      val r: Res<Int> = Good(8)
      val f: Two<Int, String> = IntFirst("abc")
      return pick(a) + viaWhen(b) + viaCast(b) + viaSubjectVar(a) +
        pick(null) + asShape(Box(41)) + asShapeOf(Box(4)) + swapped(t) +
        nullable(r) + notIs(Bad(2)) + cast(r) + exhaustive(r) + fixedFirst(f)
    }
  )kit";
  // 40 - 3 + 9 + 80 - 2 + 42 + 8 + 302 + 8 - 5 + 8 + 1 + 3
  CHECK_EQ(run_int(src), 491);
}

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
