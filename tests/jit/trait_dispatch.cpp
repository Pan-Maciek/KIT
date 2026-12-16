// Trait dispatch (docs/design/traits-and-composition.md §5, stage 2C): selector-colored interface calls (one indexed
// load of MethodTable::dispatch_ids), and trait property accessors that every implementor backs with a field at one
// offset, which the JIT compiles as that field's load or store.

#include "compiler/support.h"
#include "ir/link.h"
#include "ir/parser.h"
#include "jit/precompiled.h"
#include "outcome.h"

using namespace kit::test;

namespace trait_dispatch_tests {

struct Run {
  Outcome outcome;
  JitStats stats;
};

Run run(const Module& m, JitOptions o = {}, Cfg cfg = {.repeat = 3}) {
  Run r;
  std::vector<Outcome> all = run_all(m, "main", {}, std::move(o), cfg, &r.stats);
  for (const Outcome& each : all) CHECK_EQ(each.show(), all[0].show());
  r.outcome = all[0];
  return r;
}

// What the program does is the same whether or not accessors are compiled as field accesses, at every tier, under GC
// stress (collecting at every allocation), and from precompiled code. Returns the run that has them.
Run check(const Module& m) {
  JitOptions off;
  off.uniform_fields = false;
  const Run base = run(m, off);
  CHECK_EQ(base.stats.uniform_accessors, 0u);
  const Run fast = run(m);
  CHECK_EQ(fast.outcome.show(), base.outcome.show());

  JitOptions eager;
  eager.tier_calls = eager.tier_loops = eager.t1_calls = eager.t1_loops = 2;
  eager.bet_samples = 1;
  CHECK_EQ(run(m, eager).outcome.show(), base.outcome.show());
  const Cfg stress{.heap = HeapOptions{.initial_size = 4096, .stress = true}, .repeat = 2};
  CHECK_EQ(run(m, {}, stress).outcome.show(), base.outcome.show());

  std::vector<uint8_t> code;
  {
    Vm builder(m);
    code = builder.jit().precompile();
  }
  JitOptions loaded;
  loaded.precompiled = code;
  CHECK_EQ(run(m, loaded).outcome.show(), base.outcome.show());
  return fast;
}

Module load_ir(std::string_view src) {
  auto m = parse_module(src, "t.kir");
  if (!m) std::println(stderr, "  {}", m.error());
  REQUIRE(m.has_value());
  return std::move(*m);
}

// Every class's interface slots have different colors, and the slots of one interface are the same on all of them.
void check_colors(const Module& m) {
  CHECK(m.num_dispatch_colors > 0);
  for (const ClassInfo& c : m.classes) {
    if (c.is_interface || c.is_abstract) continue;
    std::vector<uint8_t> taken(m.num_dispatch_colors, 0);
    for (const IfaceImplInfo& ii : c.iface_impls) {
      const ClassInfo& iface = m.classes[ii.iface_index];
      for (const VMethodInfo& slot : iface.vtable) {
        REQUIRE(slot.color != kNoColor);
        REQUIRE(slot.color < m.num_dispatch_colors);
        CHECK(!taken[slot.color]);
        taken[slot.color] = 1;
      }
    }
  }
  for (const Function& fn : m.functions)
    for (const CallInfo& ci : fn.calls)
      if (!ci.method.empty() && m.classes[ci.callee_index].is_interface)
        CHECK_EQ(ci.color, m.classes[ci.callee_index].vtable[ci.slot_index].color);
}

}  // namespace trait_dispatch_tests

using namespace trait_dispatch_tests;

// Seven traits (one generic, one with a default method, one extended by another) on classes that share some of them,
// called through each, hot enough to tier up; a `by` wrapper and generic classes that implement them too.
TEST(trait_dispatch_colors_many_traits) {
  Module m = compile_ok(R"kit(
    trait A { fun a(): Int }
    trait B { fun b(): Int }
    trait C { fun c(): Int
        fun c2(): Int = c() + 100 }
    trait D { fun d(): Int }
    trait E { fun e(): Int }
    trait F : E { fun f(): Int }
    trait G<T> { fun g(): T }
    class All : A, B, C, D, F, G<Int> {
        override fun a(): Int = 1
        override fun b(): Int = 2
        override fun c(): Int = 3
        override fun d(): Int = 4
        override fun e(): Int = 5
        override fun f(): Int = 6
        override fun g(): Int = 7
    }
    class Some : B, D, F, G<String> {
        override fun b(): Int = 20
        override fun d(): Int = 40
        override fun e(): Int = 50
        override fun f(): Int = 60
        override fun g(): String = "gg"
    }
    class Others : A, C, E {
        override fun a(): Int = 100
        override fun c(): Int = 300
        override fun e(): Int = 500
    }
    class Wrap<T>(val v: T) : G<T> {
        override fun g(): T = v
    }
    class ByB(val inner: B) : B by inner, D {
        override fun d(): Int = 9
    }
    fun useA(x: A): Int = x.a()
    fun useB(x: B): Int = x.b()
    fun useC(x: C): Int = x.c() + x.c2()
    fun useD(x: D): Int = x.d()
    fun useE(x: E): Int = x.e()
    fun useF(x: F): Int = x.f() + x.e()
    fun useG(x: G<Int>): Int = x.g()
    fun main(): Int {
        val all = All()
        val some = Some()
        val others = Others()
        val bs = arrayOf<B>(all, some, ByB(all))
        var total = 0
        for (i in 0 until 600) {
            total += useA(all) + useA(others)
            total += useB(bs[i % 3])
            total += useC(all) + useC(others)
            total += useD(all) + useD(some) + useD(ByB(some))
            total += useE(all) + useE(some) + useE(others)
            total += useF(all) + useF(some)
            total += useG(all) + useG(Wrap<Int>(i % 5))
            if (some.g() != "gg" || Wrap<String>("x").g() != "x") return -1
        }
        return total
    }
  )kit");
  check_colors(m);
  const Run r = check(m);
  // Per iteration: a 101, b 2/20/2 (all, some, ByB(all) by i % 3), c (3+103)+(300+400) = 806, d 4+40+9 = 53,
  // e 5+50+500 = 555, f (6+5)+(60+50) = 121, g 7 + i % 5.
  int expected = 0;
  for (int i = 0; i < 600; ++i)
    expected += 101 + (i % 3 == 1 ? 20 : 2) + 806 + 53 + 555 + 121 + 7 + i % 5;
  CHECK_EQ(r.outcome.as_i32(), expected);
}

// A class that lists one generic interface twice has no coloring for it: its calls tell the instantiations apart
// in the receiver's interface table. The other interfaces of such a class are still colored.
TEST(trait_dispatch_two_instantiations_stay_uncolored) {
  Module m = load_ir(R"(
interface Getter<#T>
  virtual get(): #T
end
interface Tag
  virtual tag(): i32
end
class Both
  field n: i32
  iface Getter<i32>
  implement Getter<i32>::get[] = Both.get_int
  iface Getter<String>
  implement Getter<String>::get[] = Both.get_str
  iface Tag
  implement Tag::tag[] = Both.tag
end
class Plain
  iface Tag
  implement Tag::tag[] = Plain.tag
end
fun Both.get_int(%self: ref<Both>): i32
  regs %n: i32
entry:
  %n = field.load.i32 %self, Both::n
  ret %n
end
fun Both.get_str(%self: ref<Both>): ref<String>
  regs %s: ref<String>
entry:
  %s = const.str "seven"
  ret %s
end
fun Both.tag(%self: ref<Both>): i32
  regs %n: i32
entry:
  %n = const.i32 1000
  ret %n
end
fun Plain.tag(%self: ref<Plain>): i32
  regs %n: i32
entry:
  %n = const.i32 20
  ret %n
end
fun main(): i32
  regs %b: ref<Both>, %p: ref<Plain>, %gi: ref<Getter<i32>>, %gs: ref<Getter<String>>, %t: ref<Tag>, %n: i32, %i: i32, %s: ref<String>, %l: i32, %sum: i32, %lim: i32, %c: bool, %seven: i32
entry:
  %b = new Both
  %n = const.i32 7
  field.store.i32 %b, Both::n, %n
  %p = new Plain
  %gi = mov %b
  %gs = mov %b
  %sum = const.i32 0
  %i = const.i32 0
  %lim = const.i32 300
  jmp loop
loop:
  %c = lt.i32 %i, %lim
  br %c, body, done
body:
  %n = call.iface Getter<i32>::get(%gi)
  %sum = add.i32 %sum, %n
  %s = call.iface Getter<String>::get(%gs)
  %l = string.len %s
  %sum = add.i32 %sum, %l
  %t = mov %b
  %n = call.iface Tag::tag(%t)
  %sum = add.i32 %sum, %n
  %t = mov %p
  %n = call.iface Tag::tag(%t)
  %sum = add.i32 %sum, %n
  %i = add.i32 %i, 1
  jmp loop
done:
  ret %sum
end
)");
  int tags = 0, getters = 0;
  for (const ClassInfo& c : m.classes) {
    if (!c.is_interface) continue;
    for (const VMethodInfo& slot : c.vtable) {
      if (c.name == "Getter") {
        CHECK_EQ(slot.color, kNoColor);
        ++getters;
      } else {
        CHECK(slot.color != kNoColor);
        ++tags;
      }
    }
  }
  CHECK_EQ(getters, 1);
  CHECK_EQ(tags, 1);
  const Run r = check(m);
  CHECK_EQ(r.outcome.as_i32(), 300 * (7 + 5 + 1000 + 20));
}

// `Any` as a trait: its slots are the first colors, and arrays and closures implement it through the same table as the
// classes that list it.
TEST(trait_dispatch_any_as_trait) {
  Module m = load_ir(R"(
interface Any
  virtual describe(): i32 = Any.describe
  virtual twice(i32): i32 = Any.twice
end
interface Other
  virtual other(): i32
end
class Plain
  field n: i32
  iface Any
  iface Other
  implement Other::other[] = Plain.other
end
class Custom
  iface Any
  implement Any::describe[] = Custom.describe
end
fun Any.describe(%self: ref<Any>): i32
  regs %r: i32
entry:
  %r = const.i32 41
  ret %r
end
fun Any.twice(%self: ref<Any>, %x: i32): i32
  regs %r: i32
entry:
  %r = add.i32 %x, %x
  ret %r
end
fun Custom.describe(%self: ref<Custom>): i32
  regs %r: i32
entry:
  %r = const.i32 1000
  ret %r
end
fun Plain.other(%self: ref<Plain>): i32
  regs %r: i32
entry:
  %r = const.i32 5
  ret %r
end
fun lam(%env: ref): void
entry:
  ret
end
fun main(): i32
  regs %p: ref<Plain>, %c: ref<Custom>, %a: ref<Array<i32>>, %f: ref<fn<() -> void>>, %o: ref<Other>, %x: ref<Any>, %n: i32, %sum: i32, %i: i32, %lim: i32, %k: bool, %len: i32
entry:
  %n = const.i32 3
  %a = array.new.i32 %n
  %f = closure.new lam() !site 0
  %p = new Plain
  %c = new Custom
  %o = mov %p
  %sum = const.i32 0
  %i = const.i32 0
  %lim = const.i32 200
  jmp loop
loop:
  %k = lt.i32 %i, %lim
  br %k, body, done
body:
  %x = mov %a
  %n = call.iface Any::describe(%x)
  %sum = add.i32 %sum, %n
  %x = mov %f
  %n = call.iface Any::describe(%x)
  %sum = add.i32 %sum, %n
  %x = mov %p
  %n = call.iface Any::describe(%x)
  %sum = add.i32 %sum, %n
  %x = mov %c
  %n = call.iface Any::describe(%x)
  %sum = add.i32 %sum, %n
  %n = const.i32 4
  %x = mov %a
  %n = call.iface Any::twice(%x, %n)
  %sum = add.i32 %sum, %n
  %n = call.iface Other::other(%o)
  %sum = add.i32 %sum, %n
  %i = add.i32 %i, 1
  jmp loop
done:
  ret %sum
end
)");
  // Any's slots come first; Other's is a color no class that lists both uses for Any's.
  const ClassInfo& any = *m.find_class("Any");
  CHECK_EQ(any.vtable[0].color, 0u);
  CHECK_EQ(any.vtable[1].color, 1u);
  CHECK_EQ(m.find_class("Other")->vtable[0].color, 2u);
  CHECK_EQ(m.num_dispatch_colors, 3u);
  const Run r = check(m);
  CHECK_EQ(r.outcome.as_i32(), 200 * (41 + 41 + 41 + 1000 + 8 + 5));
}

// Trait properties stored in the class: the getters and setters of every implementor read one offset, so the JIT
// compiles them as loads and stores. Three classes lay out their own fields differently, which only the trait fields
// first rule makes the same for `Expr`.
TEST(trait_dispatch_uniform_trait_fields) {
  Module m = compile_ok(R"kit(
    sealed trait Expr {
        val loc: Int
        lateinit var type: String
        var mutates: Boolean = false
        var weight: Long = 0L
        var tiny: Byte = 0
        fun render(): String
    }
    class IntLit(val loc: Int, val value: Long) : Expr {
        override fun render(): String = value.toString()
    }
    class Add(val loc: Int, val l: Expr, val r: Expr) : Expr {
        override fun render(): String = l.render() + "+" + r.render()
    }
    class Neg(val flag: Boolean, val big: Long, val e: Expr, val loc: Int) : Expr {
        override fun render(): String = "-" + e.render()
    }
    fun touch(e: Expr, n: Int): Int {
        e.type = "t" + n.toString()
        e.mutates = !e.mutates
        e.weight = e.weight + 10L
        e.tiny = (e.tiny.toInt() + 1).toByte()
        return e.loc + e.weight.toInt() + e.tiny.toInt() + (if (e.mutates) 1000 else 0) + e.type.length
    }
    fun main(): Int {
        val a: Expr = IntLit(1, 5L)
        val b: Expr = Add(2, a, IntLit(3, 6L))
        val c: Expr = Neg(true, 99L, b, 4)
        var total = 0
        for (i in 0 until 400) {
            total += touch(a, i % 10) + touch(b, i % 10) + touch(c, i % 10)
        }
        if (c.render() != "-5+6") total -= 1000000
        return total
    }
  )kit");
  {  // The fields of Expr are at the same offsets on all three, ahead of the class's own: refs first, then by size.
    Vm vm(m);
    auto offset = [&](const char* cls, const char* field) {
      const uint32_t ci = m.class_index(cls);
      return vm.types().field_offset(ci, m.classes[ci].field_index(field));
    };
    CHECK_EQ(offset("IntLit", "type"), 8u);
    for (const char* cls : {"Add", "Neg"})
      for (const char* field : {"loc", "type", "mutates", "weight", "tiny"})
        CHECK_EQ(offset(cls, field), offset("IntLit", field));
  }
  const Run r = check(m);
  CHECK(r.stats.uniform_accessors > 0);
  int total = 0, weight[3] = {0, 0, 0}, tiny[3] = {0, 0, 0};
  bool mutates[3] = {false, false, false};
  const int loc[3] = {1, 2, 4};
  for (int i = 0; i < 400; ++i) {
    for (int k = 0; k < 3; ++k) {
      weight[k] += 10;
      tiny[k] = static_cast<int8_t>(tiny[k] + 1);
      mutates[k] = !mutates[k];
      total += loc[k] + weight[k] + tiny[k] + (mutates[k] ? 1000 : 0) + 2;  // "t" and a digit
    }
  }
  CHECK_EQ(r.outcome.as_i32(), total);
}

// A lateinit property that is still null traps when read through a trait, as through the class, with or without the
// read being a field access.
TEST(trait_dispatch_uniform_lateinit_traps) {
  Module m = compile_ok(R"kit(import kit.core.*;
    trait Named {
        lateinit var label: String
    }
    class Plain(val n: Int) : Named
    class Other(val s: String) : Named
    fun read(x: Named): Int = x.label.length
    fun main(): Int {
        val p: Named = Plain(1)
        val o: Named = Other("zz")
        var r = 0
        for (i in 0 until 50) {
            try {
                r += read(p)
            } catch (e: Exception) {
                r += 1
            }
        }
        p.label = "abc"
        o.label = "defgh"
        r += read(p) + read(o)
        return r
    }
  )kit");
  const Run r = check(m);
  CHECK(r.stats.uniform_accessors > 0);
  CHECK_EQ(r.outcome.as_i32(), 50 + 3 + 5);
}

// Storing a reference through a trait property marks the object's card, as any field store does: a young object only
// reachable from an old one survives the next collection.
TEST(trait_dispatch_uniform_ref_setter_barrier) {
  Module m = compile_ok(R"kit(
    trait Holder {
        lateinit var item: String
        var spare: Array<Int>? = null
    }
    class H1(val id: Int) : Holder
    class H2(val extra: Long, val id: Int) : Holder
    fun churn(n: Int): Int {
        var s = 0
        for (i in 0 until n) {
            val a = Array<Int>(16) { it + i }
            s += a.size
        }
        return s
    }
    fun fill(h: Holder, i: Int) {
        h.item = "v" + i.toString()
        h.spare = Array<Int>(4) { it + i }
    }
    fun main(): Int {
        val hs = arrayOf<Holder>(H1(1), H2(2L, 2))
        churn(3000)
        var r = 0
        for (i in 0 until 60) {
            for (h in hs) {
                fill(h, i)
                churn(20)
                val got = h.spare!!
                if (h.item == "v" + i.toString() && got.size == 4 && got[3] == 3 + i) r += 1
            }
        }
        return r
    }
  )kit");
  const Run r = check(m);
  CHECK(r.stats.uniform_accessors > 0);
  CHECK_EQ(r.outcome.as_i32(), 120);
}

// An implementor that computes a property, forwards it by `by`, or keeps it where another trait's fields went first
// takes the property out of the fast path, and the call goes through the colored dispatch: the same answers.
TEST(trait_dispatch_uniform_falls_back) {
  {  // a computed get() / set()
    Module m = compile_ok(R"kit(
      trait Counter { var count: Int }
      class Plain : Counter { override var count: Int = 0 }
      class Doubled : Counter {
          var store: Int = 0
          override var count: Int
              get() = store + 1000
              set(v) { store = v - 1000 }
      }
      fun bump(c: Counter): Int {
          c.count = c.count + 1
          return c.count
      }
      fun main(): Int {
          val a: Counter = Plain()
          val b: Counter = Doubled()
          var r = 0
          for (i in 0 until 300) r += bump(a) + bump(b)
          return r
      }
    )kit");
    const Run r = check(m);
    CHECK_EQ(r.stats.uniform_accessors, 0u);
    CHECK_EQ(r.outcome.as_i32(), 2 * (300 * 301 / 2) + 300 * 1000);
  }
  {  // a `by` forwarder
    Module m = compile_ok(R"kit(
      trait Named { val label: String }
      class Base(val label: String) : Named
      class Wrapper(val inner: Named) : Named by inner
      fun len(x: Named): Int = x.label.length
      fun main(): Int {
          val b = Base("hello")
          val w = Wrapper(b)
          var r = 0
          for (i in 0 until 300) r += len(b) + len(w) + len(Wrapper(w))
          return r
      }
    )kit");
    const Run r = check(m);
    CHECK_EQ(r.stats.uniform_accessors, 0u);
    CHECK_EQ(r.outcome.as_i32(), 300 * 15);
  }
  {  // two field-bearing traits: whichever comes second in a class does not sit where it is first
    Module m = compile_ok(R"kit(
      trait P { var p: Int = 1 }
      trait Q { var q: Int = 2 }
      class OnlyP : P
      class OnlyQ : Q
      class PQ : P, Q
      fun addP(x: P): Int { x.p = x.p + 1
          return x.p }
      fun addQ(x: Q): Int { x.q = x.q + 1
          return x.q }
      fun main(): Int {
          val a = OnlyP()
          val b = OnlyQ()
          val c = PQ()
          var r = 0
          for (i in 0 until 300) r += addP(a) + addP(c) + addQ(b) + addQ(c)
          return r
      }
    )kit");
    const Run r = check(m);
    // p: 2, 3, ... for each of a and c; q: 3, 4, ... for b and c.
    long sum_p = 0, sum_q = 0;
    for (int i = 0; i < 300; ++i) {
      sum_p += 2 * (i + 2);
      sum_q += 2 * (i + 3);
    }
    CHECK_EQ(r.outcome.as_i32(), static_cast<int32_t>(sum_p + sum_q));
  }
}

// A sole concrete implementor is sufficient even with an opaque parameter.
// With a second implementor only a proven allocation can bypass dispatch.
TEST(trait_dispatch_exact_receivers) {
  const std::string source = R"(
interface Step
  virtual value(): i32
end
class One
  iface Step
  implement Step::value[] = One.value
end
fun One.value(%self: ref<One>): i32
  regs %v: i32
entry:
  %v = const.i32 1
  ret %v
end
fun read(%s: ref<Step>): i32
  regs %v: i32
entry:
  %v = call.iface Step::value(%s)
  ret %v
end
fun main(): i32
  regs %one: ref<One>, %s: ref<Step>, %v: i32, %r: i32
entry:
  %one = new One
  %s = mov %one
  %v = call.iface Step::value(%s)
  %r = call read(%s)
  %r = add.i32 %v, %r
  ret %r
end
)";
  const std::string other = R"(
class Two
  iface Step
  implement Step::value[] = Two.value
end
fun Two.value(%self: ref<Two>): i32
  regs %v: i32
entry:
  %v = const.i32 2
  ret %v
end
)";
  for (bool single : {true, false}) {
    Module m = load_ir(single ? source : source + other);
    for (bool ssa : {true, false}) {
      JitOptions o;
      o.inlining = false;
      o.uniform_fields = false;
      o.ssa = ssa;
      o.tier_calls = o.t1_calls = 1;
      const auto r = run(m, o, Cfg{.repeat = 5});
      CHECK_EQ(r.outcome.as_i32(), 2);
      CHECK_EQ(r.stats.devirtualized, single ? 2u : ssa ? 1u : 0u);
    }
  }
}
