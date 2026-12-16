#include "compiler/support.h"
#include "runtime/layout.h"

// Exact runtime nullability: List<String?> is not List<String>, in every
// execution mode. The bit helpers return a small code; main returns 0 when
// every one matches.
TEST(front_exact_nullability) {
  const char* src = R"kit(import kit.collection.*; import kit.core.*;
    fun <T> matches(x: Any): Boolean = x is List<T>

    fun listBits(a: Any): Int {
      var bits = 0
      if (a is List<String?>) bits += 1
      if (a is List<String>) bits += 2
      if (matches<String?>(a)) bits += 4
      if (matches<String>(a)) bits += 8
      if ((a as? List<String>) != null) bits += 16
      return bits
    }
    fun listBitsRev(a: Any): Int {
      var bits = 0
      if (a is List<String?>) bits += 1
      if (a is List<String>) bits += 2
      if (matches<String>(a)) bits += 8
      if (matches<String?>(a)) bits += 4
      if ((a as? List<String>) != null) bits += 16
      return bits
    }

    fun <T> probe(): Int {
      val made = ArrayList<T?>()
      val raw = ArrayList<T>()
      val sample: Any = made
      val box: Any = raw
      var bits = 0
      if (made is List<String?>) bits += 1
      if (box is List<String>) bits += 4
      if (box is List<String?>) bits += 8
      if (sample is List<T?>) bits += 16
      return bits
    }

    fun <T> nestBits(): Int {
      val inner = ArrayList<T>()
      val outer = ArrayList<List<T>>()
      outer.add(inner)
      val a: Any = outer
      var bits = 0
      if (a is List<List<String>>) bits += 1
      if (a is List<List<String?>>) bits += 2
      return bits
    }

    fun <T> factory(): List<T?> {
      val xs = ArrayList<T?>()
      xs.add(null)
      return xs
    }

    fun arrayBits(): Int {
      val a = arrayOf<String?>("x")
      val b = arrayOf<String>("y")
      val c = arrayOf<String?>("z")
      val anyA: Any = a
      val anyB: Any = b
      val frozen = c.toImmutableArray()
      val anyF: Any = frozen
      val view: ReadOnlyArray<String?> = a
      val anyV: Any = view
      var bits = 0
      if (anyA is Array<String?>) bits += 1
      if (anyA is Array<String>) bits += 2
      if (anyB is Array<String>) bits += 4
      if (anyB is Array<String?>) bits += 8
      if (anyF is ImmutableArray<String?>) bits += 16
      if (anyF is ImmutableArray<String>) bits += 32
      if (anyV is ReadOnlyArray<String?>) bits += 64
      if (anyV is ReadOnlyArray<String>) bits += 128
      if (anyA is ReadOnlyArray<String?>) bits += 256
      if (anyA is ReadOnlyArray<String>) bits += 512
      return bits
    }

    fun ifaceBits(a: Any): Int {
      var bits = 0
      if (a is MutableList<String?>) bits += 1
      if (a is List<String?>) bits += 2
      if (a is MutableList<String>) bits += 4
      if (a is List<String>) bits += 8
      return bits
    }

    fun closureBits(): Int {
      val a: (String) -> Int = { it.length }
      val b: (String?) -> Int = { if (it == null) 0 else it.length }
      val c: (String) -> String? = { it }
      val d: (String) -> String = { it }
      val aa: Any = a
      val ab: Any = b
      val ac: Any = c
      var bits = 0
      if (aa is (String) -> Int) bits += 1
      if (aa is (String?) -> Int) bits += 2
      if (ab is (String?) -> Int) bits += 4
      if (ab is (String) -> Int) bits += 8
      if (ac is (String) -> String?) bits += 16
      if (ac is (String) -> String) bits += 32
      if (a("hi") == 2 && b(null) == 0 && c("z") == "z" && d("z") == "z") bits += 64
      return bits
    }
    fun closureBitsRev(): Int {
      val b: (String?) -> Int = { if (it == null) 0 else it.length }
      val a: (String) -> Int = { it.length }
      val c: (String) -> String? = { it }
      val aa: Any = a
      val ab: Any = b
      val ac: Any = c
      var bits = 0
      if (aa is (String) -> Int) bits += 1
      if (ab is (String?) -> Int) bits += 4
      if (ac is (String) -> String?) bits += 16
      if (a("hi") == 2 && b(null) == 0 && c("z") == "z") bits += 64
      return bits
    }

    fun <T> mapper(): (T) -> T? = { it }
    fun sigBits(f: (String) -> String?, g: (String?) -> String?): Int {
      val af: Any = f
      val ag: Any = g
      var bits = 0
      if (af is (String) -> String?) bits += 1
      if (af is (String?) -> String?) bits += 2
      if (ag is (String?) -> String?) bits += 4
      if (ag is (String) -> String?) bits += 8
      if (f("a") == "a" && g(null) == null) bits += 0
      return bits
    }
    fun mapperForward(): Int {
      val f = mapper<String>()
      val g = mapper<String?>()
      return sigBits(f, g)
    }
    fun mapperReverse(): Int {
      val g = mapper<String?>()
      val f = mapper<String>()
      return sigBits(f, g)
    }

    fun whenKind(a: Any?): Int = when (a) {
      null -> 1
      is List<String?> -> 2
      is List<String> -> 4
      else -> 8
    }
    fun nullBits(): Int {
      val n: List<String>? = null
      var bits = 0
      if (n is List<String>?) bits += 1
      if (n is List<String>) bits += 2
      if (n is List<String?>) bits += 4
      if ((n as? List<String>) == null) bits += 8
      if ((n as List<String>?) == null) bits += 16
      if (whenKind(null) == 1) bits += 32
      if (whenKind(ArrayList<String?>()) != 2) return 100
      if (whenKind(ArrayList<String>()) != 4) return 200
      return bits
    }

    fun <T> id(x: T): T = x
    fun idNull(): Int {
      val s: String? = id<String?>(null)
      return if (s == null) 1 else 0
    }

    class Hold<T>(val item: T)

    trait View<T> { fun tag(): Int }
    class One<T> : View<T> { override fun tag(): Int = 1 }
    class Two<T> : View<T> { override fun tag(): Int = 2 }
    fun pick(q: Boolean): Int {
      val v: View<String> = if (q) Two<String>() else One<String>()
      val u: View<String?> = if (q) Two<String?>() else One<String?>()
      return v.tag() + u.tag()
    }

    fun makeNullableList(): ArrayList<String?> {
      val xs = ArrayList<String?>()
      xs.add(null)
      return xs
    }
    fun needStringList(xs: List<String>): Int = xs.size()
    fun needString(s: String): Int = s.length
    fun needStringQ(s: String?): Int = if (s == null) 1 else s.length
    fun hello(): String = "hi"
    fun makeStringArray(): Array<String> = arrayOf("ab")
    fun needStringQArray(a: Array<String?>): Int = a.size
    fun takeInt(x: Int): Int = x

    fun checkValue(got: Int, want: Int, tag: Int): Int = if (got == want) 0 else tag * 1000 + got

    fun main(): Int {
      val withNull = ArrayList<String?>()
      withNull.add(null)
      val onlyStrings = ArrayList<String?>()
      onlyStrings.add("a")
      onlyStrings.add("b")
      val strings = ArrayList<String>()
      strings.add("a")
      var bad = 0
      bad += checkValue(listBits(withNull), 5, 1)
      bad += checkValue(listBits(ArrayList<String?>()), 5, 2)
      bad += checkValue(listBits(onlyStrings), 5, 3)
      bad += checkValue(listBits(strings), 26, 4)
      bad += checkValue(listBits(ArrayList<String>()), 26, 5)
      bad += checkValue(listBitsRev(withNull), 5, 6)
      bad += checkValue(listBitsRev(strings), 26, 7)
      bad += checkValue(probe<String>(), 21, 8)
      bad += checkValue(probe<String?>(), 25, 9)
      bad += checkValue(probe<String?>(), 25, 10)
      bad += checkValue(probe<String>(), 21, 11)
      bad += checkValue(nestBits<String>(), 1, 12)
      bad += checkValue(nestBits<String?>(), 2, 13)
      bad += checkValue(arrayBits(), 341, 14)
      val made: Any = factory<String>()
      val madeQ: Any = factory<String?>()
      var factoryBits = 0
      if (made is List<String?>) factoryBits += 1
      if (made is List<String>) factoryBits += 2
      if (madeQ is List<String?>) factoryBits += 4
      if (madeQ is List<String>) factoryBits += 8
      bad += checkValue(factoryBits, 5, 15)
      bad += checkValue(ifaceBits(withNull), 3, 16)
      bad += checkValue(ifaceBits(strings), 12, 17)
      bad += checkValue(closureBits(), 85, 18)
      bad += checkValue(closureBitsRev(), 85, 19)
      bad += checkValue(mapperForward(), 5, 20)
      bad += checkValue(mapperReverse(), 5, 21)
      bad += checkValue(nullBits(), 57, 22)
      bad += checkValue(idNull(), 1, 23)
      return bad
    }
  )kit";

  Module m = compile_ok(src);
  auto run_main = [](Vm& vm) {
    auto r = vm.call("main", {});
    if (!r) std::println(stderr, "  {}", r.error());
    REQUIRE(r.has_value());
    CHECK(r->type == Type::i32());
    return r->as_i32();
  };
  {
    Vm vm(m);
    CHECK_EQ(run_main(vm), 0);
  }
  {
    Vm vm(m, HeapOptions{.initial_size = 4096, .stress = true});
    CHECK_EQ(run_main(vm), 0);
  }
  {
    JitOptions warm;
    warm.tier_calls = 0;
    warm.t1_calls = 2;
    Vm vm(m, {}, warm);
    CHECK_EQ(run_main(vm), 0);
    CHECK_EQ(run_main(vm), 0);
    CHECK_EQ(run_main(vm), 0);
  }
  {
    std::vector<uint8_t> code;
    {
      Vm builder(m);
      code = builder.jit().precompile();
    }
    JitOptions o;
    o.precompiled = code;
    Vm vm(m, {}, o);
    // GC-stress runs compile on first call instead of loading the section.
    if (!vm.heap().stress()) CHECK(vm.jit().stats().precompiled > 0);
    CHECK_EQ(run_main(vm), 0);
  }
  {
    JitOptions d;
    d.tier_calls = 0;
    d.t1_calls = 3;
    d.bet_samples = 2;
    d.inlining = false;
    Vm vm(m, {}, d);
    for (int i = 0; i < 20; ++i) CHECK_EQ(vm.call("pick", std::vector{Value::of_bool(false)})->as_i32(), 2);
    CHECK_EQ(vm.call("pick", std::vector{Value::of_bool(true)})->as_i32(), 4);
    CHECK(vm.jit().stats().deopts >= 1);
  }

  TypeTable types(m);
  const MethodTable* hold_q = types.mt_for(Type::ref_class("Hold", std::vector{Type::ref_string().or_null()}));
  const MethodTable* hold = types.mt_for(Type::ref_class("Hold", std::vector{Type::ref_string()}));
  REQUIRE(hold && hold_q && hold != hold_q);
  CHECK_EQ(hold_q->name_view(types.mt_base()), std::string("Hold<String?>"));
  CHECK_EQ(hold->name_view(types.mt_base()), std::string("Hold<String>"));
  CHECK(types.mt_for(Type::ref_class("Hold", std::vector{Type::ref_string().or_null()}).or_null()) == hold_q);
  const ClassInfo& cls = m.classes[hold_q->class_index];
  const FieldInfo* item = nullptr;
  for (const FieldInfo& f : cls.fields)
    if (f.name == "item") item = &f;
  REQUIRE(item != nullptr);
  auto field = item->type.subst(hold_q->type_args.span(types.mt_base()));
  REQUIRE(field.has_value());
  CHECK(*field == Type::ref_string().or_null());

  Vm host(m);
  auto made = host.call("makeNullableList", {});
  if (!made) std::println(stderr, "  {}", made.error());
  REQUIRE(made.has_value());
  const Function* need_list = m.find("needStringList");
  REQUIRE(need_list != nullptr);
  auto lied = host.call("needStringList", std::vector{Value{need_list->regs[0].type, made->bits}});
  REQUIRE(!lied.has_value());
  CHECK(contains(lied.error(), "is not a"));
  CHECK(contains(lied.error(), "String?"));

  auto hi = host.call("hello", {});
  REQUIRE(hi.has_value());
  auto narrowed = host.call("needString", std::vector{Value{Type::ref_string().or_null(), hi->bits}});
  REQUIRE(!narrowed.has_value());
  CHECK(contains(narrowed.error(), "should be"));
  auto null_as_string = host.call("needString", std::vector{Value{Type::ref_string(), 0}});
  REQUIRE(!null_as_string.has_value());
  CHECK(contains(null_as_string.error(), "null"));
  CHECK_EQ(host.call("needStringQ", std::vector{Value::null()})->as_i32(), 1);
  CHECK_EQ(host.call("needStringQ", std::vector{Value{Type::ref_string().or_null(), hi->bits}})->as_i32(), 2);

  auto arr = host.call("makeStringArray", {});
  REQUIRE(arr.has_value());
  const Function* need_arr = m.find("needStringQArray");
  REQUIRE(need_arr != nullptr);
  auto arr_lie = host.call("needStringQArray", std::vector{Value{need_arr->regs[0].type, arr->bits}});
  REQUIRE(!arr_lie.has_value());
  CHECK(contains(arr_lie.error(), "is not a"));
  auto wide = host.call("takeInt", std::vector{Value{Type::i8(), 1}});
  REQUIRE(!wide.has_value());
  CHECK(contains(wide.error(), "should be i32, got i8"));

  CHECK(contains(compile_err("fun <T> id(x: T): T = x\nfun main(): String = id<String>(null)\n"),
                 "null cannot be a value of the non-null type String"));
  std::string cast = runtime_error(R"kit(import kit.collection.*; import kit.core.*;
    fun main(): Int {
      val xs = ArrayList<String>()
      val a: Any = xs
      val alias = a as MutableList<String?>
      alias.add(null)
      return 0
    }
  )kit");
  CHECK(contains(cast, "cannot cast"));
  CHECK(contains(cast, "ArrayList<String>"));
  CHECK(contains(cast, "MutableList<String?>"));
}

// A non-null field read before the constructor stored it (docs/language/nullability.md N4).
TEST(front_uninitialized_field_read) {
  const std::string_view src = R"(
    class N(val v: Int)
    class H {
      val early: Int = peek(this)
      val n: N = N(1)
    }
    fun peek(h: H): Int { val x = h.n; return 7 }
    fun main(): Int = H().early
  )";
  CHECK(contains(runtime_error(src), "uninitialized non-null value in 'field.load.ref'\n  at peek"));
  // Also when the value is never used, and through a virtual call from a base initializer.
  CHECK(contains(runtime_error(R"(
    trait Show { fun show() }
    class Derived : Show {
      init { show() }
      val name: String = "x"
      override fun show() { val s: String = name; println(s) }
    }
    fun main() { Derived() }
  )"), "uninitialized non-null value in 'field.load.ref'\n  at Derived::show"));
}

// The check holds in optimized code that only ever saw initialized objects.
TEST(front_uninitialized_field_read_hot) {
  CHECK(contains(runtime_error(R"(
    class N(val v: Int)
    class H(look: Boolean) {
      val early: Int = if (look) peek(this) else 0
      val n: N = N(1)
    }
    fun peek(h: H): Int = h.n.v
    fun main(): Int {
      val done = H(false)
      var sum = 0
      for (i in 0 until 200000) sum += peek(done)
      return sum + H(true).early
    }
  )"), "uninitialized non-null value in 'field.load.ref'\n  at peek"));
}
