// Trait dispatch (docs/design/traits-and-composition.md §5, stage 2C): selector-colored interface calls (one indexed
// load of MethodTable::dispatch_ids), and trait property accessors that every implementor backs with a field at one
// offset, which the JIT compiles as that field's load or store.

#include "compiler/support.h"
#include "ir/link.h"
#include "support/fixture.h"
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

// Every class's interface slots have different colors, and the slots of one interface are the same on all of them.
void check_colors(const Module& m) {
  CHECK(m.num_dispatch_colors > 0);
  for (const ClassInfo& c : m.classes) {
    if (c.is_interface) continue;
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
        for (i in 0..<600) {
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
  for (int i = 0; i < 600; ++i) expected += 101 + (i % 3 == 1 ? 20 : 2) + 806 + 53 + 555 + 121 + 7 + i % 5;
  CHECK_EQ(r.outcome.as_i32(), expected);
}

// A class that lists one generic interface twice has no coloring for it: its calls tell the instantiations apart
// in the receiver's interface table. The other interfaces of such a class are still colored.
TEST(trait_dispatch_two_instantiations_stay_uncolored) {
  Module m = kit::test::fixture([](Module& m) {
    m.classes.push_back({.name = "Getter",
                         .fields = {},
                         .is_interface = true,
                         .vdecls = {{.name = "get", .params = {}, .ret = Type::param(0), .impl = ""}},
                         .type_params = {{.name = "T", .bound = Type::void_()}}});
    m.classes.push_back({.name = "Tag",
                         .fields = {},
                         .is_interface = true,
                         .vdecls = {{.name = "tag", .params = {}, .ret = Type::i32(), .impl = ""}}});
    m.classes.push_back(
        {.name = "Both",
         .fields = {{"n", Type::i32()}},
         .iface_impls = {{.iface = "Getter",
                          .iface_args = {Type::i32()},
                          .entries = {{.name = "get", .sig = "[]", .impl = "Both.get_int"}}},
                         {.iface = "Getter",
                          .iface_args = {Type::ref_string()},
                          .entries = {{.name = "get", .sig = "[]", .impl = "Both.get_str"}}},
                         {.iface = "Tag", .entries = {{.name = "tag", .sig = "[]", .impl = "Both.tag"}}}}});
    m.classes.push_back(
        {.name = "Plain",
         .fields = {},
         .iface_impls = {{.iface = "Tag", .entries = {{.name = "tag", .sig = "[]", .impl = "Plain.tag"}}}}});
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Both.get_int";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"self", Type::ref_class("Both")}, {"n", Type::i32()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 0}, {.op = Op::Ret, .a = 1}}}};
      fn.members = {{.cls = "Both", .field = "n"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Both.get_str";
      fn.ret = Type::ref_string();
      fn.num_params = 1;
      fn.regs = {{"self", Type::ref_class("Both")}, {"s", Type::ref_string()}};
      fn.blocks = {{"entry", {{.op = Op::ConstStr, .dst = 1}, {.op = Op::Ret, .a = 1}}}};
      fn.strings = {"seven"};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Both.tag";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"self", Type::ref_class("Both")}, {"n", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::ConstI32, .dst = 1, .imm = 1000}, {.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Plain.tag";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"self", Type::ref_class("Plain")}, {"n", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::ConstI32, .dst = 1, .imm = 20}, {.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "main";
      fn.ret = Type::i32();
      fn.regs = {{"b", Type::ref_class("Both")},
                 {"p", Type::ref_class("Plain")},
                 {"gi", Type::ref_class("Getter", std::vector<Type>{Type::i32()})},
                 {"gs", Type::ref_class("Getter", std::vector<Type>{Type::ref_string()})},
                 {"t", Type::ref_class("Tag")},
                 {"n", Type::i32()},
                 {"i", Type::i32()},
                 {"s", Type::ref_string()},
                 {"l", Type::i32()},
                 {"sum", Type::i32()},
                 {"lim", Type::i32()},
                 {"c", Type::bool_()},
                 {"seven", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::New, .dst = 0},
                     {.op = Op::ConstI32, .dst = 5, .imm = 7},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 0, .c = 5, .imm = 1},
                     {.op = Op::New, .dst = 1, .imm = 2},
                     {.op = Op::Mov, .dst = 2, .a = 0},
                     {.op = Op::Mov, .dst = 3, .a = 0},
                     {.op = Op::ConstI32, .dst = 9},
                     {.op = Op::ConstI32, .dst = 6},
                     {.op = Op::ConstI32, .dst = 10, .imm = 300},
                     {.op = Op::Jmp, .b = 1}}},
                   {"loop",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 11, .a = 6, .b = 10},
                     {.op = Op::Br, .a = 11, .b = 2, .c = 3}}},
                   {"body",
                    {{.op = Op::CallIface, .dst = 5},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 9, .a = 9, .b = 5},
                     {.op = Op::CallIface, .dst = 7, .imm = 1},
                     {.op = Op::StringLen, .dst = 8, .a = 7},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 9, .a = 9, .b = 8},
                     {.op = Op::Mov, .dst = 4, .a = 0},
                     {.op = Op::CallIface, .dst = 5, .imm = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 9, .a = 9, .b = 5},
                     {.op = Op::Mov, .dst = 4, .a = 1},
                     {.op = Op::CallIface, .dst = 5, .imm = 3},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 9, .a = 9, .b = 5},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 6, .a = 6, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done", {{.op = Op::Ret, .a = 9}}}};
      fn.calls = {{.callee = "Getter", .args = {2}, .method = "get", .type_args = {Type::i32()}},
                  {.callee = "Getter", .args = {3}, .method = "get", .type_args = {Type::ref_string()}},
                  {.callee = "Tag", .args = {4}, .method = "tag"},
                  {.callee = "Tag", .args = {4}, .method = "tag"}};
      fn.members = {{.cls = "Both", .field = ""}, {.cls = "Both", .field = "n"}, {.cls = "Plain", .field = ""}};
    }
  });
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
  Module m = kit::test::fixture([](Module& m) {
    m.classes.push_back(
        {.name = "Any",
         .fields = {},
         .is_interface = true,
         .vdecls = {{.name = "describe", .params = {}, .ret = Type::i32(), .impl = "Any.describe"},
                    {.name = "twice", .params = {Type::i32()}, .ret = Type::i32(), .impl = "Any.twice"}}});
    m.classes.push_back({.name = "Other",
                         .fields = {},
                         .is_interface = true,
                         .vdecls = {{.name = "other", .params = {}, .ret = Type::i32(), .impl = ""}}});
    m.classes.push_back(
        {.name = "Plain",
         .fields = {{"n", Type::i32()}},
         .iface_impls = {{.iface = "Any"},
                         {.iface = "Other", .entries = {{.name = "other", .sig = "[]", .impl = "Plain.other"}}}}});
    m.classes.push_back(
        {.name = "Custom",
         .fields = {},
         .iface_impls = {{.iface = "Any", .entries = {{.name = "describe", .sig = "[]", .impl = "Custom.describe"}}}}});
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Any.describe";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"self", Type::ref_class("Any")}, {"r", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::ConstI32, .dst = 1, .imm = 41}, {.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Any.twice";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"self", Type::ref_class("Any")}, {"x", Type::i32()}, {"r", Type::i32()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 1, .b = 1}, {.op = Op::Ret, .a = 2}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Custom.describe";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"self", Type::ref_class("Custom")}, {"r", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::ConstI32, .dst = 1, .imm = 1000}, {.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "Plain.other";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"self", Type::ref_class("Plain")}, {"r", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::ConstI32, .dst = 1, .imm = 5}, {.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "lam";
      fn.num_params = 1;
      fn.regs = {{"env", Type::ref()}};
      fn.blocks = {{"entry", {{.op = Op::Ret}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "main";
      fn.ret = Type::i32();
      fn.regs = {{"p", Type::ref_class("Plain")},
                 {"c", Type::ref_class("Custom")},
                 {"a", Type::ref_array(Type::i32())},
                 {"f", Type::ref_func(std::vector<Type>{}, Type::void_())},
                 {"o", Type::ref_class("Other")},
                 {"x", Type::ref_class("Any")},
                 {"n", Type::i32()},
                 {"sum", Type::i32()},
                 {"i", Type::i32()},
                 {"lim", Type::i32()},
                 {"k", Type::bool_()},
                 {"len", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 6, .imm = 3},
                     {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 6},
                     {.op = Op::ClosureNew, .dst = 3},
                     {.op = Op::New, .dst = 0},
                     {.op = Op::New, .dst = 1, .imm = 1},
                     {.op = Op::Mov, .dst = 4, .a = 0},
                     {.op = Op::ConstI32, .dst = 7},
                     {.op = Op::ConstI32, .dst = 8},
                     {.op = Op::ConstI32, .dst = 9, .imm = 200},
                     {.op = Op::Jmp, .b = 1}}},
                   {"loop",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 10, .a = 8, .b = 9},
                     {.op = Op::Br, .a = 10, .b = 2, .c = 3}}},
                   {"body",
                    {{.op = Op::Mov, .dst = 5, .a = 2},
                     {.op = Op::CallIface, .dst = 6, .imm = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 7, .b = 6},
                     {.op = Op::Mov, .dst = 5, .a = 3},
                     {.op = Op::CallIface, .dst = 6, .imm = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 7, .b = 6},
                     {.op = Op::Mov, .dst = 5, .a = 0},
                     {.op = Op::CallIface, .dst = 6, .imm = 3},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 7, .b = 6},
                     {.op = Op::Mov, .dst = 5, .a = 1},
                     {.op = Op::CallIface, .dst = 6, .imm = 4},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 7, .b = 6},
                     {.op = Op::ConstI32, .dst = 6, .imm = 4},
                     {.op = Op::Mov, .dst = 5, .a = 2},
                     {.op = Op::CallIface, .dst = 6, .imm = 5},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 7, .b = 6},
                     {.op = Op::CallIface, .dst = 6, .imm = 6},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 7, .b = 6},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 8, .a = 8, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done", {{.op = Op::Ret, .a = 7}}}};
      fn.calls = {{.callee = "lam", .args = {}},
                  {.callee = "Any", .args = {5}, .method = "describe"},
                  {.callee = "Any", .args = {5}, .method = "describe"},
                  {.callee = "Any", .args = {5}, .method = "describe"},
                  {.callee = "Any", .args = {5}, .method = "describe"},
                  {.callee = "Any", .args = {5, 6}, .method = "twice"},
                  {.callee = "Other", .args = {4}, .method = "other"}};
      fn.members = {{.cls = "Plain", .field = ""}, {.cls = "Custom", .field = ""}};
    }
  });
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
// compiles them as loads and stores. Three classes declare their fields in different orders, which the trait's fields
// going first, in its slot order, undoes.
TEST(trait_dispatch_uniform_trait_fields) {
  Module m = compile_ok(R"kit(
    sealed trait Expr {
        val loc: Int
        var type: String
        var mutates: Boolean
        var weight: Long
        var tiny: Int8
        fun render(): String
    }
    class IntLit(val loc: Int, val value: Long) : Expr {
        override lateinit var type: String
        override var mutates: Boolean = false
        override var weight: Long = 0L
        override var tiny: Int8 = 0
        override fun render(): String = value.toString()
    }
    class Add(val l: Expr, val r: Expr, val loc: Int) : Expr {
        override var tiny: Int8 = 0
        override var weight: Long = 0L
        override var mutates: Boolean = false
        override lateinit var type: String
        override fun render(): String = l.render() + "+" + r.render()
    }
    class Neg(val flag: Boolean, val big: Long, val e: Expr, val loc: Int) : Expr {
        override var mutates: Boolean = false
        override lateinit var type: String
        override var tiny: Int8 = 0
        override var weight: Long = 0L
        override fun render(): String = "-" + e.render()
    }
    fun touch(e: Expr, n: Int): Int {
        e.type = "t" + n.toString()
        e.mutates = !e.mutates
        e.weight = e.weight + 10L
        e.tiny = (e.tiny.toInt() + 1).toInt8()
        return e.loc + e.weight.toInt() + e.tiny.toInt() + (if (e.mutates) 1000 else 0) + e.type.length
    }
    fun main(): Int {
        val a: Expr = IntLit(1, 5L)
        val b: Expr = Add(a, IntLit(3, 6L), 2)
        val c: Expr = Neg(true, 99L, b, 4)
        var total = 0
        for (i in 0..<400) {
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

// A trait and its supertrait count as one: the fields of both go first, however each class declares them.
TEST(trait_dispatch_uniform_supertrait_fields) {
  Module m = compile_ok(R"kit(
    trait Node { var id: Int }
    trait Leaf : Node { var text: String }
    class A(val pad: Long) : Leaf {
        override var id: Int = 1
        override var text: String = "a"
    }
    class B : Leaf {
        var own: String = "own"
        override var text: String = "bb"
        override var id: Int = 2
    }
    fun read(x: Leaf): Int = x.id + x.text.length
    fun main(): Int {
        val a: Leaf = A(5L)
        val b: Leaf = B()
        var r = 0
        for (i in 0..<300) r += read(a) + read(b)
        return r
    }
  )kit");
  {
    Vm vm(m);
    for (const char* field : {"id", "text"}) {
      const uint32_t a = m.class_index("A"), b = m.class_index("B");
      CHECK_EQ(vm.types().field_offset(a, m.classes[a].field_index(field)),
               vm.types().field_offset(b, m.classes[b].field_index(field)));
    }
  }
  const Run r = check(m);
  CHECK(r.stats.uniform_accessors > 0);
  CHECK_EQ(r.outcome.as_i32(), 300 * (2 + 4));
}

// A lateinit property that is still null traps when read through a trait, as through the class, with or without the
// read being a field access.
TEST(trait_dispatch_uniform_lateinit_traps) {
  Module m = compile_ok(R"kit(import kit.core.*;
    trait Named {
        var label: String
    }
    class Plain(val n: Int) : Named {
        override lateinit var label: String
    }
    class Other(val s: String) : Named {
        override lateinit var label: String
    }
    fun read(x: Named): Int = x.label.length
    fun main(): Int {
        val p: Named = Plain(1)
        val o: Named = Other("zz")
        var r = 0
        for (i in 0..<50) {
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
        var item: String
        var spare: Array<Int>?
    }
    class H1(val id: Int) : Holder {
        override lateinit var item: String
        override var spare: Array<Int>? = null
    }
    class H2(val extra: Long, val id: Int) : Holder {
        override var spare: Array<Int>? = null
        override lateinit var item: String
    }
    fun churn(n: Int): Int {
        var s = 0
        for (i in 0..<n) {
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
        for (i in 0..<60) {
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

// An implementor that computes a property, forwards it by `by`, or has another trait, whose fields are then not moved
// to the front, takes the property out of the fast path, and the call goes through the colored dispatch: the same answers.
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
          for (i in 0..<300) r += bump(a) + bump(b)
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
          for (i in 0..<300) r += len(b) + len(w) + len(Wrapper(w))
          return r
      }
    )kit");
    const Run r = check(m);
    CHECK_EQ(r.stats.uniform_accessors, 0u);
    CHECK_EQ(r.outcome.as_i32(), 300 * 15);
  }
  {  // two traits in one class: its fields stay in declaration order, so neither sits where its sole trait puts it
    Module m = compile_ok(R"kit(
      trait P { var p: Int }
      trait Q { var q: Int }
      class OnlyP : P { override var p: Int = 1 }
      class OnlyQ : Q { override var q: Int = 2 }
      class PQ : P, Q {
          var own: Int = 0
          override var p: Int = 1
          override var q: Int = 2
      }
      fun addP(x: P): Int { x.p = x.p + 1
          return x.p }
      fun addQ(x: Q): Int { x.q = x.q + 1
          return x.q }
      fun main(): Int {
          val a = OnlyP()
          val b = OnlyQ()
          val c = PQ()
          var r = 0
          for (i in 0..<300) r += addP(a) + addP(c) + addQ(b) + addQ(c)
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
  for (bool single : {true, false}) {
    Module m = kit::test::fixture([&](Module& m) {
      m.classes.push_back({.name = "Step",
                           .fields = {},
                           .is_interface = true,
                           .vdecls = {{.name = "value", .params = {}, .ret = Type::i32(), .impl = ""}}});
      m.classes.push_back(
          {.name = "One",
           .fields = {},
           .iface_impls = {{.iface = "Step", .entries = {{.name = "value", .sig = "[]", .impl = "One.value"}}}}});
      {
        auto& fn = m.functions.emplace_back();
        fn.name = "One.value";
        fn.ret = Type::i32();
        fn.num_params = 1;
        fn.regs = {{"self", Type::ref_class("One")}, {"v", Type::i32()}};
        fn.blocks = {{"entry", {{.op = Op::ConstI32, .dst = 1, .imm = 1}, {.op = Op::Ret, .a = 1}}}};
      }
      {
        auto& fn = m.functions.emplace_back();
        fn.name = "read";
        fn.ret = Type::i32();
        fn.num_params = 1;
        fn.regs = {{"s", Type::ref_class("Step")}, {"v", Type::i32()}};
        fn.blocks = {{"entry", {{.op = Op::CallIface, .dst = 1}, {.op = Op::Ret, .a = 1}}}};
        fn.calls = {{.callee = "Step", .args = {0}, .method = "value"}};
      }
      {
        auto& fn = m.functions.emplace_back();
        fn.name = "main";
        fn.ret = Type::i32();
        fn.regs = {
            {"one", Type::ref_class("One")}, {"s", Type::ref_class("Step")}, {"v", Type::i32()}, {"r", Type::i32()}};
        fn.blocks = {{"entry",
                      {{.op = Op::New, .dst = 0},
                       {.op = Op::Mov, .dst = 1, .a = 0},
                       {.op = Op::CallIface, .dst = 2},
                       {.op = Op::Call, .dst = 3, .imm = 1},
                       {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 2, .b = 3},
                       {.op = Op::Ret, .a = 3}}}};
        fn.calls = {{.callee = "Step", .args = {1}, .method = "value"}, {.callee = "read", .args = {1}}};
        fn.members = {{.cls = "One", .field = ""}};
      }
      if (!single) {
        m.classes.push_back(
            {.name = "Two",
             .fields = {},
             .iface_impls = {{.iface = "Step", .entries = {{.name = "value", .sig = "[]", .impl = "Two.value"}}}}});
        {
          auto& fn = m.functions.emplace_back();
          fn.name = "Two.value";
          fn.ret = Type::i32();
          fn.num_params = 1;
          fn.regs = {{"self", Type::ref_class("Two")}, {"v", Type::i32()}};
          fn.blocks = {{"entry", {{.op = Op::ConstI32, .dst = 1, .imm = 2}, {.op = Op::Ret, .a = 1}}}};
        }
      }
    });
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
